/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri memory range forwarding (gpu/nvn/nvn_asagiri.c): memory_find, the range helpers, the CPU alias
   collector and the all-range sentinel, with mocks for the Asagiri and engine calls. */
#include "nx/gpu/nvn/nvn_asagiri.h"
#include <stddef.h>
#include <stdio.h>

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>
#include <string.h>

enum {
    MOCK_MAX_ALIASES = 32,
    MOCK_MAX_RANGE_CALLS = 64,
    MOCK_HOST_BYTES = 0x10000,
    MOCK_MANY_ALIASES = 20, /* above the collector's stack buffer: the heap fallback runs */
};

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* ------------------------------------------------------------ Asagiri instance mocks */
static int mock_create_calls, mock_destroy_calls;
static asagiri_result mock_create_result;
static asagiri_create_info mock_info;
static asagiri* mock_created;
static asagiri* mock_destroyed;
static int mock_instance_marker;

asagiri_result asagiri_create(const asagiri_create_info* info, asagiri** out_instance) {
    mock_create_calls++;
    if (info) mock_info = *info;
    if (mock_create_result != ASAGIRI_RESULT_OK) return mock_create_result;
    if (!out_instance) return ASAGIRI_RESULT_INVALID_ARGUMENT;
    mock_created = (asagiri*)&mock_instance_marker;
    *out_instance = mock_created;
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_destroy(asagiri* instance) {
    mock_destroy_calls++;
    mock_destroyed = instance;
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_submission_submit(asagiri* instance, const asagiri_submission* submission,
                                         const char** out_reason) {
    (void)instance;
    (void)submission;
    if (out_reason) *out_reason = "not used";
    return ASAGIRI_RESULT_UNSUPPORTED;
}

/* This test supplies its own recording range, alias and guest memory mocks below. */
#define SNX_NVN_ASAGIRI_TEST_MOCKS_CUSTOM
#include "nvn_asagiri_test_mocks.h"

void vk_finish(void) {}

/* ------------------------------------------------------------ Asagiri range mocks */
static asagiri_result mock_read_result, mock_write_result;
static int mock_read_calls, mock_write_calls;
static asagiri* mock_read_instance;
static asagiri* mock_write_instance;
static asagiri_range mock_read_ranges[MOCK_MAX_RANGE_CALLS];
static asagiri_range mock_write_ranges[MOCK_MAX_RANGE_CALLS];
enum { MOCK_EVENT_MAX = 256 };
typedef struct {
    int is_write;
    uint64_t address, length;
} MockRangeEvent;
static MockRangeEvent mock_events[MOCK_EVENT_MAX];
static int mock_event_count;
static void (*mock_range_hook)(int is_write, uint64_t address, uint64_t length);
static void (*mock_alias_hook)(void);

/* ------------------------------------------------------------ guest memory mocks */
typedef struct {
    uint64_t start, length, host_offset;
} MockMap;

/* Two mapped GPU ranges with a hole between them; a range must lie inside one range. */
static const MockMap mock_maps[] = {
    {0x100000ull, 0x2000ull, 0x0ull},
    {0x104000ull, 0x1000ull, 0x4000ull},
};

/* Guest runs for nvn_asagiri_range_need_read: 0 whole range, 1 split at 0x101000, 2 hole page at 0x101000,
   3 always zero. */
static int mock_gmmu_mode;
static int mock_gmmu_run_calls;
u64 gmmu_run(u64 gva, u64 max, u64* cpu) {
    mock_gmmu_run_calls++;
    if (cpu) *cpu = gva;
    if (mock_gmmu_mode == 1) {
        const u64 run = gva < 0x101000ull ? 0x101000ull - gva : 0x1000ull;
        return max < run ? max : run;
    }
    if (mock_gmmu_mode == 2) {
        if (gva >= 0x101000ull && gva < 0x102000ull) return 0;
        const u64 run = gva < 0x101000ull ? 0x101000ull - gva : 0x1000ull;
        return max < run ? max : run;
    }
    if (mock_gmmu_mode == 3) return 0;
    return max;
}

static u8 mock_host_memory[MOCK_HOST_BYTES];
static u8 mock_guest_memory[0x110000];
static int mock_gmem_ptr_calls;
static uint64_t mock_gmem_ptr_address, mock_gmem_ptr_length;

u8* gmem_ptr_untracked(u64 gva, u64 size) {
    mock_gmem_ptr_calls++;
    mock_gmem_ptr_address = gva;
    mock_gmem_ptr_length = size;
    for (size_t i = 0; i < sizeof mock_maps / sizeof mock_maps[0]; i++) {
        const MockMap* map = &mock_maps[i];
        if (gva < map->start || gva - map->start >= map->length) continue;
        const u64 offset = gva - map->start;
        if (size > map->length - offset) continue;
        return mock_host_memory + map->host_offset + offset;
    }
    return NULL;
}

typedef struct {
    uint64_t gva, length;
} MockAlias;

static MockAlias mock_aliases[MOCK_MAX_ALIASES];
static int mock_alias_count;
static int mock_alias_calls;
static int mock_alias_active;
static uint64_t mock_aliases_cpu, mock_aliases_length;

void gmmu_aliases(u64 cpu, u64 size, void (*fn)(void* ctx, u64 gva, u64 n), void* ctx) {
    const int read_before = mock_read_calls, write_before = mock_write_calls;
    mock_alias_calls++;
    mock_aliases_cpu = cpu;
    mock_aliases_length = size;
    mock_alias_active = 1;
    if (mock_alias_hook) mock_alias_hook();
    if (fn) {
        for (int i = 0; i < mock_alias_count; i++) fn(ctx, mock_aliases[i].gva, mock_aliases[i].length);
    }
    CHECK(mock_read_calls == read_before && mock_write_calls == write_before);
    mock_alias_active = 0;
}

/* ------------------------------------------------------------ Asagiri range mocks */
static void mock_range_record(int is_write, asagiri_range* ranges, int* calls, asagiri* instance,
                              const asagiri_range* range, asagiri** last_instance) {
    CHECK(instance != NULL);
    CHECK(range != NULL);
    CHECK(!mock_alias_active); /* Asagiri is never called while gmmu_aliases holds its lock */
    if (range) {
        CHECK(range->size == (uint32_t)sizeof(asagiri_range));
        CHECK(range->version == ASAGIRI_INTERFACE_VERSION);
        if (mock_event_count < MOCK_EVENT_MAX) {
            mock_events[mock_event_count].is_write = is_write;
            mock_events[mock_event_count].address = range->address;
            mock_events[mock_event_count].length = range->length;
            mock_event_count++;
        }
    }
    if (range && *calls < MOCK_MAX_RANGE_CALLS) ranges[*calls] = *range;
    *last_instance = instance;
    (*calls)++;
    if (mock_range_hook && range) mock_range_hook(is_write, range->address, range->length);
}

asagiri_result asagiri_range_need_read(asagiri* instance, const asagiri_range* range) {
    mock_range_record(0, mock_read_ranges, &mock_read_calls, instance, range, &mock_read_instance);
    return mock_read_result;
}

asagiri_result asagiri_range_need_write(asagiri* instance, const asagiri_range* range) {
    mock_range_record(1, mock_write_ranges, &mock_write_calls, instance, range, &mock_write_instance);
    return mock_write_result;
}

static VkPhysicalDeviceMemoryProperties mock_memory_properties;

void vmaGetMemoryProperties(VmaAllocator allocator, const VkPhysicalDeviceMemoryProperties** out_properties) {
    (void)allocator;
    if (!out_properties) return;
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 1u;
    mock_memory_properties.memoryTypes[0].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    *out_properties = &mock_memory_properties;
}

#include "nx/gpu/nvn/nvn_asagiri.c"

/* ------------------------------------------------------------ hooks after the include */
static int mock_admission_bad, mock_alias_admission_seen;
static int mock_object_gate_bad;

static void admission_range_hook(int is_write, uint64_t address, uint64_t length) {
    (void)is_write;
    (void)address;
    (void)length;
    if (__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) != 1) mock_admission_bad = 1;
}
static void admission_alias_hook(void) {
    mock_alias_admission_seen = __atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST);
}
static void object_event_gate_hook(void) {
    if (__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) != 1) mock_object_gate_bad = 1;
}
static void reset_deferred_state(void) { t_asagiri_deferred = (AsagiriDeferredQueue){0}; }

