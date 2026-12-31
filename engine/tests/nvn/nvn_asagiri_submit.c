/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri submission path (gpu/nvn/nvn_asagiri.c): frame serialization, the fence lifecycle, the ready callback
   and the fallback latch, with mocks for the Asagiri and Vulkan calls. */
#include "nx/gpu/nvn/nvn_asagiri.h"
#include <stdio.h>

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "nx/gpu/vk/vk.h"

static VkPhysicalDeviceMemoryProperties mock_memory_properties;
static int mock_memory_properties_calls;

void vmaGetMemoryProperties(VmaAllocator allocator, const VkPhysicalDeviceMemoryProperties** out_properties) {
    (void)allocator;
    mock_memory_properties_calls++;
    if (!out_properties) return;
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 1u;
    mock_memory_properties.memoryTypes[0].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    *out_properties = &mock_memory_properties;
}

/* Shorter shutdown wait bound so the timeout test does not sleep. */
#define NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT 1
#define NVN_ASAGIRI_SHUTDOWN_WAIT_MS 0
#define NVN_ASAGIRI_SHUTDOWN_WAIT_NS 0
#define ASAGIRI_SUBMIT_TEST
#include "nvn_asagiri_test_mocks.h"
static unsigned mock_allocations, fail_allocation;
static void* count_calloc(size_t n, size_t size) {
    mock_allocations++;
    if (mock_allocations == fail_allocation) return NULL;
    return calloc(n, size);
}
#define calloc count_calloc
#include "nx/gpu/nvn/nvn_asagiri.c"
#undef calloc

/* Effect-state mocks for the vfog host-buffer override test. */
static int mock_effect_state_ready, mock_mute_ready;
static int mock_store_frame_result = 1, mock_store_frame_calls, mock_mute_build_calls;
static int mock_clear_vfog_on_calls, mock_vfog_direct_disabled;
static uint64_t mock_clear_vfog_on_token;
static uint32_t mock_mute_size = 1040u;
static uint8_t mock_mute_source[1040u];

int asagiri_effects_prepare_submission(NvnAsagiriBuffer* buffers, uint32_t count, AsagiriEffectFrameState* out_state) {
    (void)buffers;
    (void)count;
    if (!out_state) return 0;
    memset(out_state, 0, sizeof *out_state);
    if (!mock_effect_state_ready) return 1;
    out_state->valid = 1;
    out_state->vfog_lit.valid = 1;
    out_state->vfog_lit.bank3_valid = 1;
    out_state->vfog_lit.bank3_addr = 0x400140ull;
    out_state->vfog_lit.bank3_size = mock_mute_size;
    return 1;
}
int asagiri_effects_store_frame(uint64_t sync_token, uint64_t frame_number, const AsagiriEffectFrameState* state) {
    (void)sync_token;
    (void)frame_number;
    (void)state;
    mock_store_frame_calls++;
    return mock_store_frame_result;
}
void asagiri_effects_clear_vfog_on(uint64_t sync_token) {
    mock_clear_vfog_on_calls++;
    mock_clear_vfog_on_token = sync_token;
}
int vk_vfog_direct_disabled(void) { return mock_vfog_direct_disabled; }
int asagiri_effects_build_vfog_mute(const AsagiriEffectFrameState* state, uint8_t** out_bytes, uint32_t* out_size) {
    mock_mute_build_calls++;
    if (out_bytes) *out_bytes = NULL;
    if (out_size) *out_size = 0;
    if (!mock_mute_ready || !state || !state->vfog_lit.bank3_valid || !out_bytes || !out_size) return 0;
    const uint32_t size = state->vfog_lit.bank3_size;
    if (size < 1040u || size > sizeof mock_mute_source) return 0;
    uint8_t* bytes = malloc(size);
    if (!bytes) return 0;
    memcpy(bytes, mock_mute_source, size);
    memset(bytes + 1020u, 0, 4u);
    *out_bytes = bytes;
    *out_size = size;
    return 1;
}
void asagiri_effects_mark_recorded(uint64_t sync_token) { (void)sync_token; }
void asagiri_effects_retire_submission(uint64_t sync_token) { (void)sync_token; }
void asagiri_effects_on_effect_point(const char* point_name, VkCommandBuffer cb,
                                     const AsagiriEffectTargetDesc* targets, uint32_t target_count) {
    (void)point_name;
    (void)cb;
    (void)targets;
    (void)target_count;
}
void asagiri_effects_shutdown(void) {}

enum {
    MOCK_MAX_LISTS = 8,
    MOCK_MAX_CBS = 32,
    MOCK_SERIALIZED_BASE_BYTES = 24,
    /* 16-byte entry header + 24-byte BIND_TARGET_NAME payload (16-byte header + "present" padded to 8). */
    MOCK_PRESENT_BIND_BYTES = 40,
    MOCK_PRESENT_PAYLOAD_BYTES = 24
};

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* ------------------------------------------------------------ Asagiri and list mocks */
static int mock_create_calls, mock_destroy_calls, mock_submit_calls;
static asagiri_result mock_create_result, mock_submit_result;
static asagiri_create_info mock_info;
static asagiri* mock_created;
static asagiri* mock_submitted_instance;
static int mock_instance_marker;
static asagiri_submission mock_submission;
static asagiri_command_list mock_submission_lists[MOCK_MAX_LISTS];
static uint32_t mock_host_buffer_count;
static int mock_host_buffers_null;
static asagiri_host_buffer_bind mock_host_bind;
static uint8_t mock_host_data[2048];

