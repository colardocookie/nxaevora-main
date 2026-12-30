/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Shared infrastructure mocks for the Asagiri host tests that include nvn_asagiri.c directly.
   All four tests share the fence mocks. The object test provides the rest itself. */
#ifndef SNX_NVN_ASAGIRI_TEST_MOCKS_H
#define SNX_NVN_ASAGIRI_TEST_MOCKS_H

#include "nx/gpu/nvn/nvn_asagiri.h"
#include "nx/gpu/vk/vk.h"
#include "nx/gpu/shader/shader.h"
#include "nx/hle/services/nvdrv.h"
#include "nx/runtime/platform/log.h"
#include <asagiri/asagiri.h>
#include <stdlib.h>
#include <string.h>
#include "nx/runtime/platform/plat.h"
#include "nx/memory/own.h"

static int mock_written;
static u64 mock_written_cpu, mock_written_size;
void gpu_mem_written_cpu(u64 cpu, u64 size) {
    mock_written++;
    mock_written_cpu = cpu;
    mock_written_size = size;
}
void pc_init(PCond* c) { (void)c; }
#ifndef ASAGIRI_SUBMIT_TEST
void pc_signal(PCond* c) { (void)c; }
int pc_wait(PCond* c, PMutex* m, i64 timeout_ns) {
    (void)c;
    (void)m;
    (void)timeout_ns;
    abort();
}
PFN_vkCreateSemaphore vkCreateSemaphore;
PFN_vkDestroySemaphore vkDestroySemaphore;
asagiri_result asagiri_target_acquire(asagiri* instance, asagiri_target* target) {
    (void)instance;
    (void)target;
    return ASAGIRI_RESULT_UNSUPPORTED;
}
asagiri_result asagiri_target_release(asagiri* instance, const asagiri_target* target) {
    (void)instance;
    (void)target;
    abort();
}
int vk_present_asagiri(VkImage image, VkSemaphore ready, u32 width, u32 height, VkImageLayout* layout,
                       const i32 crop[4]) {
    (void)image;
    (void)ready;
    (void)width;
    (void)height;
    (void)layout;
    (void)crop;
    abort();
}
void vk_present_asagiri_wait_slot(u32 slot_idx) { (void)slot_idx; }
int vk_present_asagiri_async(u32 slot_idx, VkImage image, VkSemaphore ready, u32 width, u32 height,
                             VkImageLayout* layout, const i32 crop[4]) {
    (void)slot_idx;
    (void)image;
    (void)ready;
    (void)width;
    (void)height;
    (void)layout;
    (void)crop;
    abort();
}
void vk_lock(void) {}
void vk_unlock(void) {}
int vk_ww_ensure_active(void) { return 0; }
int vk_ww_sweep_hosts(const u8* const* hosts, const u64* lens, size_t count, int bump_epoch) {
    (void)hosts;
    (void)lens;
    (void)count;
    (void)bump_epoch;
    return 0;
}
void vk_ww_new_epoch(void) {}
u32 vk_ww_now(void) { return 0; }
int vk_written_since(const u8* host, u64 len, u32 since) {
    (void)host;
    (void)len;
    (void)since;
    return -1;
}
void vk_ww_written_runs(const u8* host, u64 len, u32 since, void (*fn)(void*, u64, u64), void* user) {
    (void)host;
    (void)len;
    (void)since;
    (void)fn;
    (void)user;
}
size_t gmmu_snapshot_runs(GmmuRunSpan* out, size_t cap) {
    (void)out;
    (void)cap;
    return 0;
}
#endif

/* ------------------------------------------------------------ Fence mocks */
static int mock_fences_reset, mock_fences_waited;
static VkResult mock_reset_result;
static VkResult mock_vkResetFences(VkDevice dev, uint32_t count, const VkFence* fences) {
    if (!dev || count != 1 || !fences || !*fences) return VK_ERROR_UNKNOWN;
    mock_fences_reset++;
    return mock_reset_result;
}

static void (*mock_wait_hook)(uint32_t count, const VkFence* fences);
static VkResult mock_vkWaitForFences(VkDevice dev, uint32_t count, const VkFence* fences, VkBool32 all,
                                     uint64_t timeout) {
    if (!dev || !count || !fences || !*fences || !all || timeout != UINT64_MAX) return VK_ERROR_UNKNOWN;
    if (mock_wait_hook) mock_wait_hook(count, fences);
    mock_fences_waited++;
    return VK_SUCCESS;
}