/* ------------------------------------------------------------ helpers */
static void reset_counts(void) {
    mock_gmem_ptr_calls = 0;
    mock_gmem_ptr_address = 0;
    mock_gmem_ptr_length = 0;
    mock_alias_calls = 0;
    mock_alias_active = 0;
    mock_alias_count = 0;
    mock_aliases_cpu = 0;
    mock_aliases_length = 0;
    mock_read_calls = 0;
    mock_write_calls = 0;
    mock_read_instance = NULL;
    mock_write_instance = NULL;
    memset(mock_read_ranges, 0, sizeof mock_read_ranges);
    memset(mock_write_ranges, 0, sizeof mock_write_ranges);
    mock_read_result = ASAGIRI_RESULT_OK;
    mock_write_result = ASAGIRI_RESULT_OK;
    mock_log_calls = 0;
    mock_gmmu_mode = 0;
    mock_gmmu_run_calls = 0;
    memset(mock_events, 0, sizeof mock_events);
    mock_event_count = 0;
    mock_range_hook = NULL;
    mock_alias_hook = NULL;
    mock_own_reset();
}

static void set_alias_pairs(const MockAlias* pairs, int count) {
    CHECK(count >= 0 && count <= MOCK_MAX_ALIASES);
    mock_alias_count = count;
    if (pairs && count > 0) memcpy(mock_aliases, pairs, (size_t)count * sizeof *pairs);
}

static void set_own_lookup(const OwnRange* items, u32 count) {
    CHECK(count <= MOCK_OWN_LOOKUP_MAX);
    mock_own_lookup_count = count;
    if (items && count > 0) memcpy(mock_own_lookup_items, items, (size_t)count * sizeof *items);
}

static void check_range(const asagiri_range* range, uint64_t address, uint64_t length) {
    CHECK(range->size == (uint32_t)sizeof(asagiri_range));
    CHECK(range->version == ASAGIRI_INTERFACE_VERSION);
    CHECK(range->address == address);
    CHECK(range->length == length);
}

static void set_vulkan_handles(void) {
    memset(&g_vk, 0, sizeof g_vk);
    g_vk.dev = (VkDevice)(uintptr_t)0x5a;
    g_vk.gfx = (VkQueue)(uintptr_t)0x6b;
    g_vk.gfx_family = 7u;
}

static void start_asagiri(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_destroy_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    mock_created = NULL;
    mock_destroyed = NULL;
    memset(&mock_info, 0, sizeof mock_info);
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(nvn_asagiri_active() == 1);
    CHECK(mock_created != NULL);
    CHECK(mock_info.callbacks.memory_find != NULL);
    CHECK(mock_info.callbacks.memory_find == asagiri_cb_memory_find);
    CHECK(mock_info.callbacks.memory_find_run != NULL);
    CHECK(mock_info.callbacks.memory_find_run == asagiri_cb_memory_find_run);
}

/* ------------------------------------------------------------ tests */
static void test_interface_v4(void) {
    CHECK(ASAGIRI_INTERFACE_VERSION == 5u);
    CHECK(ASAGIRI_RANGE_ALL_ADDRESS == 0ull);
    CHECK(ASAGIRI_RANGE_ALL_LENGTH == UINT64_MAX);
    CHECK(sizeof(asagiri_range) == 24u);
    CHECK(offsetof(asagiri_range, size) == 0u);
    CHECK(offsetof(asagiri_range, version) == 4u);
    CHECK(offsetof(asagiri_range, address) == 8u);
    CHECK(offsetof(asagiri_range, length) == 16u);
}