static int mock_find_calls, mock_serialize_calls, mock_buffer_free_calls, mock_serialize_budget_exhausted;
static NvnListStore mock_store;
static PMutex mock_lists_lock = PMUTEX_INIT;
static int mock_lists_lock_depth;
static NvnOpList mock_oplist;
static const void* mock_expected_data[MOCK_MAX_LISTS];
static size_t mock_expected_used[MOCK_MAX_LISTS];

asagiri_result asagiri_create(const asagiri_create_info* info, asagiri** out_instance) {
    mock_create_calls++;
    if (info) mock_info = *info;
    if (mock_create_result != ASAGIRI_RESULT_OK) return mock_create_result;
    if (!out_instance) return ASAGIRI_RESULT_INVALID_ARGUMENT;
    mock_created = (asagiri*)&mock_instance_marker;
    *out_instance = mock_created;
    return ASAGIRI_RESULT_OK;
}

static asagiri* mock_destroyed_instance;
static int mock_range_read_calls_at_destroy;
static int mock_range_read_calls;

asagiri_result asagiri_destroy(asagiri* instance) {
    mock_destroyed_instance = instance;
    mock_range_read_calls_at_destroy = mock_range_read_calls;
    mock_destroy_calls++;
    return ASAGIRI_RESULT_OK;
}

static int mock_vk_rec_sync_calls;
static int mock_rec_sync_at_submit;

asagiri_result asagiri_submission_submit(asagiri* instance, const asagiri_submission* submission,
                                         const char** out_reason) {
    mock_submit_calls++;
    mock_submitted_instance = instance;
    mock_rec_sync_at_submit = mock_vk_rec_sync_calls;
    CHECK(mock_lists_lock_depth == 0);
    if (submission) {
        mock_submission = *submission;
        mock_host_buffer_count = submission->host_buffer_count;
        mock_host_buffers_null = submission->host_buffers == NULL;
        memset(&mock_host_bind, 0, sizeof mock_host_bind);
        memset(mock_host_data, 0, sizeof mock_host_data);
        if (submission->host_buffer_count != 0 && submission->host_buffers != NULL) {
            mock_host_bind = submission->host_buffers[0];
            if (submission->host_buffers[0].data && submission->host_buffers[0].size <= sizeof mock_host_data)
                memcpy(mock_host_data, submission->host_buffers[0].data, (size_t)submission->host_buffers[0].size);
        }
        uint32_t n = submission->command_list_count < MOCK_MAX_LISTS ? submission->command_list_count : MOCK_MAX_LISTS;
        for (uint32_t i = 0; i < n; i++) mock_submission_lists[i] = submission->command_lists[i];
    }
    if (mock_submit_result == ASAGIRI_RESULT_UNSUPPORTED) {
        const asagiri_vulkan_handle cb = 123;
        mock_info.callbacks.command_buffers_ready(NULL, submission->sync_token, &cb, 1);
    }
    if (mock_submit_result == ASAGIRI_RESULT_UNSUPPORTED && out_reason) *out_reason = "unsupported op";
    return mock_submit_result;
}

void pm_lock_shared(PMutex* m) { (void)m; }
void pm_unlock_shared(PMutex* m) { (void)m; }
void pm_lock(PMutex* m) {
    if (m == &mock_lists_lock) mock_lists_lock_depth++;
}

void pm_unlock(PMutex* m) {
    if (m == &mock_lists_lock) mock_lists_lock_depth--;
}

NvnListStore* nvn_asagiri_lists_store(void) { return &mock_store; }
PMutex* nvn_asagiri_lists_lock(void) { return &mock_lists_lock; }

const NvnOpList* nvn_list_find(const NvnListStore* store, uint64_t handle) {
    (void)store;
    (void)handle;
    mock_find_calls++;
    CHECK(mock_lists_lock_depth > 0);
    return &mock_oplist;
}

int nvn_asagiri_emit_bind_target_name(NvnAsagiriBuffer* out, uint64_t texture_address, uint32_t texture_generation,
                                      const char* target_name) {
    (void)texture_generation;
    (void)target_name;
    if (!out) return 0;
    out->data = malloc(MOCK_PRESENT_BIND_BYTES);
    if (!out->data) return 0;
    memset(out->data, 0, MOCK_PRESENT_BIND_BYTES);
    const NvnAsagiriEntryHeader header = {NVN_ASAGIRI_OP_BIND_TARGET_NAME, MOCK_PRESENT_PAYLOAD_BYTES,
                                          MOCK_PRESENT_PAYLOAD_BYTES, 0u};
    memcpy(out->data, &header, sizeof header);
    memcpy(out->data + sizeof header, &texture_address, sizeof texture_address);
    out->used = out->cap = MOCK_PRESENT_BIND_BYTES;
    out->ops = 1;
    return 1;
}