PFN_vkResetFences vkResetFences = mock_vkResetFences;
PFN_vkWaitForFences vkWaitForFences = mock_vkWaitForFences;

#ifndef ASAGIRI_OBJECTS_TEST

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
void pm_lock_shared(PMutex* m) { (void)m; }
void pm_unlock_shared(PMutex* m) { (void)m; }
void pm_lock(PMutex* m) { (void)m; }
void pm_unlock(PMutex* m) { (void)m; }

/* ------------------------------------------------------------ List store mocks */
static NvnListStore mock_store;
static NvnOpList mock_oplist;

NvnListStore* nvn_asagiri_lists_store(void) { return &mock_store; }
PMutex* nvn_asagiri_lists_lock(void) { return &mock_lists_lock; }

int nvn_list_ref(NvnListStore* store, uint64_t handle) {
    (void)store;
    (void)handle;
    return 0;
}
void nvn_list_unref(NvnListStore* store, uint64_t handle) {
    (void)store;
    (void)handle;
}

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

/* ------------------------------------------------------------ Global state */
VkState g_vk;
int g_nvn_asagiri_native;
#endif
int g_perf_dyn_ubo;
int g_perf_own_arena;

/* ------------------------------------------------------------ Memory and shader mocks */
#ifndef ASAGIRI_MEMORY_TEST
/* The two mapped ranges of the memory tests: [0x100000, 0x102000) and [0x104000, 0x105000). */
static u8 mock_gmem_ptr_buffer[0x3000];
#ifdef ASAGIRI_SUBMIT_TEST
static u8 mock_gmem_wide_buf[0x24000];
#endif

u8* gmem_host(u64 gva, u64 size) {
    if (gva >= 0x100000ull && gva - 0x100000ull < 0x2000ull && size <= 0x2000ull - (gva - 0x100000ull))
        return mock_gmem_ptr_buffer + (gva - 0x100000ull);
    if (gva >= 0x104000ull && gva - 0x104000ull < 0x1000ull && size <= 0x1000ull - (gva - 0x104000ull))
        return mock_gmem_ptr_buffer + 0x2000ull + (gva - 0x104000ull);
#ifdef ASAGIRI_SUBMIT_TEST
    if (gva >= 0x200000ull && gva - 0x200000ull < sizeof mock_gmem_wide_buf &&
        size <= sizeof mock_gmem_wide_buf - (gva - 0x200000ull))
        return mock_gmem_wide_buf + (gva - 0x200000ull);
#endif
    return NULL;
}
#endif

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
PFN_vkDestroyFence vkDestroyFence = mock_vkDestroyFence;

void syncpt_incr(u32 id) { (void)id; }
VkResult vk_submit_external_cbs_ex(const VkCommandBuffer* cbs, u32 count,
                                   const VkSemaphoreSubmitInfo* waits, u32 wait_count,
                                   const VkSemaphoreSubmitInfo* signals, u32 signal_count,
                                   VkFence fence) {
    (void)waits;
    (void)wait_count;
    (void)signals;
    (void)signal_count;
    return vk_submit_external_cbs(cbs, count, fence);
}
#ifndef ASAGIRI_LIFECYCLE_TEST
VkResult vk_submit_external_cbs(const VkCommandBuffer* cbs, u32 count, VkFence fence) {
    (void)cbs;
    (void)count;
    (void)fence;
    return VK_SUCCESS;
}
#endif

/* ------------------------------------------------------------ Range and alias mocks
   Tests that supply their own mocks for these symbols define ASAGIRI_MEMORY_TEST
   before this header. */
static int mock_vk_rec_sync_calls;
void vk_rec_sync(void) { mock_vk_rec_sync_calls++; }

#ifndef ASAGIRI_MEMORY_TEST
u64 gmmu_run(u64 gva, u64 max, u64* cpu) {
    if (cpu) *cpu = gva;
    return max;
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
#endif /* ASAGIRI_MEMORY_TEST */

#endif
#endif /* ASAGIRI_OBJECTS_TEST */
#endif /* SNX_NVN_ASAGIRI_TEST_MOCKS_H */