static void test_inactive(void) {
    g_nvn_asagiri_native = 0;
    reset_counts();
    CHECK(nvn_asagiri_active() == 0);
    nvn_asagiri_range_need_read(0x1000u, 0x100u);
    nvn_asagiri_range_need_write(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_write_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_all();
    nvn_asagiri_range_need_write_all();
    CHECK(mock_read_calls == 0 && mock_write_calls == 0);
    CHECK(mock_alias_calls == 0);
    CHECK(mock_log_calls == 0);
}

static void test_memory_find(void) {
    void* (*find)(void*, uint64_t, uint64_t) = mock_info.callbacks.memory_find;
    reset_counts();
    memset(mock_host_memory, 0, sizeof mock_host_memory);

    CHECK(find(NULL, 0x100000ull, 0x2000ull) == (void*)mock_host_memory);
    CHECK(find(NULL, 0x100400ull, 0x100ull) == (void*)(mock_host_memory + 0x400));
    CHECK(find(NULL, 0x104800ull, 0x200ull) == (void*)(mock_host_memory + 0x4800));
    CHECK(mock_gmem_ptr_calls == 3);
    CHECK(mock_gmem_ptr_address == 0x104800ull && mock_gmem_ptr_length == 0x200ull);

    reset_counts();
    CHECK(find(NULL, 0x101000ull, 0x4000ull) == NULL); /* split across the two ranges */
    CHECK(find(NULL, 0x100000ull, 0x2001ull) == NULL); /* crosses the end of the range */
    CHECK(find(NULL, 0x200000ull, 0x1000ull) == NULL); /* unmapped */
    CHECK(mock_gmem_ptr_calls == 3);

    reset_counts();
    CHECK(find(NULL, 0ull, 0x100ull) == NULL);
    CHECK(find(NULL, 0x100000ull, 0ull) == NULL);
    CHECK(find(NULL, 0x100000ull, UINT64_MAX) == NULL);
    CHECK(find(NULL, UINT64_MAX, 2ull) == NULL);
    CHECK(find(NULL, 0x100000ull, UINT64_MAX - 0x100000ull + 1ull) == NULL);
    CHECK(mock_gmem_ptr_calls == 0);
}

static void test_memory_find_mirror_override(void) {
    void* (*find)(void*, uint64_t, uint64_t) = mock_info.callbacks.memory_find;
    u8 mirror[0x1000];
    reset_counts();
    mock_mirror_active = 1;
    mock_mirror_gva = 0x100000ull;
    mock_mirror_size = (uint64_t)sizeof mirror;
    mock_mirror_dst = mirror;
    CHECK(find(NULL, 0x100400ull, 0x100ull) == (void*)(mirror + 0x400));
    CHECK(find(NULL, 0x100000ull, (uint64_t)sizeof mirror) == (void*)mirror);
    CHECK(find(NULL, 0x101000ull, 0x100ull) == NULL); /* outside the override: no gmem_ptr_untracked */
    CHECK(mock_gmem_ptr_calls == 0);
    mock_mirror_active = 0;
    CHECK(find(NULL, 0x100000ull, 0x2000ull) == (void*)mock_host_memory);
    CHECK(mock_gmem_ptr_calls == 1);
}

static void test_memory_find_run(void) {
    void* (*find_run)(void*, uint64_t, uint64_t, uint64_t*) = mock_info.callbacks.memory_find_run;
    uint64_t run_len = 0u;

    /* Invalid input: NULL out_length, zero address, zero length and overflow each warn once and map nothing. */
    reset_counts();
    CHECK(find_run(NULL, 0x100000ull, 0x1000ull, NULL) == NULL);
    CHECK(mock_log_calls == 1 && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);
    reset_counts();
    run_len = 0xFFFFu;
    CHECK(find_run(NULL, 0ull, 0x1000ull, &run_len) == NULL && run_len == 0);
    CHECK(mock_log_calls == 1 && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);
    reset_counts();
    run_len = 0xFFFFu;
    CHECK(find_run(NULL, 0x100000ull, 0ull, &run_len) == NULL && run_len == 0);
    CHECK(mock_log_calls == 1 && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);
    reset_counts();
    run_len = 0xFFFFu;
    CHECK(find_run(NULL, UINT64_MAX - 0x1000ull + 1ull, 0x1000ull, &run_len) == NULL && run_len == 0);
    CHECK(mock_log_calls == 1 && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);

    /* Single run without owned pages: no own_acquire call. */
    reset_counts();
    run_len = 0u;
    CHECK(find_run(NULL, 0x100400ull, 0x200ull, &run_len) == (void*)(g_mem + 0x100400ull));
    CHECK(run_len == 0x200ull && mock_gmmu_run_calls == 1);
    CHECK(mock_own_acquire_calls == 0 && mock_log_calls == 0);

    /* Single run with owned pages: own_acquire gets the CPU address and the run length. */
    reset_counts();
    g_own_any = 1;
    run_len = 0u;
    CHECK(find_run(NULL, 0x100400ull, 0x200ull, &run_len) == (void*)(g_mem + 0x100400ull));
    CHECK(run_len == 0x200ull && mock_gmmu_run_calls == 1);
    CHECK(mock_own_acquire_calls == 1);
    CHECK(mock_own_acquire_addr == 0x100400ull && mock_own_acquire_size == 0x200ull);

    /* Multi-run: one gmmu_run call returns the first run only, shorter than max_length. */
    reset_counts();
    mock_gmmu_mode = 1;
    run_len = 0u;
    CHECK(find_run(NULL, 0x100000ull, 0x2000ull, &run_len) == (void*)(g_mem + 0x100000ull));
    CHECK(run_len == 0x1000ull && run_len < 0x2000ull);
    CHECK(mock_gmmu_run_calls == 1 && mock_own_acquire_calls == 0);

    /* Unmapped: run 0 returns NULL, length 0 and no own_acquire call. */
    reset_counts();
    mock_gmmu_mode = 3;
    g_own_any = 1;
    run_len = 0xFFFFu;
    CHECK(find_run(NULL, 0x100000ull, 0x2000ull, &run_len) == NULL);
    CHECK(run_len == 0u && mock_gmmu_run_calls == 1 && mock_own_acquire_calls == 0);
    reset_counts();
    mock_gmmu_mode = 2;
    g_own_any = 1;
    run_len = 0xFFFFu;
    CHECK(find_run(NULL, 0x101000ull, 0x1000ull, &run_len) == NULL);
    CHECK(run_len == 0u && mock_gmmu_run_calls == 1 && mock_own_acquire_calls == 0);
}

static void test_memory_find_run_mirror_override(void) {
    void* (*find_run)(void*, uint64_t, uint64_t, uint64_t*) = mock_info.callbacks.memory_find_run;
    u8 mirror[0x1000];
    uint64_t run_len = 0u;

    /* An active override answers without gmmu_run or own_acquire, also with owned pages present. */
    reset_counts();
    g_own_any = 1;
    mock_mirror_active = 1;
    mock_mirror_gva = 0x100000ull;
    mock_mirror_size = (uint64_t)sizeof mirror;
    mock_mirror_dst = mirror;
    CHECK(find_run(NULL, 0x100400ull, 0x100ull, &run_len) == (void*)(mirror + 0x400));
    CHECK(run_len == 0x100ull && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);
    reset_counts();
    g_own_any = 1;
    mock_mirror_active = 1;
    mock_mirror_gva = 0x100000ull;
    mock_mirror_size = (uint64_t)sizeof mirror;
    mock_mirror_dst = mirror;
    CHECK(find_run(NULL, 0x100000ull, 0x1000ull, &run_len) == (void*)mirror);
    CHECK(run_len == 0x1000ull && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);

    /* A span past the mirror end returns the mirrored prefix with its clamped length. */
    reset_counts();
    g_own_any = 1;
    mock_mirror_active = 1;
    mock_mirror_gva = 0x100000ull;
    mock_mirror_size = 0x400ull;
    mock_mirror_dst = mirror;
    CHECK(find_run(NULL, 0x100200ull, 0x800ull, &run_len) == (void*)(mirror + 0x200));
    CHECK(run_len == 0x200ull && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);

    /* Outside the active override: NULL with length 0, no gmmu_run or own_acquire fallback. */
    reset_counts();
    g_own_any = 1;
    mock_mirror_active = 1;
    mock_mirror_gva = 0x100000ull;
    mock_mirror_size = (uint64_t)sizeof mirror;
    mock_mirror_dst = mirror;
    run_len = 0xFFFFu;
    CHECK(find_run(NULL, 0x101000ull, 0x100ull, &run_len) == NULL);
    CHECK(run_len == 0u && mock_gmmu_run_calls == 0 && mock_own_acquire_calls == 0);
}

static void test_memory_find_run_drops_asagiri_owned(void) {
    void* (*find_run)(void*, uint64_t, uint64_t, uint64_t*) = mock_info.callbacks.memory_find_run;
    uint64_t run_len = 0u;
    static const OwnRange mixed[] = {
        {.addr = 0x100400ull, .size = 0x100ull, .res = NULL},
        {.addr = 0x100500ull, .size = 0x100ull, .res = &g_asagiri_own_res},
    };
    /* memory_find_run drops only the Asagiri entries, so own_acquire never lands them re-entrantly. */
    reset_counts();
    set_own_lookup(mixed, 2);
    g_own_any = 1;
    CHECK(find_run(NULL, 0x100400ull, 0x200ull, &run_len) == (void*)(g_mem + 0x100400ull));
    CHECK(run_len == 0x200ull && mock_own_acquire_calls == 1);
    CHECK(mock_own_acquire_addr == 0x100400ull && mock_own_acquire_size == 0x200ull);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == 0x100500ull && mock_own_drop_size == 0x100ull);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
    CHECK(mock_own_lookup_count == 1);
    CHECK(mock_own_lookup_items[0].addr == 0x100400ull && mock_own_lookup_items[0].res == NULL);

    /* Dropping only Asagiri entries makes no own_acquire call, so own_land cannot be entered. */
    static const OwnRange only_asagiri[] = {
        {.addr = 0x100400ull, .size = 0x200ull, .res = &g_asagiri_own_res},
    };
    reset_counts();
    set_own_lookup(only_asagiri, 1);
    g_own_any = 1;
    CHECK(find_run(NULL, 0x100400ull, 0x200ull, &run_len) == (void*)(g_mem + 0x100400ull));
    CHECK(run_len == 0x200ull && mock_own_acquire_calls == 0);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == 0x100400ull && mock_own_drop_size == 0x200ull);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0 && mock_own_lookup_count == 0);
}

