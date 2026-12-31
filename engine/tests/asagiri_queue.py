# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Check the external queue submission with a pending graphics timeline."""
from pathlib import Path
import subprocess
import sys
import tempfile

vk = Path(__file__).resolve().parents[1] / "src/nx/gpu/vk"
cmd = (vk / "cmd.c").read_text()
renderer = (vk / "renderer.c").read_text()
record = (vk / "record.c").read_text()


def body(name):
    i = renderer.index("static void " + name + "(void) {")
    return renderer[i:renderer.index("\n}", i) + 2]


start = cmd.index("#define VK_EXT_CB_STACK_MAX")
wait = record.index("static u64 g_gfx_queued;")
program = """
#include <stdint.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define WARN(...) ((void)0)
typedef uint32_t u32;
typedef uint64_t u64;
typedef int VkResult, VkFence, VkCommandBuffer;
enum { VK_ERROR_UNKNOWN = -2, VK_ERROR_OUT_OF_HOST_MEMORY, VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
       VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, VK_STRUCTURE_TYPE_SUBMIT_INFO_2, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };
typedef struct { int sType, commandBuffer; } VkCommandBufferSubmitInfo;
typedef struct { int sType, semaphore; u64 value; int stageMask; } VkSemaphoreSubmitInfo;
typedef struct {
    int sType;
    u32 commandBufferInfoCount, waitSemaphoreInfoCount, signalSemaphoreInfoCount;
    const VkCommandBufferSubmitInfo* pCommandBufferInfos;
    const VkSemaphoreSubmitInfo *pWaitSemaphoreInfos, *pSignalSemaphoreInfos;
} VkSubmitInfo2;
static struct { int gfx, shader_generation; } g_vk = {4, 0};
static int locked, queue_locked, submits, g_gsem = 3;
static u64 g_gval, g_mapping_changes;
static const u64 expected = (1ull << 32) + 11;
static int active, drains, async_drains, clears, shutdowns, display_frees;
static int nvn_asagiri_active(void) { return active; }
static void nvn_asagiri_drain_submitted(void) { assert(!locked); drains++; }
static void nvn_asagiri_drain_async_present(void) { assert(!locked); async_drains++; }
static void nvn_native_clear_deferred_init(void) { assert(!locked); clears++; }
static void nvn_asagiri_shutdown(void) { assert(!locked); shutdowns++; }
static void vk_lock(void) { assert(!locked && active == drains); locked = 1; }
static void vk_unlock(void) { assert(locked); locked = 0; }
static void vk_queue_lock(void) { assert(!queue_locked); queue_locked = 1; }
static void vk_queue_unlock(void) { assert(queue_locked); queue_locked = 0; }
#define vk_rec_queue(...) abort()
static int unknown, yields;
static int vk_rec_unknown(void) { return unknown; }
static void plat_yield(void);
""" + record[wait:record.index("\n}", wait) + 2] + """
static void plat_yield(void) {
    /* The recorder can take the queue lock while the external submit waits. */
    assert(!queue_locked && !unknown && !g_gfx_signal_failed && !yields);
    yields++;
    __atomic_store_n(&g_gfx_queued, expected, __ATOMIC_RELEASE);
}
static VkResult vkQueueSubmit2(int q, u32 n, const VkSubmitInfo2* info, VkFence fence) {
    assert(queue_locked && q == 4 && n == 1);
    assert(info->sType == VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
    submits++;
    const VkSemaphoreSubmitInfo* waits = info->pWaitSemaphoreInfos;
    if (submits == 1) {
        assert(fence == 7 && !locked);
        assert(!info->waitSemaphoreInfoCount && !info->commandBufferInfoCount);
        assert(!waits && !info->pCommandBufferInfos && !info->pSignalSemaphoreInfos);
    } else {
        assert(yields == 1 && waits[0].semaphore == 3 && waits[0].value == expected);
        assert(waits[0].stageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
        if (submits == 2) {
            assert(!fence && !locked);
            assert(!info->commandBufferInfoCount && info->waitSemaphoreInfoCount == 10);
            assert(waits[1].semaphore == 5 && waits[9].value == 42);
            assert(info->signalSemaphoreInfoCount == 1 && info->pSignalSemaphoreInfos->semaphore == 6);
        } else {
            assert(fence == 7 && locked);
            assert(info->waitSemaphoreInfoCount == 1 && !info->signalSemaphoreInfoCount);
            assert(info->commandBufferInfoCount == 1 && info->pCommandBufferInfos->commandBuffer == 8);
        }
    }
    return 0;
}
""" + cmd[start:cmd.index("void vk_submit_after(", start)] + """
static void *g_cpu_img, *g_last;
#define g_perf_stage_memo 0
#define g_perf_capture_batch 0
#define vk_stage_memo_reset() abort()
#define vk_xfb_reset() abort()
#define vk_depth_blit_free() assert(locked)
enum { VK_VCACHE_ON = 1 };
static int g_perf_vcache, cache_shutdowns, buffers_freed;
static void vk_vcache_shutdown(void) { assert(locked && display_frees == 2); cache_shutdowns++; }
static void vk_cmd_free_buffers(void) { assert(locked && cache_shutdowns == 1); buffers_freed++; }
static void asagiri_present_free(void) { assert(locked); display_frees++; }
#define vk_defer_image(...) abort()
#define vk_buf_land_syncwait() assert(locked)
#define vk_gfx_image_land() assert(locked)
#define vk_compute_land() assert(locked)
#define vk_finish() assert(locked)
#define vk_release_drain() assert(locked)
#define vk_barrier_mark_dirty() assert(locked)
#define vk_render_end() assert(locked)
#define vk_render_forget_state() assert(locked)
#define vk_zt_forget() assert(locked)
#define vk_surf_forget_all() assert(locked)
#define vk_buf_forget_all() assert(locked)
#define vk_query_forget_all() assert(locked)
#define vk_ao_free() assert(locked)
#define vk_foliage_free() assert(locked)
#define vk_vfog_free() assert(locked)
""" + body("vkr_idle") + "\n" + body("vkr_reset") + "\n" + body("vkr_shutdown") + """
int main(void) {
    VkSemaphoreSubmitInfo waits[9] = {{.semaphore = 5}}, signal = {.semaphore = 6};
    waits[8].value = 42;
    assert(vk_submit_external_cbs(NULL, 0, 7) == VK_ERROR_UNKNOWN);
    assert(vk_submit_external_cbs_ex(NULL, 0, NULL, 0, NULL, 0, 0) == VK_ERROR_UNKNOWN);
    assert(vk_submit_external_cbs_ex(NULL, 1, NULL, 0, NULL, 0, 7) == VK_ERROR_UNKNOWN);
    assert(vk_submit_external_cbs_ex(NULL, 0, NULL, 1, NULL, 0, 7) == VK_ERROR_UNKNOWN);
    assert(vk_submit_external_cbs_ex(NULL, 0, NULL, 0, NULL, 1, 7) == VK_ERROR_UNKNOWN);
    assert(vk_submit_external_cbs_ex(NULL, 0, waits, UINT32_MAX, NULL, 0, 7) == VK_ERROR_UNKNOWN);
    assert(!vk_submit_external_cbs_ex(NULL, 0, NULL, 0, NULL, 0, 7));
    g_gval = expected;
    unknown = 1;
    assert(vk_submit_external_cbs_ex(NULL, 0, NULL, 0, NULL, 0, 7) == VK_ERROR_UNKNOWN);
    unknown = 0;
    g_gfx_signal_failed = 1;
    assert(vk_submit_external_cbs_ex(NULL, 0, NULL, 0, NULL, 0, 7) == VK_ERROR_UNKNOWN);
    g_gfx_signal_failed = 0;
    assert(!yields && submits == 1);
    assert(!vk_submit_external_cbs_ex(NULL, 0, waits, 9, &signal, 1, 0));
    assert(!locked && !queue_locked);
    /* A readback can submit from inside a renderer critical section. */
    vk_lock();
    VkCommandBuffer cb = 8;
    assert(!vk_submit_external_cbs(&cb, 1, 7));
    vk_unlock();
    assert(submits == 3 && !queue_locked && g_gval == expected);
    vkr_idle();
    assert(!drains && !clears && !locked);
    active = 1;
    vkr_idle();
    assert(drains == 1 && !clears && !locked);
    drains = 0;
    vkr_reset();
    assert(drains == 1 && async_drains == 1 && clears == 1 && display_frees == 1 && !locked && g_vk.shader_generation == 1);
    g_perf_vcache = VK_VCACHE_ON;
    vkr_shutdown();
    assert(shutdowns == 1 && clears == 2 && display_frees == 2 && !locked);
    assert(cache_shutdowns == 1 && buffers_freed == 1);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "queue.c"
    source.write_text(program)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + [str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
