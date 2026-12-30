/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Shared infrastructure mocks for the Asagiri host tests that include nvn_asagiri.c directly.
   The submission test provides its own list, logging and Vulkan mocks. */
#ifndef SNX_NVN_ASAGIRI_TEST_MOCKS_H
#define SNX_NVN_ASAGIRI_TEST_MOCKS_H

#include "nx/gpu/nvn/nvn_asagiri.h"
#include "nx/gpu/vk/vk.h"
#include "nx/gpu/shader/shader.h"
#include "nx/hle/services/nvdrv.h"
#include "nx/memory/mem.h"
#include "nx/memory/own.h"
#include "nx/runtime/platform/log.h"
#include <asagiri/asagiri.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ Condition variable mocks */
static int mock_pc_init_calls, mock_pc_signal_calls, mock_pc_broadcast_calls, mock_pc_wait_calls;
static const PCond* mock_pc_last_cond;
static void (*mock_pc_wait_hook)(void);

void pc_init(PCond* c) {
    (void)c;
    mock_pc_init_calls++;
}
void pc_signal(PCond* c) {
    mock_pc_signal_calls++;
    mock_pc_last_cond = c;
}
void pc_broadcast(PCond* c) {
    mock_pc_broadcast_calls++;
    mock_pc_last_cond = c;
}
int pc_wait(PCond* c, PMutex* m, i64 timeout_ns) {
    (void)c;
    (void)m;
    (void)timeout_ns;
    mock_pc_wait_calls++;
    if (mock_pc_wait_hook) mock_pc_wait_hook();
    return 0;
}

/* ------------------------------------------------------------ Target mocks */
static int mock_target_acquire_calls, mock_target_release_calls;
static asagiri_result mock_target_acquire_result = ASAGIRI_RESULT_OK;
static asagiri_result mock_target_release_result = ASAGIRI_RESULT_OK;
static asagiri_target mock_target_acquire_request;
static asagiri_target mock_target_release_request;
static void (*mock_target_hook)(int release);