static void test_range_write_drops_owned(void) {
    /* Overwritten runs drop stale ownership under vk_lock before the write report. */
    static const OwnRange overwritten[] = {
        {.addr = 0x100000ull, .size = 0x2000ull, .res = &g_asagiri_own_res},
    };
    reset_counts();
    set_own_lookup(overwritten, 1);
    mock_gmmu_mode = 1; /* 0x100000..0x102000 splits into two 0x1000 runs at 0x101000 */
    g_own_any = 1;
    nvn_asagiri_range_need_write(0x100000ull, 0x2000ull);
    CHECK(mock_write_calls == 1 && mock_read_calls == 0);
    check_range(&mock_write_ranges[0], 0x100000ull, 0x2000ull);
    CHECK(mock_gmmu_run_calls == 2);
    CHECK(mock_own_drop_calls == 2);
    CHECK(mock_own_drop_addr == 0x101000ull && mock_own_drop_size == 0x1000ull);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);

    /* No owned bytes: no lock and no drop. */
    reset_counts();
    nvn_asagiri_range_need_write(0x100000ull, 0x2000ull);
    CHECK(mock_write_calls == 1);
    CHECK(mock_own_drop_calls == 0 && mock_vk_lock_calls == 0);

    /* Inside own_land the write report leaves its own landing alone. */
    reset_counts();
    g_own_any = 1;
    mock_own_land_active = 1;
    nvn_asagiri_range_need_write(0x100000ull, 0x2000ull);
    CHECK(mock_write_calls == 1);
    CHECK(mock_own_drop_calls == 0 && mock_vk_lock_calls == 0);

    /* The all-range write drops the owned ranges that own_lookup reports under vk_lock. */
    const OwnRange all_owned[] = {
        {.addr = AS_BASE + 0x1000ull, .size = 0x1000ull, .res = &g_asagiri_own_res},
    };
    reset_counts();
    set_own_lookup(all_owned, 1);
    g_own_any = 1;
    nvn_asagiri_range_need_write_all();
    CHECK(mock_write_calls == 1 && mock_read_calls == 0);
    check_range(&mock_write_ranges[0], ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == all_owned[0].addr && mock_own_drop_size == all_owned[0].size);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
}

static void test_range_all_bounded_drop(void) {
    const OwnRange two[] = {
        {.addr = AS_BASE + 0x1000ull, .size = 0x1000ull, .res = &g_asagiri_own_res},
        {.addr = AS_BASE + 0x5000ull, .size = 0x800ull, .res = &g_asagiri_own_res},
    };
    /* need_write_all drops only the ranges own_lookup reports, never the whole address space. */
    reset_counts();
    set_own_lookup(two, 2);
    g_own_any = 1;
    nvn_asagiri_range_need_write_all();
    CHECK(mock_own_drop_calls == 2);
    for (int i = 0; i < 2; i++) {
        CHECK(mock_own_drop_addrs[i] == two[i].addr && mock_own_drop_sizes[i] == two[i].size);
        CHECK(!(mock_own_drop_addrs[i] == 0ull && mock_own_drop_sizes[i] == g_as_size));
    }
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
    CHECK(mock_own_lookup_addr == AS_BASE && mock_own_lookup_size == AS_END - AS_BASE &&
          mock_own_lookup_max == 64);

    /* defer_write_all makes the same bounded drop at defer time. */
    reset_counts();
    reset_deferred_state();
    set_own_lookup(two, 2);
    g_own_any = 1;
    nvn_asagiri_range_defer_write_all();
    CHECK(mock_own_drop_calls == 2);
    for (int i = 0; i < 2; i++) {
        CHECK(mock_own_drop_addrs[i] == two[i].addr && mock_own_drop_sizes[i] == two[i].size);
        CHECK(!(mock_own_drop_addrs[i] == 0ull && mock_own_drop_sizes[i] == g_as_size));
    }
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
    reset_deferred_state();
}

static void test_own_drop_leaves_other_owners(void) {
    const OwnRange mixed[] = {
        {.addr = AS_BASE + 0x1000ull, .size = 0x1000ull, .res = NULL},
        {.addr = AS_BASE + 0x3000ull, .size = 0x1000ull, .res = &g_asagiri_own_res},
    };
    const OwnRange legacy[] = {
        {.addr = AS_BASE + 0x1000ull, .size = 0x1000ull, .res = NULL},
    };
    static const OwnRange overwritten[] = {
        {.addr = 0x100000ull, .size = 0x1000ull, .res = NULL},
        {.addr = 0x101000ull, .size = 0x1000ull, .res = &g_asagiri_own_res},
    };
    static const OwnRange cpu_mixed[] = {
        {.addr = 0x4000ull, .size = 0x20ull, .res = NULL},
        {.addr = 0x4020ull, .size = 0x20ull, .res = &g_asagiri_own_res},
    };
    /* The all-range drop drops only Asagiri entries and terminates over legacy entries left behind. */
    reset_counts();
    set_own_lookup(mixed, 2);
    g_own_any = 1;
    nvn_asagiri_range_need_write_all();
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == mixed[1].addr && mock_own_drop_size == mixed[1].size);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
    CHECK(mock_own_lookup_count == 1);
    CHECK(mock_own_lookup_items[0].addr == mixed[0].addr && mock_own_lookup_items[0].res == NULL);

    reset_counts();
    set_own_lookup(legacy, 1);
    g_own_any = 1;
    nvn_asagiri_range_need_write_all();
    CHECK(mock_own_drop_calls == 0);
    CHECK(mock_own_lookup_count == 1 && mock_own_lookup_items[0].addr == legacy[0].addr);

    /* A range drop leaves legacy entries in the overlaid runs intact. */
    reset_counts();
    set_own_lookup(overwritten, 2);
    mock_gmmu_mode = 1;
    g_own_any = 1;
    nvn_asagiri_range_need_write(0x100000ull, 0x2000ull);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == overwritten[1].addr && mock_own_drop_size == overwritten[1].size);
    CHECK(mock_own_lookup_count == 1);
    CHECK(mock_own_lookup_items[0].addr == overwritten[0].addr && mock_own_lookup_items[0].res == NULL);

    /* A CPU span drop leaves legacy entries intact too. */
    reset_counts();
    set_own_lookup(cpu_mixed, 2);
    g_own_any = 1;
    nvn_asagiri_range_need_write_cpu(0x4000ull, 0x40ull);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == cpu_mixed[1].addr && mock_own_drop_size == cpu_mixed[1].size);
    CHECK(mock_own_lookup_count == 1);
    CHECK(mock_own_lookup_items[0].addr == cpu_mixed[0].addr && mock_own_lookup_items[0].res == NULL);
}