int nvn_asagiri_serialize_list(NvnAsagiriBuffer* out, const NvnOpList* list, const NvnNativeSide* side,
                               const NvnAsagiriSerializer* ser) {
    (void)list;
    (void)side;
    CHECK(mock_lists_lock_depth > 0);
    CHECK(ser && ser->store == &mock_store);
    if (!out || mock_serialize_calls >= MOCK_MAX_LISTS) return 0;
    const int idx = mock_serialize_calls++;
    const size_t bytes = (size_t)MOCK_SERIALIZED_BASE_BYTES + (size_t)idx;
    const size_t cap = bytes + MOCK_PRESENT_BIND_BYTES; /* room for the prepended present bind on list 0 */
    if (out->cap < cap) {
        uint8_t* fresh = realloc(out->data, cap);
        if (!fresh) return 0;
        out->data = fresh;
        out->cap = cap;
    }
    memset(out->data, 0x5a, bytes);
    out->used = bytes;
    out->ops = 1;
    mock_expected_data[idx] = out->data;
    mock_expected_used[idx] = bytes + (idx == 0 ? MOCK_PRESENT_BIND_BYTES : 0u);
    if (mock_serialize_budget_exhausted && ser->stats) ser->stats->budget_exhausted = 1;
    return 1;
}

void nvn_asagiri_buffer_free(NvnAsagiriBuffer* buffer) {
    if (!buffer) return;
    mock_buffer_free_calls++;
    free(buffer->data);
    *buffer = (NvnAsagiriBuffer){0};
}

/* ------------------------------------------------------------ Vulkan and runtime mocks */
VkState g_vk;
int g_nvn_asagiri_native;

static int mock_log_calls, mock_warn_calls;
static char mock_last_warn[256];
static int mock_fatal_calls;

void logf_(int lvl, const char* fmt, ...) {
    mock_log_calls++;
    if (lvl == 0) mock_warn_calls++;
    va_list ap;
    va_start(ap, fmt);
    if (lvl == 0 && fmt) vsnprintf(mock_last_warn, sizeof mock_last_warn, fmt, ap);
    va_end(ap);
}

void fatal(const char* fmt, ...) {
    (void)fmt;
    mock_fatal_calls++;
    exit(1);
}

static VkFence mock_created_fence = (VkFence)(uintptr_t)0x1111;
static VkFence mock_destroyed_fence;
static int mock_fence_create_calls, mock_fence_destroy_calls;
static VkResult mock_fence_create_result;

static VkResult mock_vkCreateFence(VkDevice device, const VkFenceCreateInfo* info, const VkAllocationCallbacks* alloc,
                                   VkFence* out) {
    (void)device;
    (void)info;
    (void)alloc;
    mock_fence_create_calls++;
    if (mock_fence_create_result != VK_SUCCESS) return mock_fence_create_result;
    if (out) *out = mock_created_fence;
    return VK_SUCCESS;
}

static void mock_vkDestroyFence(VkDevice device, VkFence fence, const VkAllocationCallbacks* alloc) {
    (void)device;
    (void)alloc;
    mock_fence_destroy_calls++;
    mock_destroyed_fence = fence;
}

PFN_vkCreateFence vkCreateFence = mock_vkCreateFence;
#include "nvn_asagiri_fence_mocks.h"
PFN_vkDestroyFence vkDestroyFence = mock_vkDestroyFence;

static int mock_vk_lock_calls, mock_vk_unlock_calls;
static int mock_vk_queue_lock_calls, mock_vk_queue_unlock_calls, mock_vk_queue_lock_depth;
static int mock_submit_queue_lock_depth;

void vk_lock(void) {
    mock_vk_lock_calls++;
}

void vk_unlock(void) {
    mock_vk_unlock_calls++;
}

void vk_finish(void) {}

void vk_queue_lock(void) {
    mock_vk_queue_lock_calls++;
    mock_vk_queue_lock_depth++;
}

void vk_queue_unlock(void) {
    mock_vk_queue_unlock_calls++;
    mock_vk_queue_lock_depth--;
}

void vk_rec_sync(void) { mock_vk_rec_sync_calls++; }

u64 gmmu_run(u64 gva, u64 max, u64* cpu) {
    if (cpu) *cpu = gva;
    return max;
}

static int mock_queue_submit_calls;
static VkQueue mock_submit_queue;
static uint32_t mock_submit_submit_count, mock_submit_cb_count;
static VkCommandBuffer mock_submit_cbs[MOCK_MAX_CBS];
static VkFence mock_submit_fence;
static VkResult mock_queue_submit_result;

static VkResult mock_vkQueueSubmit2(VkQueue queue, uint32_t submit_count, const VkSubmitInfo2* submits, VkFence fence) {
    mock_queue_submit_calls++;
    mock_submit_queue = queue;
    mock_submit_submit_count = submit_count;
    mock_submit_cb_count = 0;
    mock_submit_fence = fence;
    mock_submit_queue_lock_depth = mock_vk_queue_lock_depth;
    CHECK(mock_vk_queue_lock_depth > 0);
    if (submits && submit_count > 0) {
        const VkSubmitInfo2* s = &submits[0];
        mock_submit_cb_count = s->commandBufferInfoCount;
        if (s->commandBufferInfoCount) CHECK(s->pCommandBufferInfos != NULL);
        const uint32_t n = s->commandBufferInfoCount < MOCK_MAX_CBS ? s->commandBufferInfoCount : MOCK_MAX_CBS;
        for (uint32_t i = 0; i < n; i++) mock_submit_cbs[i] = s->pCommandBufferInfos[i].commandBuffer;
    }
    return mock_queue_submit_result;
}