asagiri_result asagiri_target_acquire(asagiri* instance, asagiri_target* target) {
    (void)instance;
    mock_target_acquire_calls++;
    if (target) mock_target_acquire_request = *target;
    if (mock_target_hook) mock_target_hook(0);
    if (mock_target_acquire_result != ASAGIRI_RESULT_OK) return mock_target_acquire_result;
    if (!target) return ASAGIRI_RESULT_INVALID_ARGUMENT;
    target->image = 0x7101ull;
    target->semaphore = 0x7102ull;
    target->layout = 7u;
    target->width = 1920u;
    target->height = 1080u;
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_target_release(asagiri* instance, const asagiri_target* target) {
    (void)instance;
    mock_target_release_calls++;
    if (target) mock_target_release_request = *target;
    if (mock_target_hook) mock_target_hook(1);
    if (!target) return ASAGIRI_RESULT_INVALID_ARGUMENT;
    return mock_target_release_result;
}

/* ------------------------------------------------------------ External present mock */
static int mock_vk_present_external_calls;
static int mock_vk_present_external_result = 1;
static VkImage mock_vk_present_external_image;
static VkSemaphore mock_vk_present_external_semaphore;
static u32 mock_vk_present_external_layout;
static u32 mock_vk_present_external_width, mock_vk_present_external_height;
static u32 mock_vk_present_external_transform;
static int mock_vk_present_external_game;

int vk_present_external_image(VkImage image, VkSemaphore semaphore, u32* layout, u32 w, u32 h, u32 transform,
                              int game) {
    mock_vk_present_external_calls++;
    mock_vk_present_external_image = image;
    mock_vk_present_external_semaphore = semaphore;
    if (layout) {
        mock_vk_present_external_layout = *layout;
        *layout = (u32)VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    }
    mock_vk_present_external_width = w;
    mock_vk_present_external_height = h;
    mock_vk_present_external_transform = transform;
    mock_vk_present_external_game = game;
    return mock_vk_present_external_result;
}

/* ------------------------------------------------------------ Asagiri event mocks (called from nvn_asagiri.c) */
/* The memory tests use the original name for the shared shutdown counter. */
#define g_asagiri_active_submissions g_asagiri_active_calls
static int mock_object_changed_calls, mock_object_removed_calls;
static void (*mock_object_event_hook)(void);

asagiri_result asagiri_object_changed(asagiri* instance, const asagiri_object_event* object) {
    (void)instance;
    (void)object;
    mock_object_changed_calls++;
    if (mock_object_event_hook) mock_object_event_hook();
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_object_removed(asagiri* instance, const asagiri_object_event* object) {
    (void)instance;
    (void)object;
    mock_object_removed_calls++;
    if (mock_object_event_hook) mock_object_event_hook();
    return ASAGIRI_RESULT_OK;
}

/* ------------------------------------------------------------ Object table mocks */
static NvnObjTab g_objtab;
static PMutex g_objs_lock = PMUTEX_INIT;

NvnObjTab* nvn_asagiri_objtab(void) { return &g_objtab; }
PMutex* nvn_asagiri_objs_lock(void) { return &g_objs_lock; }

#ifndef ASAGIRI_SUBMIT_TEST
static PMutex mock_lists_lock = PMUTEX_INIT;
static int mock_pm_lock_depth, mock_pm_shared_depth;
void pm_lock_shared(PMutex* m) {
    (void)m;
    mock_pm_shared_depth++;
}
void pm_unlock_shared(PMutex* m) {
    (void)m;
    if (mock_pm_shared_depth > 0) mock_pm_shared_depth--;
}
void pm_lock(PMutex* m) {
    (void)m;
    mock_pm_lock_depth++;
}
void pm_unlock(PMutex* m) {
    (void)m;
    if (mock_pm_lock_depth > 0) mock_pm_lock_depth--;
}

/* ------------------------------------------------------------ List store mocks */
static NvnListStore mock_store;
static NvnOpList mock_oplist;

NvnListStore* nvn_asagiri_lists_store(void) { return &mock_store; }
PMutex* nvn_asagiri_lists_lock(void) { return &mock_lists_lock; }

const NvnOpList* nvn_list_find(const NvnListStore* store, uint64_t handle) {
    (void)store;
    (void)handle;
    return &mock_oplist;
}

int nvn_asagiri_serialize_list(NvnAsagiriBuffer* out, const NvnOpList* list, const NvnNativeSide* side,
                               const NvnAsagiriSerializer* ser) {
    (void)list;
    (void)side;
    (void)ser;
    if (!out) return 0;
    free(out->data);
    out->data = malloc(8);
    if (!out->data) return 0;
    memset(out->data, 0x5a, 8);
    out->used = 8;
    out->cap = 8;
    out->ops = 1;
    return 1;
}

void nvn_asagiri_buffer_free(NvnAsagiriBuffer* buffer) {
    if (!buffer) return;
    free(buffer->data);
    *buffer = (NvnAsagiriBuffer){0};
}

#ifndef ASAGIRI_TARGETS_TEST
int nvn_asagiri_emit_bind_target_name(NvnAsagiriBuffer* out, uint64_t texture_address, uint32_t texture_generation,
                                      const char* target_name) {
    (void)texture_address;
    (void)texture_generation;
    (void)target_name;
    if (!out) return 0;
    out->data = malloc(40);
    if (!out->data) return 0;
    memset(out->data, 0, 40);
    out->used = 40;
    out->cap = 40;
    out->ops = 1;
    return 1;
}
#endif

/* ------------------------------------------------------------ Global state */
VkState g_vk;
int g_nvn_asagiri_native;
#endif
int g_perf_dyn_ubo;
int g_perf_own_arena;

/* ------------------------------------------------------------ Ownership and range mocks */
int g_own_any;
u8* g_mem;
u64 g_as_size = 0x1000000ull;
/* The address space [AS_BASE, AS_END) that the all-range drop scans. */
MemLayout g_layout = {.base = 0x8000000ull, .end = AS_MAX};
VkOwnRes g_asagiri_own_res;
static int mock_own_traps = 1;
static int mock_own_begin_result;
static int mock_own_begin_calls, mock_own_drop_calls, mock_gpu_mem_written_calls;
static int mock_own_acquire_calls;
static u64 mock_own_acquire_addr, mock_own_acquire_size;
enum { MOCK_GPU_MEM_WRITTEN_MAX = 8, MOCK_OWN_DROP_MAX = 8, MOCK_OWN_LOOKUP_MAX = 4 };
static u64 mock_gpu_mem_written_addr[MOCK_GPU_MEM_WRITTEN_MAX];
static u64 mock_gpu_mem_written_size[MOCK_GPU_MEM_WRITTEN_MAX];
static u64 mock_own_begin_addr, mock_own_begin_size, mock_own_begin_res_off;
static void* mock_own_begin_res;
static u64 mock_own_drop_addr, mock_own_drop_size;
static u64 mock_own_drop_addrs[MOCK_OWN_DROP_MAX], mock_own_drop_sizes[MOCK_OWN_DROP_MAX];
static OwnRange mock_own_lookup_items[MOCK_OWN_LOOKUP_MAX];
static u32 mock_own_lookup_count, mock_own_lookup_calls, mock_own_lookup_max;
static u64 mock_own_lookup_addr, mock_own_lookup_size;
static int mock_vk_lock_depth;
static int mock_own_begin_lock_depth, mock_own_drop_lock_depth;
static int mock_own_land_active;
static int mock_mirror_active;
static u64 mock_mirror_gva, mock_mirror_size;
static u8* mock_mirror_dst;

int own_traps(void) { return mock_own_traps; }
int own_begin(u64 addr, u64 size, void* res, u64 res_off) {
    mock_own_begin_calls++;
    mock_own_begin_addr = addr;
    mock_own_begin_size = size;
    mock_own_begin_res = res;
    mock_own_begin_res_off = res_off;
    mock_own_begin_lock_depth = mock_vk_lock_depth;
    return mock_own_begin_result;
}
void own_drop(u64 addr, u64 size) {
    const int i = mock_own_drop_calls++;
    if (i < MOCK_OWN_DROP_MAX) {
        mock_own_drop_addrs[i] = addr;
        mock_own_drop_sizes[i] = size;
    }
    mock_own_drop_addr = addr;
    mock_own_drop_size = size;
    mock_own_drop_lock_depth = mock_vk_lock_depth;
    if (!size) return;
    const u64 drop_end = addr + size;
    for (u32 k = 0; k < mock_own_lookup_count;) {
        OwnRange* item = &mock_own_lookup_items[k];
        const u64 item_end = item->addr + item->size;
        if (drop_end <= item->addr || addr >= item_end) {
            k++;
        } else if (addr <= item->addr && drop_end >= item_end) {
            for (u32 j = k; j + 1 < mock_own_lookup_count; j++) mock_own_lookup_items[j] = mock_own_lookup_items[j + 1];
            mock_own_lookup_count--;
        } else if (addr <= item->addr) {
            const u64 cut = drop_end - item->addr;
            item->addr = drop_end;
            item->res_off += cut;
            item->size -= cut;
            k++;
        } else if (drop_end >= item_end) {
            item->size = addr - item->addr;
            k++;
        } else {
            if (mock_own_lookup_count < MOCK_OWN_LOOKUP_MAX) {
                OwnRange right = *item;
                right.addr = drop_end;
                right.res_off += drop_end - item->addr;
                right.size = item_end - drop_end;
                item->size = addr - item->addr;
                for (u32 j = mock_own_lookup_count; j > k + 1; j--)
                    mock_own_lookup_items[j] = mock_own_lookup_items[j - 1];
                mock_own_lookup_items[k + 1] = right;
                mock_own_lookup_count++;
            } else {
                item->size = addr - item->addr;
            }
            k++;
        }
    }
}
u32 own_lookup(u64 addr, u64 size, OwnRange* out, u32 max) {
    mock_own_lookup_calls++;
    mock_own_lookup_addr = addr;
    mock_own_lookup_size = size;
    mock_own_lookup_max = max;
    if (!out || !max || !size) return 0;
    const u64 req_end = addr + size;
    u32 total = 0;
    for (u32 i = 0; i < mock_own_lookup_count; i++) {
        const OwnRange* item = &mock_own_lookup_items[i];
        const u64 item_end = item->addr + item->size;
        const u64 lo = item->addr > addr ? item->addr : addr;
        const u64 hi = item_end < req_end ? item_end : req_end;
        if (lo >= hi) continue;
        if (total < max) {
            out[total] = *item;
            out[total].addr = lo;
            out[total].size = hi - lo;
            out[total].res_off = item->res_off + (lo - item->addr);
        }
        total++;
    }
    return total;
}
void gpu_mem_written(u64 gva, u64 size) {
    const int i = mock_gpu_mem_written_calls++;
    if (i < MOCK_GPU_MEM_WRITTEN_MAX) {
        mock_gpu_mem_written_addr[i] = gva;
        mock_gpu_mem_written_size[i] = size;
    }
}
int vk_own_asagiri_mirror(u64 addr, u64 length, u8** out) {
    if (!out) return 0;
    *out = NULL;
    if (!mock_mirror_active) return 0;
    if (addr >= mock_mirror_gva && length <= mock_mirror_size &&
        addr - mock_mirror_gva <= mock_mirror_size - length)
        *out = mock_mirror_dst + (addr - mock_mirror_gva);
    return 1;
}
u64 vk_own_asagiri_mirror_remaining(u64 addr) {
    if (!mock_mirror_active) return 0;
    if (addr < mock_mirror_gva || addr - mock_mirror_gva >= mock_mirror_size) return 0;
    return mock_mirror_size - (addr - mock_mirror_gva);
}
int vk_own_land_active(void) { return mock_own_land_active; }
void own_acquire(u64 addr, u64 size) {
    mock_own_acquire_calls++;
    mock_own_acquire_addr = addr;
    mock_own_acquire_size = size;
}
#ifndef ASAGIRI_SUBMIT_TEST
static int mock_vk_lock_calls, mock_vk_unlock_calls;
void vk_lock(void) {
    mock_vk_lock_calls++;
    mock_vk_lock_depth++;
}
void vk_unlock(void) {
    mock_vk_unlock_calls++;
    if (mock_vk_lock_depth > 0) mock_vk_lock_depth--;
}
static inline void mock_own_reset(void) {
    mock_own_traps = 1;
    mock_own_begin_result = 0;
    mock_own_begin_calls = 0;
    mock_own_drop_calls = 0;
    mock_gpu_mem_written_calls = 0;
    mock_own_acquire_calls = 0;
    mock_own_acquire_addr = 0;
    mock_own_acquire_size = 0;
    mock_own_begin_addr = 0;
    mock_own_begin_size = 0;
    mock_own_begin_res = NULL;
    mock_own_begin_res_off = 0;
    mock_own_drop_addr = 0;
    mock_own_drop_size = 0;
    memset(mock_own_drop_addrs, 0, sizeof mock_own_drop_addrs);
    memset(mock_own_drop_sizes, 0, sizeof mock_own_drop_sizes);
    memset(mock_own_lookup_items, 0, sizeof mock_own_lookup_items);
    mock_own_lookup_count = 0;
    mock_own_lookup_calls = 0;
    mock_own_lookup_max = 0;
    mock_own_lookup_addr = 0;
    mock_own_lookup_size = 0;
    mock_vk_lock_depth = 0;
    mock_vk_lock_calls = 0;
    mock_vk_unlock_calls = 0;
    mock_own_begin_lock_depth = 0;
    mock_own_drop_lock_depth = 0;
    mock_own_land_active = 0;
    mock_mirror_active = 0;
    mock_mirror_gva = 0;
    mock_mirror_size = 0;
    mock_mirror_dst = NULL;
    g_own_any = 0;
}
#endif

/* ------------------------------------------------------------ Memory and shader mocks */
#ifndef ASAGIRI_SUBMIT_TEST
void gmem_read_code_raw(u64 gva, void* dst, u64 size) {
    (void)gva;
    if (dst && size) memset(dst, 0, (size_t)size);
}

int nvn_pool_range_fits(u64 pool_size, u64 offset, u64 size) {
    return offset <= pool_size && size <= pool_size - offset;
}

u64 nvn_memory_pool_map(u32 flags, u64 cpu_va) {
    (void)flags;
    return cpu_va;
}
#endif

int shader_vk_set(int stage) {
    switch (stage) {
    case ST_TCS: return 2;
    case ST_TES: return 3;
    case ST_GS: return 4;
    case ST_FS: return 1;
    default: return 0;
    }
}

u32* vk_translate_spirv(const u8* code, u32 max_bytes, int stage, ShaderInfo* si, size_t* words, VkCbReader read,
                        VkCbReads* reads) {
    (void)code;
    (void)max_bytes;
    (void)stage;
    (void)read;
    (void)reads;
    memset(si, 0, sizeof *si);
    *words = 0;
    return NULL;
}

/* vk_dyn_ubo_index_stage is a static inline in dyn_ubo.h (via vk.h); no mock needed. */

#ifndef ASAGIRI_SUBMIT_TEST
/* ------------------------------------------------------------ Logging */
static int mock_log_calls;

void logf_(int lvl, const char* fmt, ...) {
    (void)lvl;
    (void)fmt;
    mock_log_calls++;
}

void fatal(const char* fmt, ...) {
    (void)fmt;
    exit(1);
}

/* ------------------------------------------------------------ Vulkan mocks */
static VkResult mock_vkCreateFence(VkDevice device, const VkFenceCreateInfo* info, const VkAllocationCallbacks* alloc,
                                   VkFence* out) {
    (void)device;
    (void)info;
    (void)alloc;
    if (out) *out = (VkFence)(uintptr_t)0x1111;
    return VK_SUCCESS;
}

static int mock_fences_destroyed;
static void mock_vkDestroyFence(VkDevice device, VkFence fence, const VkAllocationCallbacks* alloc) {
    (void)device;
    (void)fence;
    mock_fences_destroyed++;
    (void)alloc;
}

PFN_vkCreateFence vkCreateFence = mock_vkCreateFence;
#include "nvn_asagiri_fence_mocks.h"
PFN_vkDestroyFence vkDestroyFence = mock_vkDestroyFence;

VkResult vk_submit_external_cbs(const VkCommandBuffer* cbs, u32 count, VkFence fence) {
    (void)cbs;
    (void)count;
    (void)fence;
    return VK_SUCCESS;
}

/* ------------------------------------------------------------ Range and alias mocks
   Tests that supply their own mocks for these symbols define SNX_NVN_ASAGIRI_TEST_MOCKS_CUSTOM
   before this header. */
static int mock_vk_rec_sync_calls;
void vk_rec_sync(void) { mock_vk_rec_sync_calls++; }

#ifndef SNX_NVN_ASAGIRI_TEST_MOCKS_CUSTOM
/* The two mapped ranges of the memory tests: [0x100000, 0x102000) and [0x104000, 0x105000). */
static u8 mock_gmem_ptr_buffer[0x3000];

u64 gmmu_run(u64 gva, u64 max, u64* cpu) {
    if (cpu) *cpu = gva;
    return max;
}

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

static int mock_range_read_calls, mock_range_write_calls;

asagiri_result asagiri_range_need_read(asagiri* instance, const asagiri_range* range) {
    (void)instance;
    (void)range;
    mock_range_read_calls++;
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_range_need_write(asagiri* instance, const asagiri_range* range) {
    (void)instance;
    (void)range;
    mock_range_write_calls++;
    return ASAGIRI_RESULT_OK;
}
#endif /* SNX_NVN_ASAGIRI_TEST_MOCKS_CUSTOM */

#endif
#endif /* SNX_NVN_ASAGIRI_TEST_MOCKS_H */