static void test_range_forward(void) {
    reset_counts();
    nvn_asagiri_range_need_read(0x1234560ull, 0x780ull);
    CHECK(mock_read_calls == 1 && mock_write_calls == 0);
    CHECK(mock_read_instance == mock_created);
    check_range(&mock_read_ranges[0], 0x1234560ull, 0x780ull);

    reset_counts();
    nvn_asagiri_range_need_write(0x2234560ull, 0x880ull);
    CHECK(mock_write_calls == 1 && mock_read_calls == 0);
    CHECK(mock_write_instance == mock_created);
    check_range(&mock_write_ranges[0], 0x2234560ull, 0x880ull);

    /* Zero address or length is ignored, also with the sentinel length. */
    reset_counts();
    nvn_asagiri_range_need_read(0ull, 0x10ull);
    nvn_asagiri_range_need_read(0x1000ull, 0ull);
    nvn_asagiri_range_need_write(0ull, 0x10ull);
    nvn_asagiri_range_need_write(0x1000ull, 0ull);
    nvn_asagiri_range_need_read_cpu(0ull, 0x10ull);
    nvn_asagiri_range_need_read_cpu(0x1000ull, 0ull);
    nvn_asagiri_range_need_write_cpu(0ull, 0x10ull);
    nvn_asagiri_range_need_write_cpu(0x1000ull, 0ull);
    nvn_asagiri_range_need_read(0ull, UINT64_MAX);
    nvn_asagiri_range_need_write(0ull, UINT64_MAX);
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_alias_calls == 0);
    CHECK(mock_log_calls == 0);

    /* The all-range helpers send exactly (0, UINT64_MAX) with a v4 header. */
    reset_counts();
    nvn_asagiri_range_need_read_all();
    CHECK(mock_read_calls == 1 && mock_write_calls == 0);
    CHECK(mock_read_instance == mock_created);
    CHECK(mock_read_ranges[0].address == 0ull && mock_read_ranges[0].length == UINT64_MAX);
    check_range(&mock_read_ranges[0], ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH);

    reset_counts();
    nvn_asagiri_range_need_write_all();
    CHECK(mock_write_calls == 1 && mock_read_calls == 0);
    CHECK(mock_write_instance == mock_created);
    CHECK(mock_write_ranges[0].address == 0ull && mock_write_ranges[0].length == UINT64_MAX);
    check_range(&mock_write_ranges[0], ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH);
}

static void test_range_read_multi_run(void) {
    /* A range split by gmmu_run into two contiguous runs sends one read call per run with exact boundaries. */
    reset_counts();
    mock_gmmu_mode = 1;
    nvn_asagiri_range_need_read(0x100000ull, 0x2000ull);
    CHECK(mock_gmmu_run_calls == 2);
    CHECK(mock_read_calls == 2 && mock_write_calls == 0);
    check_range(&mock_read_ranges[0], 0x100000ull, 0x1000ull);
    check_range(&mock_read_ranges[1], 0x101000ull, 0x1000ull);

    /* A hole is skipped one GMMU page at a time: mapped runs before and after it are sent, and the skip
       logs one line. */
    reset_counts();
    mock_gmmu_mode = 2;
    nvn_asagiri_range_need_read(0x100000ull, 0x3000ull);
    CHECK(mock_gmmu_run_calls == 3);
    CHECK(mock_read_calls == 2 && mock_write_calls == 0);
    check_range(&mock_read_ranges[0], 0x100000ull, 0x1000ull);
    check_range(&mock_read_ranges[1], 0x102000ull, 0x1000ull);
    CHECK(mock_event_count == 2 && mock_log_calls == 1);

    /* A range with no mapped page sends nothing and ends after skipping each page; the one-shot log site
       already fired in the hole case above. */
    reset_counts();
    mock_gmmu_mode = 3;
    nvn_asagiri_range_need_read(0x100000ull, 0x2000ull);
    CHECK(mock_gmmu_run_calls == 2);
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_event_count == 0);
    CHECK(mock_log_calls == 0);

    /* An unaligned start inside the hole page: the skip advances 0x800 bytes to the next page boundary
       0x102000, so the mapped page after the hole is sent with the remaining 0x800 bytes. The log site
       already fired above. */
    reset_counts();
    mock_gmmu_mode = 2;
    nvn_asagiri_range_need_read(0x101800ull, 0x1000ull);
    CHECK(mock_gmmu_run_calls == 2);
    CHECK(mock_read_calls == 1 && mock_write_calls == 0);
    check_range(&mock_read_ranges[0], 0x102000ull, 0x800ull);
    CHECK(mock_event_count == 1 && mock_log_calls == 0);

    /* An unaligned hole skip capped by the remaining length: the skip advances 0x100 bytes to 0x102000 and
       the mapped run to the end of the range is 0x100 bytes. */
    reset_counts();
    mock_gmmu_mode = 2;
    nvn_asagiri_range_need_read(0x101f00ull, 0x200ull);
    CHECK(mock_gmmu_run_calls == 2);
    CHECK(mock_read_calls == 1 && mock_write_calls == 0);
    check_range(&mock_read_ranges[0], 0x102000ull, 0x100ull);
    CHECK(mock_event_count == 1 && mock_log_calls == 0);
}