PFN_vkQueueSubmit2 vkQueueSubmit2 = mock_vkQueueSubmit2;

/* ------------------------------------------------------------ Range and alias mocks */
void gmem_read_code_raw(u64 gva, void* dst, u64 size) {
    (void)gva;
    if (dst && size) memset(dst, 0, (size_t)size);
}

static u8 mock_gmem_ptr_buffer[0x3000];

u8* gmem_ptr_untracked(u64 gva, u64 size) {
    if (gva >= 0x100000ull && gva - 0x100000ull < 0x2000ull && size <= 0x2000ull - (gva - 0x100000ull))
        return mock_gmem_ptr_buffer + (gva - 0x100000ull);
    if (gva >= 0x104000ull && gva - 0x104000ull < 0x1000ull && size <= 0x1000ull - (gva - 0x104000ull))
        return mock_gmem_ptr_buffer + 0x2000ull + (gva - 0x104000ull);
    return NULL;
}

void gmmu_aliases(u64 cpu, u64 size, void (*fn)(void* ctx, u64 gva, u64 n), void* ctx) {
    (void)cpu;
    (void)size;
    (void)fn;
    (void)ctx;
}

static asagiri_result mock_range_read_result = ASAGIRI_RESULT_OK;
static asagiri_range mock_range_read_last;
static asagiri* mock_range_read_instance;
static int mock_range_read_fallen_back;

asagiri_result asagiri_range_need_read(asagiri* instance, const asagiri_range* range) {
    mock_range_read_calls++;
    mock_range_read_instance = instance;
    if (range) mock_range_read_last = *range;
    mock_range_read_fallen_back = __atomic_load_n(&g_asagiri_fallen_back, __ATOMIC_ACQUIRE);
    return mock_range_read_result;
}

asagiri_result asagiri_range_need_write(asagiri* instance, const asagiri_range* range) {
    (void)instance;
    (void)range;
    return ASAGIRI_RESULT_OK;
}

int nvn_pool_range_fits(u64 pool_size, u64 offset, u64 size) {
    return offset <= pool_size && size <= pool_size - offset;
}

u64 nvn_memory_pool_map(u32 flags, u64 cpu_va) {
    (void)flags;
    return cpu_va;
}

VkResult vk_submit_external_cbs(const VkCommandBuffer* cbs, u32 count, VkFence fence) {
    VkCommandBufferSubmitInfo cb_infos[MOCK_MAX_CBS];
    const uint32_t n = count < MOCK_MAX_CBS ? count : MOCK_MAX_CBS;
    for (uint32_t i = 0; i < n; i++) {
        cb_infos[i] = (VkCommandBufferSubmitInfo){
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = cbs[i],
        };
    }
    const VkSubmitInfo2 si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .commandBufferInfoCount = n,
        .pCommandBufferInfos = n ? cb_infos : NULL,
    };
    vk_queue_lock();
    const VkResult r = vkQueueSubmit2(g_vk.gfx, 1u, &si, fence);
    vk_queue_unlock();
    return r;
}

/* ------------------------------------------------------------ tests */
static void set_vulkan_handles(void) {
    memset(&g_vk, 0, sizeof g_vk);
    g_vk.dev = (VkDevice)(uintptr_t)0x5a;
    g_vk.gfx = (VkQueue)(uintptr_t)0x6b;
    g_vk.gfx_family = 7u;
}

static void test_inactive(void) {
    const uint64_t handles[1] = {0x1001};
    CHECK(nvn_asagiri_active() == 0);
    CHECK(nvn_asagiri_fallen_back() == 0);
    CHECK(nvn_asagiri_submit_frame(handles, 1, 1, 0x1000ull, 7u) == 0);
    CHECK(mock_find_calls == 0);
    CHECK(mock_serialize_calls == 0);
    CHECK(mock_fence_create_calls == 0);
    CHECK(mock_submit_calls == 0);
}

static void start_asagiri(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    mock_created = NULL;
    memset(&mock_info, 0, sizeof mock_info);
    mock_memory_properties_calls = 0;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(nvn_asagiri_active() == 1);
    CHECK(mock_memory_properties_calls == 1);
    CHECK(mock_info.host_memory_type_index == 0u);
    CHECK(mock_info.host_memory_coherent == 1u);
    CHECK(mock_info.callbacks.command_buffers_ready != NULL);
    CHECK(mock_info.callbacks.submission_done != NULL);
    CHECK(mock_info.callbacks.submit_readback != NULL);
    CHECK(mock_info.callbacks.range_gpu_written != NULL);
}