static void test_range_read_lands_asagiri_owned(void) {
    static const OwnRange asagiri[] = {
        {.addr = 0x100000ull, .size = 0x2000ull, .res = &g_asagiri_own_res},
    };
    static const OwnRange legacy[] = {
        {.addr = 0x100000ull, .size = 0x2000ull, .res = NULL},
    };
    /* An explicit read lands Asagiri entries through the mirror path once before the range call. */
    reset_counts();
    set_own_lookup(asagiri, 1);
    g_own_any = 1;
    nvn_asagiri_range_need_read(0x100000ull, 0x2000ull);
    CHECK(mock_read_calls == 1 && mock_write_calls == 0);
    check_range(&mock_read_ranges[0], 0x100000ull, 0x2000ull);
    CHECK(mock_own_acquire_calls == 1);
    CHECK(mock_own_acquire_addr == 0x100000ull && mock_own_acquire_size == 0x2000ull);
    CHECK(mock_own_drop_calls == 0 && mock_vk_lock_calls == 1 && mock_vk_lock_depth == 0);

    /* A legacy entry is not pre-landed by the range read path. */
    reset_counts();
    set_own_lookup(legacy, 1);
    g_own_any = 1;
    nvn_asagiri_range_need_read(0x100000ull, 0x2000ull);
    CHECK(mock_read_calls == 1 && mock_own_acquire_calls == 0);
    CHECK(mock_own_drop_calls == 0 && mock_vk_lock_depth == 0);
}

static void test_cpu_alias_forward(void) {
    static const MockAlias read_pairs[] = {{0x500000ull, 0x1000ull}, {0x600000ull, 0x200ull}};
    reset_counts();
    set_alias_pairs(read_pairs, 2);
    nvn_asagiri_range_need_read_cpu(0x770000ull, 0x3000ull);
    CHECK(mock_alias_calls == 1);
    CHECK(mock_aliases_cpu == 0x770000ull && mock_aliases_length == 0x3000ull);
    CHECK(mock_read_calls == 2 && mock_write_calls == 0);
    CHECK(mock_read_instance == mock_created);
    check_range(&mock_read_ranges[0], 0x500000ull, 0x1000ull);
    check_range(&mock_read_ranges[1], 0x600000ull, 0x200ull);

    static const MockAlias write_pairs[] = {
        {0x800000ull, 0x400ull}, {0x900000ull, 0x80ull}, {0xA00000ull, 0x20ull}};
    reset_counts();
    set_alias_pairs(write_pairs, 3);
    nvn_asagiri_range_need_write_cpu(0x880000ull, 0x5000ull);
    CHECK(mock_alias_calls == 1);
    CHECK(mock_aliases_cpu == 0x880000ull && mock_aliases_length == 0x5000ull);
    CHECK(mock_write_calls == 3 && mock_read_calls == 0);
    CHECK(mock_write_instance == mock_created);
    for (int i = 0; i < 3; i++) check_range(&mock_write_ranges[i], write_pairs[i].gva, write_pairs[i].length);

    /* More pairs than the stack buffer: every pair is still forwarded in order. */
    MockAlias many[MOCK_MANY_ALIASES];
    for (int i = 0; i < MOCK_MANY_ALIASES; i++) {
        many[i].gva = 0xB00000ull + (uint64_t)i * 0x1000ull;
        many[i].length = 0x80ull + (uint64_t)i;
    }
    reset_counts();
    set_alias_pairs(many, MOCK_MANY_ALIASES);
    nvn_asagiri_range_need_read_cpu(0xCC0000ull, 0x10000ull);
    CHECK(mock_alias_calls == 1);
    CHECK(mock_read_calls == MOCK_MANY_ALIASES && mock_write_calls == 0);
    for (int i = 0; i < MOCK_MANY_ALIASES; i++) check_range(&mock_read_ranges[i], many[i].gva, many[i].length);

    /* No alias: Asagiri is not called. */
    reset_counts();
    nvn_asagiri_range_need_read_cpu(0xDD0000ull, 0x1000ull);
    nvn_asagiri_range_need_write_cpu(0xDD0000ull, 0x1000ull);
    CHECK(mock_alias_calls == 2);
    CHECK(mock_read_calls == 0 && mock_write_calls == 0);
}

static void test_fallback_and_shutdown_guards(void) {
    reset_counts();
    mock_gmmu_mode = 3;
    __atomic_store_n(&g_asagiri_active, 0, __ATOMIC_RELEASE);
    nvn_asagiri_range_need_read(0x1000u, 0x100u);
    nvn_asagiri_range_need_write(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_write_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_all();
    nvn_asagiri_range_need_write_all();
    CHECK(mock_gmmu_run_calls == 0);
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_alias_calls == 0);
    CHECK(mock_log_calls == 0);
    __atomic_store_n(&g_asagiri_active, 1, __ATOMIC_RELEASE);

    reset_counts();
    mock_gmmu_mode = 3;
    __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
    nvn_asagiri_range_need_read(0x1000u, 0x100u);
    nvn_asagiri_range_need_write(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_write_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_all();
    nvn_asagiri_range_need_write_all();
    CHECK(mock_gmmu_run_calls == 0);
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_alias_calls == 0);
    CHECK(mock_log_calls == 0);
    CHECK(nvn_asagiri_fallen_back() == 1);
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);

    reset_counts();
    mock_gmmu_mode = 3;
    __atomic_store_n(&g_asagiri_shutting_down, 1, __ATOMIC_SEQ_CST);
    nvn_asagiri_range_need_read(0x1000u, 0x100u);
    nvn_asagiri_range_need_write(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_write_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_all();
    nvn_asagiri_range_need_write_all();
    CHECK(mock_gmmu_run_calls == 0);
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_alias_calls == 0);
    CHECK(__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) == 0);
    CHECK(mock_log_calls == 0);
    __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);
}

static void test_unsupported_and_errors(void) {
    /* UNSUPPORTED logs once per direction and never latches the fallback. */
    reset_counts();
    mock_read_result = ASAGIRI_RESULT_UNSUPPORTED;
    nvn_asagiri_range_need_read(0x1000u, 0x100u);
    CHECK(mock_read_calls == 1);
    CHECK(mock_log_calls == 1);
    CHECK(nvn_asagiri_fallen_back() == 0);
    nvn_asagiri_range_need_read(0x2000u, 0x100u);
    CHECK(mock_read_calls == 2);
    CHECK(mock_log_calls == 1);
    CHECK(nvn_asagiri_fallen_back() == 0);

    reset_counts();
    mock_write_result = ASAGIRI_RESULT_UNSUPPORTED;
    nvn_asagiri_range_need_write(0x3000u, 0x200u);
    nvn_asagiri_range_need_write(0x4000u, 0x200u);
    CHECK(mock_write_calls == 2);
    CHECK(mock_log_calls == 1);
    CHECK(nvn_asagiri_fallen_back() == 0);

    /* Every other error result warns per call and never latches the fallback. */
    reset_counts();
    mock_read_result = ASAGIRI_RESULT_INVALID_ARGUMENT;
    nvn_asagiri_range_need_read(0x5000u, 0x40u);
    CHECK(mock_read_calls == 1);
    CHECK(mock_log_calls == 1);
    CHECK(nvn_asagiri_fallen_back() == 0);
    nvn_asagiri_range_need_read(0x6000u, 0x40u);
    CHECK(mock_read_calls == 2);
    CHECK(mock_log_calls == 2);
    CHECK(nvn_asagiri_fallen_back() == 0);

    reset_counts();
    mock_write_result = ASAGIRI_RESULT_OUT_OF_MEMORY;
    nvn_asagiri_range_need_write(0x7000u, 0x80u);
    CHECK(mock_write_calls == 1);
    CHECK(mock_log_calls == 1);
    CHECK(nvn_asagiri_fallen_back() == 0);

    reset_counts();
    mock_read_result = ASAGIRI_RESULT_UNSUPPORTED;
    nvn_asagiri_range_need_read_all();
    mock_write_result = ASAGIRI_RESULT_UNSUPPORTED;
    nvn_asagiri_range_need_write_all();
    CHECK(mock_read_calls == 1 && mock_write_calls == 1);
    CHECK(nvn_asagiri_fallen_back() == 0);
    reset_counts();
}

static void test_cpu_alias_single_admission(void) {
    static const MockAlias pairs[] = {{0x500000ull, 0x1000ull}, {0x600000ull, 0x200ull}, {0x700000ull, 0x80ull}};
    reset_counts();
    reset_deferred_state();
    set_alias_pairs(pairs, 3);
    mock_admission_bad = 0;
    mock_alias_admission_seen = -1;
    mock_range_hook = admission_range_hook;
    mock_alias_hook = admission_alias_hook;
    nvn_asagiri_range_need_read_cpu(0x770000ull, 0x3000ull);
    CHECK(mock_read_calls == 3);
    CHECK(mock_alias_admission_seen == 1);
    CHECK(mock_admission_bad == 0);
    CHECK(__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) == 0);
    mock_range_hook = NULL;
    mock_alias_hook = NULL;
}

static void test_object_event_gate(void) {
    reset_counts();
    mock_object_changed_calls = 0;
    mock_object_removed_calls = 0;
    mock_object_gate_bad = 0;
    mock_object_event_hook = object_event_gate_hook;
    nvn_asagiri_object_changed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    nvn_asagiri_object_removed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    CHECK(mock_object_changed_calls == 1 && mock_object_removed_calls == 1);
    CHECK(mock_object_gate_bad == 0);
    CHECK(__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) == 0);
    mock_object_changed_calls = 0;
    mock_object_removed_calls = 0;
    __atomic_store_n(&g_asagiri_shutting_down, 1, __ATOMIC_SEQ_CST);
    nvn_asagiri_object_changed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    nvn_asagiri_object_removed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    CHECK(mock_object_changed_calls == 0 && mock_object_removed_calls == 0);
    __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
    nvn_asagiri_object_changed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    nvn_asagiri_object_removed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    CHECK(mock_object_changed_calls == 0 && mock_object_removed_calls == 0);
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);
    mock_object_event_hook = NULL;
}

static void test_defer_time_drops_owned(void) {
    const OwnRange one[] = {
        {.addr = AS_BASE + 0x1000ull, .size = 0x1000ull, .res = &g_asagiri_own_res},
    };
    static const OwnRange at_2000[] = {
        {.addr = 0x2000ull, .size = 0x20ull, .res = &g_asagiri_own_res},
    };
    static const OwnRange at_3000[] = {
        {.addr = 0x3000ull, .size = 0x30ull, .res = &g_asagiri_own_res},
    };
    static const OwnRange at_4000[] = {
        {.addr = 0x4000ull, .size = 0x40ull, .res = &g_asagiri_own_res},
    };
    /* The deferred-write entry points and need_write_cpu drop stale ownership under vk_lock. */
    reset_counts();
    reset_deferred_state();
    set_own_lookup(at_2000, 1);
    g_own_any = 1;
    nvn_asagiri_range_defer_write(0x2000ull, 0x20ull);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == 0x2000ull && mock_own_drop_size == 0x20ull);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
    CHECK(t_asagiri_deferred.count == 1);

    reset_counts();
    reset_deferred_state();
    set_own_lookup(at_3000, 1);
    g_own_any = 1;
    nvn_asagiri_range_defer_write_cpu(0x3000ull, 0x30ull);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == 0x3000ull && mock_own_drop_size == 0x30ull);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);

    reset_counts();
    reset_deferred_state();
    set_own_lookup(one, 1);
    g_own_any = 1;
    nvn_asagiri_range_defer_write_all();
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == one[0].addr && mock_own_drop_size == one[0].size);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);

    reset_counts();
    set_own_lookup(at_4000, 1);
    g_own_any = 1;
    nvn_asagiri_range_need_write_cpu(0x4000ull, 0x40ull);
    CHECK(mock_own_drop_calls == 1);
    CHECK(mock_own_drop_addr == 0x4000ull && mock_own_drop_size == 0x40ull);
    CHECK(mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);

    /* No owned bytes: no lock and no drop. */
    reset_counts();
    reset_deferred_state();
    nvn_asagiri_range_defer_write(0x2000ull, 0x20ull);
    nvn_asagiri_range_defer_write_cpu(0x3000ull, 0x30ull);
    set_own_lookup(one, 1);
    nvn_asagiri_range_defer_write_all();
    set_own_lookup(one, 1);
    nvn_asagiri_range_need_write_cpu(0x4000ull, 0x40ull);
    CHECK(mock_own_drop_calls == 0 && mock_vk_lock_calls == 0);

    /* Inside own_land the drops leave the landing alone. */
    reset_counts();
    reset_deferred_state();
    g_own_any = 1;
    mock_own_land_active = 1;
    nvn_asagiri_range_defer_write(0x2000ull, 0x20ull);
    nvn_asagiri_range_defer_write_cpu(0x3000ull, 0x30ull);
    set_own_lookup(one, 1);
    nvn_asagiri_range_defer_write_all();
    set_own_lookup(one, 1);
    nvn_asagiri_range_need_write_cpu(0x4000ull, 0x40ull);
    CHECK(mock_own_drop_calls == 0 && mock_vk_lock_calls == 0);

    /* An inactive or fallen-back bridge still drops: stale traps clear after fallback. */
    reset_counts();
    reset_deferred_state();
    set_own_lookup(at_2000, 1);
    g_own_any = 1;
    __atomic_store_n(&g_asagiri_active, 0, __ATOMIC_RELEASE);
    nvn_asagiri_range_defer_write(0x2000ull, 0x20ull);
    CHECK(mock_own_drop_calls == 1 && mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
    __atomic_store_n(&g_asagiri_active, 1, __ATOMIC_RELEASE);
    reset_counts();
    reset_deferred_state();
    set_own_lookup(at_3000, 1);
    g_own_any = 1;
    __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
    nvn_asagiri_range_defer_write_cpu(0x3000ull, 0x30ull);
    CHECK(mock_own_drop_calls == 1 && mock_own_drop_lock_depth == 1 && mock_vk_lock_depth == 0);
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);

    /* Flushing the deferred writes makes zero vk_lock and zero own_drop calls. */
    reset_counts();
    reset_deferred_state();
    set_own_lookup(at_2000, 1);
    g_own_any = 1;
    nvn_asagiri_range_defer_write(0x2000ull, 0x20ull);
    CHECK(mock_own_drop_calls == 1);
    reset_counts();
    g_own_any = 1;
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_write_calls == 1);
    CHECK(mock_vk_lock_calls == 0 && mock_own_drop_calls == 0);
    reset_deferred_state();
}