static void test_submit_ok(void) {
    const uint64_t handles[2] = {0x2001, 0x2002};
    mock_find_calls = mock_serialize_calls = mock_buffer_free_calls = 0;
    mock_fence_create_calls = mock_fence_destroy_calls = 0;
    mock_submit_calls = 0;
    mock_lists_lock_depth = 0;
    mock_submit_result = ASAGIRI_RESULT_OK;
    mock_created_fence = (VkFence)(uintptr_t)0x1111;
    mock_vk_rec_sync_calls = 0;
    mock_rec_sync_at_submit = 0;
    const int log_before = mock_log_calls;
    CHECK(nvn_asagiri_submit_frame(handles, 2, 1, 0x1000ull, 7u) == 1);
    CHECK(mock_vk_rec_sync_calls == 1);
    CHECK(mock_rec_sync_at_submit == 1);
    CHECK(mock_find_calls == 2);
    CHECK(mock_serialize_calls == 2);
    CHECK(mock_lists_lock_depth == 0);
    CHECK(mock_fence_create_calls == 1);
    CHECK(mock_fence_destroy_calls == 0);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_submitted_instance == mock_created);
    CHECK(mock_submission.size == sizeof(asagiri_submission));
    CHECK(mock_submission.version == ASAGIRI_INTERFACE_VERSION);
    CHECK(mock_submission.command_list_count == 2);
    CHECK(mock_submission.sync_token != 0);
    CHECK(mock_submission.frame_number != 0);
    CHECK(mock_submission.wait_semaphores == NULL);
    CHECK(mock_submission.wait_semaphore_count == 0);
    CHECK(mock_submission.signal_semaphores == NULL);
    CHECK(mock_submission.signal_semaphore_count == 0);
    CHECK(mock_submission.targets != NULL);
    CHECK(mock_submission.target_count == 1);
    if (mock_submission.targets) {
        CHECK(mock_submission.targets[0].size == (uint32_t)sizeof(asagiri_submission_target));
        CHECK(mock_submission.targets[0].version == ASAGIRI_INTERFACE_VERSION);
        CHECK(mock_submission.targets[0].name && strcmp(mock_submission.targets[0].name, "present") == 0);
        CHECK(mock_submission.targets[0].entry_layout == (uint32_t)VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK(mock_submission.targets[0].exit_layout == (uint32_t)VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    CHECK(mock_submission.completion_fence == (asagiri_vulkan_handle)(uintptr_t)mock_created_fence);
    CHECK(mock_submission.is_frame_last == 1);
    for (uint32_t i = 0; i < 2; i++) {
        CHECK(mock_submission_lists[i].size == sizeof(asagiri_command_list));
        CHECK(mock_submission_lists[i].version == ASAGIRI_INTERFACE_VERSION);
        CHECK(mock_submission_lists[i].data == mock_expected_data[i]);
        CHECK(mock_submission_lists[i].length == mock_expected_used[i]);
    }
    CHECK(mock_buffer_free_calls == 0);
    CHECK(mock_log_calls == log_before);
    const uint64_t token = mock_submission.sync_token;

    const asagiri_vulkan_handle cbs[2] = {0xa1, 0xa2};
    mock_vk_lock_calls = mock_vk_unlock_calls = 0;
    mock_vk_queue_lock_calls = mock_vk_queue_unlock_calls = 0;
    mock_vk_queue_lock_depth = 0;
    mock_queue_submit_calls = 0;
    mock_info.callbacks.command_buffers_ready(NULL, token, cbs, 2);
    CHECK(mock_vk_lock_calls == 0 && mock_vk_unlock_calls == 0);
    CHECK(mock_vk_queue_lock_calls == 1);
    CHECK(mock_vk_queue_unlock_calls == 1);
    CHECK(mock_vk_queue_lock_depth == 0);
    CHECK(mock_submit_queue_lock_depth == 1);
    CHECK(mock_queue_submit_calls == 1);
    CHECK(mock_submit_queue == g_vk.gfx);
    CHECK(mock_submit_submit_count == 1);
    CHECK(mock_submit_cb_count == 2);
    CHECK(mock_submit_cbs[0] == (VkCommandBuffer)(uintptr_t)cbs[0]);
    CHECK(mock_submit_cbs[1] == (VkCommandBuffer)(uintptr_t)cbs[1]);
    CHECK(mock_submit_fence == mock_created_fence);
    CHECK(mock_fatal_calls == 0);

    const uint32_t counts[] = {1, 16, 17, 32};
    asagiri_vulkan_handle batch[MOCK_MAX_CBS];
    for (unsigned i = 0; i < MOCK_MAX_CBS; i++) batch[i] = 0x100 + i;
    for (unsigned i = 0; i < sizeof counts / sizeof *counts; i++) {
        mock_allocations = 0;
        mock_info.callbacks.command_buffers_ready(NULL, token, batch, counts[i]);
        CHECK(mock_allocations == (counts[i] > 16));
        CHECK(mock_submit_cb_count == counts[i] && mock_submit_fence == mock_created_fence);
        for (unsigned j = 0; j < counts[i]; j++)
            CHECK(mock_submit_cbs[j] == (VkCommandBuffer)(uintptr_t)batch[j]);
    }

    mock_info.callbacks.submission_done(NULL, token);
    CHECK(!mock_fence_destroy_calls && !mock_fences_reset && g_asagiri_fence_pool_count == 1);
    CHECK(g_asagiri_scratch.cap == 2 && g_asagiri_in_flight == NULL);
    void* data = g_asagiri_scratch.buffers[0].data;
    mock_serialize_calls = 0;
    CHECK(nvn_asagiri_submit_frame(handles, 2, 1, 0x1000ull, 7u));
    CHECK(mock_fence_create_calls == 1 && mock_fences_reset == 1);
    CHECK(g_asagiri_scratch.buffers[0].data == data);
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    nvn_asagiri_shutdown();
    CHECK(mock_fence_destroy_calls == 1 && mock_destroyed_fence == mock_created_fence);
    CHECK(!g_asagiri_scratch.buffers && !g_asagiri_scratch.cmd_lists && !g_asagiri_fence_pool_count);
    CHECK(mock_buffer_free_calls == 2);
}

static void test_scratch_limits(void) {
    AsagiriSubmitScratch first, other;
    CHECK(asagiri_scratch_take(1, &first));
    first.buffers[0].data = malloc(8);
    first.buffers[0].cap = 8;
    void* data = first.buffers[0].data;
    asagiri_scratch_put(&first);

    /* Fail the second allocation during growth. The old buffer must still be usable. */
    fail_allocation = mock_allocations + 2;
    CHECK(!asagiri_scratch_take(2, &first));
    fail_allocation = 0;
    CHECK(asagiri_scratch_take(2, &first));
    CHECK(first.buffers[0].data == data && !first.buffers[1].data);
    CHECK(asagiri_scratch_take(1, &other));
    CHECK(first.buffers != other.buffers);
    first.buffers[0].cap = ASAGIRI_SCRATCH_BUFFER_KEEP_MAX + 1;
    asagiri_scratch_put(&first);
    asagiri_scratch_put(&other);
    CHECK(g_asagiri_scratch.cap == 2 && !g_asagiri_scratch.buffers[0].data);
    CHECK(asagiri_scratch_take(ASAGIRI_SCRATCH_SLOTS_KEEP_MAX + 1, &first));
    asagiri_scratch_put(&first);
    CHECK(!g_asagiri_scratch.cap);
}

static void test_submit_readback_fence_ownership(void) {
    CHECK(mock_info.callbacks.submit_readback != NULL);
    if (!mock_info.callbacks.submit_readback) return;
    mock_fence_create_calls = mock_fence_destroy_calls = 0;
    mock_vk_lock_calls = mock_vk_unlock_calls = 0;
    mock_vk_queue_lock_calls = mock_vk_queue_unlock_calls = 0;
    mock_vk_queue_lock_depth = 0;
    mock_queue_submit_calls = 0;
    mock_queue_submit_result = VK_SUCCESS;
    const asagiri_vulkan_handle command_buffer = (asagiri_vulkan_handle)(uintptr_t)0x5151;
    const asagiri_vulkan_handle fence = (asagiri_vulkan_handle)(uintptr_t)0x6161;
    CHECK(mock_info.callbacks.submit_readback(NULL, command_buffer, fence) == ASAGIRI_RESULT_OK);
    CHECK(mock_vk_lock_calls == 0 && mock_vk_unlock_calls == 0);
    CHECK(mock_vk_queue_lock_calls == 1 && mock_vk_queue_unlock_calls == 1);
    CHECK(mock_vk_queue_lock_depth == 0 && mock_submit_queue_lock_depth == 1);
    CHECK(mock_queue_submit_calls == 1);
    CHECK(mock_submit_fence == (VkFence)(uintptr_t)fence);
    CHECK(mock_submit_cb_count == 1u);
    CHECK(mock_submit_cbs[0] == (VkCommandBuffer)(uintptr_t)command_buffer);
    CHECK(mock_fence_destroy_calls == 0);
}

static void test_unsupported_and_fallback(void) {
    const uint64_t handles[1] = {0x3001};
    mock_find_calls = mock_serialize_calls = mock_buffer_free_calls = 0;
    mock_fence_create_calls = mock_fence_destroy_calls = 0;
    mock_submit_calls = 0;
    mock_warn_calls = 0;
    mock_last_warn[0] = '\0';
    mock_created_fence = (VkFence)(uintptr_t)0x2222;
    mock_submit_result = ASAGIRI_RESULT_UNSUPPORTED;
    mock_range_read_calls = 0;
    mock_range_read_fallen_back = -1;
    CHECK(nvn_asagiri_submit_frame(handles, 1, 1, 0x1000ull, 7u) == 0);
    CHECK(mock_range_read_calls == 1);
    CHECK(mock_range_read_instance == mock_created);
    CHECK(mock_range_read_last.address == ASAGIRI_RANGE_ALL_ADDRESS);
    CHECK(mock_range_read_last.length == ASAGIRI_RANGE_ALL_LENGTH);
    CHECK(mock_range_read_fallen_back == 0);
    CHECK(mock_fence_create_calls == 1);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_fence_destroy_calls == 1);
    CHECK(mock_destroyed_fence == mock_created_fence);
    CHECK(!mock_buffer_free_calls && !g_asagiri_fence_pool_count && mock_fences_waited == 1);
    CHECK(mock_warn_calls == 1);
    CHECK(strstr(mock_last_warn, "unsupported op") != NULL);
    CHECK(nvn_asagiri_fallen_back() == 1);
    CHECK(g_asagiri_in_flight == NULL);

    const int find_before = mock_find_calls, serialize_before = mock_serialize_calls;
    const int fence_before = mock_fence_create_calls, submit_before = mock_submit_calls;
    CHECK(nvn_asagiri_submit_frame(handles, 1, 1, 0x1000ull, 7u) == 0);
    CHECK(nvn_asagiri_fallen_back() == 1);
    CHECK(mock_find_calls == find_before);
    CHECK(mock_serialize_calls == serialize_before);
    CHECK(mock_fence_create_calls == fence_before);
    CHECK(mock_submit_calls == submit_before);
    CHECK(mock_range_read_calls == 1);
}

static void test_budget_exhausted_and_fallback(void) {
    const uint64_t handles[1] = {0x4001};
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);
    mock_find_calls = mock_serialize_calls = mock_buffer_free_calls = 0;
    mock_fence_create_calls = mock_fence_destroy_calls = 0;
    mock_submit_calls = 0;
    mock_warn_calls = 0;
    mock_last_warn[0] = '\0';
    mock_created_fence = (VkFence)(uintptr_t)0x3333;
    mock_serialize_budget_exhausted = 1;
    mock_range_read_calls = 0;
    mock_range_read_fallen_back = -1;
    CHECK(nvn_asagiri_submit_frame(handles, 1, 1, 0x1000ull, 7u) == 0);
    mock_serialize_budget_exhausted = 0;
    CHECK(mock_range_read_calls == 1);
    CHECK(mock_range_read_instance == mock_created);
    CHECK(mock_range_read_last.address == ASAGIRI_RANGE_ALL_ADDRESS);
    CHECK(mock_range_read_last.length == ASAGIRI_RANGE_ALL_LENGTH);
    CHECK(mock_range_read_fallen_back == 0);
    CHECK(mock_find_calls == 1);
    CHECK(mock_serialize_calls == 1);
    CHECK(mock_fence_create_calls == 1);
    CHECK(!mock_fence_destroy_calls && g_asagiri_fence_pool_count == 1);
    CHECK(!mock_submit_calls && !mock_buffer_free_calls);
    CHECK(mock_warn_calls == 1);
    CHECK(strstr(mock_last_warn, "op budget exhausted") != NULL);
    CHECK(nvn_asagiri_fallen_back() == 1);
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);
    mock_reset_result = VK_ERROR_DEVICE_LOST;
    CHECK(!nvn_asagiri_submit_frame(handles, 1, 1, 0x1000ull, 7u));
    CHECK(!g_asagiri_fence_pool_count && mock_fence_destroy_calls == 1);
    CHECK(mock_destroyed_fence == mock_created_fence && !mock_submit_calls);
    mock_reset_result = VK_SUCCESS;
    CHECK(g_asagiri_in_flight == NULL);
    CHECK(g_asagiri_active_calls == 0);
}

static void test_shutdown_timeout_leaks(void) {
    __atomic_store_n(&g_asagiri_active_calls, 1, __ATOMIC_SEQ_CST);
    const int destroy_before = mock_destroy_calls;
    mock_warn_calls = 0;
    mock_last_warn[0] = '\0';
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == destroy_before);
    CHECK(g_asagiri_instance != NULL);
    CHECK(nvn_asagiri_active() == 0);
    CHECK(__atomic_load_n(&g_asagiri_active, __ATOMIC_ACQUIRE) == 0);
    CHECK(g_asagiri_shutting_down == 1);
    CHECK(mock_warn_calls == 1);
    CHECK(strstr(mock_last_warn, "instance leaked") != NULL);
    __atomic_store_n(&g_asagiri_active_calls, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);
}

static void test_shutdown_drain(void) {
    __atomic_store_n(&g_asagiri_fallen_back, 0, __ATOMIC_RELEASE);
    mock_range_read_result = ASAGIRI_RESULT_OK;
    mock_range_read_calls = 0;
    mock_range_read_calls_at_destroy = 0;
    mock_range_read_fallen_back = -1;
    mock_warn_calls = 0;
    const int destroy_before = mock_destroy_calls;
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == destroy_before + 1);
    CHECK(mock_range_read_calls == 1);
    CHECK(mock_range_read_calls_at_destroy == 1);
    CHECK(mock_range_read_instance == mock_created);
    CHECK(mock_destroyed_instance == mock_created);
    CHECK(mock_range_read_last.address == ASAGIRI_RANGE_ALL_ADDRESS);
    CHECK(mock_range_read_last.length == ASAGIRI_RANGE_ALL_LENGTH);
    CHECK(mock_range_read_fallen_back == 0);
    CHECK(mock_warn_calls == 0);
    CHECK(g_asagiri_instance == NULL);

    start_asagiri();
    mock_range_read_result = ASAGIRI_RESULT_UNSUPPORTED;
    mock_range_read_calls = 0;
    mock_range_read_calls_at_destroy = 0;
    mock_warn_calls = 0;
    mock_last_warn[0] = '\0';
    const int destroy_before_fail = mock_destroy_calls;
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == destroy_before_fail + 1);
    CHECK(mock_range_read_calls == 1);
    CHECK(mock_range_read_calls_at_destroy == 1);
    CHECK(mock_warn_calls == 1);
    CHECK(strstr(mock_last_warn, "pending write drain failed") != NULL);
    mock_range_read_result = ASAGIRI_RESULT_OK;
    CHECK(nvn_asagiri_active() == 0);
}