static void test_deferred_order(void) {
    reset_counts();
    reset_deferred_state();
    nvn_asagiri_range_defer_write(0x2000ull, 0x20ull);
    nvn_asagiri_range_defer_write_all();
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_event_count == 0);
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_read_calls == 0 && mock_write_calls == 2);
    CHECK(mock_event_count == 2);
    CHECK(mock_events[0].is_write == 1 && mock_events[0].address == 0x2000ull && mock_events[0].length == 0x20ull);
    CHECK(mock_events[1].is_write == 1 && mock_events[1].address == ASAGIRI_RANGE_ALL_ADDRESS &&
          mock_events[1].length == ASAGIRI_RANGE_ALL_LENGTH);
    CHECK(t_asagiri_deferred.count == 0 && !t_asagiri_deferred.write_all);
    reset_counts();
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_event_count == 0);
}

static void test_deferred_overflow(void) {
    reset_counts();
    reset_deferred_state();
    for (uint32_t i = 0; i < ASAGIRI_DEFERRED_MAX; i++)
        nvn_asagiri_range_defer_write(0x1000ull + (uint64_t)i * 0x10ull, 0x10ull);
    nvn_asagiri_range_defer_write(0x9000ull, 0x10ull);
    CHECK(t_asagiri_deferred.count == ASAGIRI_DEFERRED_MAX);
    CHECK(t_asagiri_deferred.write_all == 1);
    CHECK(mock_read_calls == 0 && mock_write_calls == 0);
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_read_calls == 0 && mock_write_calls == (int)ASAGIRI_DEFERRED_MAX + 1);
    CHECK(mock_event_count == (int)ASAGIRI_DEFERRED_MAX + 1);
    CHECK(mock_events[0].is_write == 1 && mock_events[0].address == 0x1000ull);
    CHECK(mock_events[ASAGIRI_DEFERRED_MAX - 1].address == 0x1000ull + (ASAGIRI_DEFERRED_MAX - 1) * 0x10ull);
    CHECK(mock_events[ASAGIRI_DEFERRED_MAX].is_write == 1 &&
          mock_events[ASAGIRI_DEFERRED_MAX].address == ASAGIRI_RANGE_ALL_ADDRESS &&
          mock_events[ASAGIRI_DEFERRED_MAX].length == ASAGIRI_RANGE_ALL_LENGTH);
}

static int mock_reentrant_seen;
static void reentrant_range_hook(int is_write, uint64_t address, uint64_t length) {
    (void)is_write;
    (void)length;
    if (address == 0x4000ull && !mock_reentrant_seen) {
        mock_reentrant_seen = 1;
        nvn_asagiri_range_defer_write(0x5000ull, 0x40ull);
    }
}

static void test_deferred_reentrant_flush(void) {
    reset_counts();
    reset_deferred_state();
    nvn_asagiri_range_defer_write(0x4000ull, 0x20ull);
    mock_reentrant_seen = 0;
    mock_range_hook = reentrant_range_hook;
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_reentrant_seen == 1);
    CHECK(mock_write_calls == 1 && mock_event_count == 1);
    CHECK(mock_events[0].address == 0x4000ull && mock_events[0].length == 0x20ull);
    CHECK(t_asagiri_deferred.count == 1 && t_asagiri_deferred.calls[0].gva == 0x5000ull &&
          t_asagiri_deferred.calls[0].len == 0x40ull);
    mock_range_hook = NULL;
    reset_counts();
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_write_calls == 1 && mock_event_count == 1);
    CHECK(mock_events[0].address == 0x5000ull && mock_events[0].length == 0x40ull);
    CHECK(t_asagiri_deferred.count == 0);
}

static void test_deferred_flush_skips(void) {
    reset_counts();
    reset_deferred_state();
    nvn_asagiri_range_defer_write(0x1000ull, 0x10ull);
    __atomic_store_n(&g_asagiri_active, 0, __ATOMIC_RELEASE);
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_write_calls == 0 && mock_event_count == 0 && t_asagiri_deferred.count == 0);
    __atomic_store_n(&g_asagiri_active, 1, __ATOMIC_RELEASE);
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_write_calls == 0);

    reset_counts();
    reset_deferred_state();
    nvn_asagiri_range_defer_write(0x2000ull, 0x20ull);
    __atomic_store_n(&g_asagiri_shutting_down, 1, __ATOMIC_SEQ_CST);
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_write_calls == 0 && mock_event_count == 0 && t_asagiri_deferred.count == 0);
    __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);

    reset_counts();
    reset_deferred_state();
    nvn_asagiri_range_defer_write(0x3000ull, 0x30ull);
    __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
    nvn_asagiri_range_flush_deferred();
    CHECK(mock_write_calls == 0 && mock_event_count == 0 && t_asagiri_deferred.count == 0);
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);

    reset_counts();
    reset_deferred_state();
    __atomic_store_n(&g_asagiri_active, 0, __ATOMIC_RELEASE);
    nvn_asagiri_range_defer_write(0x4000ull, 0x40ull);
    CHECK(t_asagiri_deferred.count == 0);
    __atomic_store_n(&g_asagiri_active, 1, __ATOMIC_RELEASE);
    reset_counts();
    reset_deferred_state();
}

static void test_shutdown_skips(void) {
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);
    const int destroy_before = mock_destroy_calls;
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == destroy_before + 1);
    CHECK(mock_destroyed == mock_created);
    CHECK(nvn_asagiri_active() == 0);
    reset_counts();
    nvn_asagiri_range_need_read(0x1000u, 0x100u);
    nvn_asagiri_range_need_write(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_write_cpu(0x1000u, 0x100u);
    nvn_asagiri_range_need_read_all();
    nvn_asagiri_range_need_write_all();
    CHECK(mock_read_calls == 0 && mock_write_calls == 0 && mock_alias_calls == 0);
    CHECK(mock_log_calls == 0);
}

int main(void) {
    test_interface_v4();
    set_vulkan_handles();
    g_mem = mock_guest_memory;
    test_inactive();
    start_asagiri();
    test_memory_find();
    test_memory_find_mirror_override();
    test_memory_find_run();
    test_memory_find_run_mirror_override();
    test_memory_find_run_drops_asagiri_owned();
    test_range_write_drops_owned();
    test_range_all_bounded_drop();
    test_own_drop_leaves_other_owners();
    test_range_forward();
    test_range_read_multi_run();
    test_range_read_lands_asagiri_owned();
    test_cpu_alias_forward();
    test_fallback_and_shutdown_guards();
    test_unsupported_and_errors();
    test_cpu_alias_single_admission();
    test_object_event_gate();
    test_defer_time_drops_owned();
    test_deferred_order();
    test_deferred_overflow();
    test_deferred_reentrant_flush();
    test_deferred_flush_skips();
    test_shutdown_skips();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("nvn_asagiri_memory: ok\n");
    return 0;
}
#else
int main(void) {
    printf("nvn_asagiri_memory: SNX_HAVE_ASAGIRI is not set\n");
    return 0;
}
#endif