static void test_submit_vfog_host_override(void) {
    const uint64_t handles[1] = {0x5201};
    mock_effect_state_ready = 1;
    mock_mute_ready = 1;
    mock_mute_size = 1040u;
    mock_store_frame_result = 1;
    mock_vfog_direct_disabled = 0;
    for (uint32_t i = 0; i < sizeof mock_mute_source; i++) mock_mute_source[i] = 0x11u;
    memset(mock_mute_source + 1020u, 0x22, 4u);
    mock_find_calls = mock_serialize_calls = mock_buffer_free_calls = 0;
    mock_fence_create_calls = mock_fence_destroy_calls = 0;
    mock_submit_calls = 0;
    mock_lists_lock_depth = 0;
    mock_submit_result = ASAGIRI_RESULT_OK;
    mock_created_fence = (VkFence)(uintptr_t)0x1111;
    mock_host_buffer_count = 0;
    mock_host_buffers_null = 0;
    mock_host_bind = (asagiri_host_buffer_bind){0, 0u, 0u, NULL};
    mock_store_frame_calls = mock_mute_build_calls = mock_clear_vfog_on_calls = 0;
    CHECK(nvn_asagiri_submit_frame(handles, 1, 0, 0x1000ull, 7u) == 1);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_store_frame_calls == 1);
    CHECK(mock_mute_build_calls == 1);
    CHECK(mock_clear_vfog_on_calls == 0);
    CHECK(mock_host_buffer_count == 1);
    CHECK(mock_host_buffers_null == 0);
    CHECK(mock_submission.host_buffer_count == 1);
    CHECK(mock_submission.host_buffers != NULL);
    CHECK(mock_host_bind.stage == 1u);
    CHECK(mock_host_bind.slot == 0u);
    CHECK(mock_host_bind.size == 1040u);
    CHECK(mock_host_bind.data != NULL);
    for (uint32_t i = 0; i < 4u; i++) CHECK(mock_host_data[1020u + i] == 0u);
    CHECK(mock_host_data[0] == 0x11u && mock_host_data[1019u] == 0x11u && mock_host_data[1024u] == 0x11u);
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);

    /* Refused store: the mute is not built and the submission carries no override. */
    mock_store_frame_result = 0;
    mock_submit_calls = 0;
    mock_host_buffer_count = 0;
    mock_host_buffers_null = 0;
    mock_host_bind = (asagiri_host_buffer_bind){0, 0u, 0u, NULL};
    mock_store_frame_calls = mock_mute_build_calls = mock_clear_vfog_on_calls = 0;
    CHECK(nvn_asagiri_submit_frame(handles, 1, 0, 0x1000ull, 7u) == 1);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_store_frame_calls == 1);
    CHECK(mock_mute_build_calls == 0);
    CHECK(mock_clear_vfog_on_calls == 0);
    CHECK(mock_host_buffer_count == 0);
    CHECK(mock_host_buffers_null == 1);
    CHECK(mock_submission.host_buffer_count == 0);
    CHECK(mock_submission.host_buffers == NULL);
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);

    /* Disabled direct path: the mute is not built and the submission carries no override. */
    mock_store_frame_result = 1;
    mock_vfog_direct_disabled = 1;
    mock_submit_calls = 0;
    mock_host_buffer_count = 0;
    mock_host_buffers_null = 0;
    mock_host_bind = (asagiri_host_buffer_bind){0, 0u, 0u, NULL};
    mock_store_frame_calls = mock_mute_build_calls = mock_clear_vfog_on_calls = 0;
    CHECK(nvn_asagiri_submit_frame(handles, 1, 0, 0x1000ull, 7u) == 1);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_store_frame_calls == 1);
    CHECK(mock_mute_build_calls == 0);
    CHECK(mock_clear_vfog_on_calls == 0);
    CHECK(mock_host_buffer_count == 0);
    CHECK(mock_host_buffers_null == 1);
    CHECK(mock_submission.host_buffer_count == 0);
    CHECK(mock_submission.host_buffers == NULL);
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    mock_vfog_direct_disabled = 0;

    /* Mute build refusal after a stored state: clears the stored vfog_on and sends no override. */
    mock_mute_ready = 0;
    mock_submit_calls = 0;
    mock_host_buffer_count = 0;
    mock_host_buffers_null = 0;
    mock_host_bind = (asagiri_host_buffer_bind){0, 0u, 0u, NULL};
    mock_store_frame_calls = mock_mute_build_calls = mock_clear_vfog_on_calls = 0;
    mock_clear_vfog_on_token = 0;
    CHECK(nvn_asagiri_submit_frame(handles, 1, 0, 0x1000ull, 7u) == 1);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_store_frame_calls == 1);
    CHECK(mock_mute_build_calls == 1);
    CHECK(mock_clear_vfog_on_calls == 1);
    CHECK(mock_clear_vfog_on_token == mock_submission.sync_token);
    CHECK(mock_host_buffer_count == 0);
    CHECK(mock_host_buffers_null == 1);
    CHECK(mock_submission.host_buffer_count == 0);
    CHECK(mock_submission.host_buffers == NULL);
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    mock_mute_ready = 0;
    mock_effect_state_ready = 0;
}

int main(void) {
    set_vulkan_handles();
    test_inactive();
    start_asagiri();
    test_submit_ok();
    test_scratch_limits();
    start_asagiri();
    test_submit_vfog_host_override();
    nvn_asagiri_shutdown();
    start_asagiri();
    test_submit_readback_fence_ownership();
    test_unsupported_and_fallback();
    test_budget_exhausted_and_fallback();
    test_shutdown_timeout_leaks();
    test_shutdown_drain();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("nvn_asagiri_submit: ok\n");
    return 0;
}
#else
int main(void) {
    printf("nvn_asagiri_submit: SNX_HAVE_ASAGIRI is not set\n");
    return 0;
}
#endif
