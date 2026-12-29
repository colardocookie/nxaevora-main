# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise native counter ordering and channel ownership without a Vulkan driver."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
render = (src / "nx/gpu/vk/render.c").read_text()


def section(start, end):
    i = render.index(start)
    return render[i:render.index(end, i)]


state = section("int g_perf_capture_batch;", "void vk_xfb_batch_line(")
reset = section("    g_rp.open = 0;", "    VkCommandBuffer cb = vk_cmd();")
prepare = section("    u32 resume = xbound", "    int zt_undefined")
finish = section("        if (xc) vk_xfb_batch_finish", "\n")
assert render.index("if (!n && !zt ? !render_begin_empty()") < render.index(finish)
assert "g_renderer->xfb_drop(channel)" in (src / "nx/gpu/gpu.c").read_text()

code = r'''
#include <assert.h>
#include "nx/gpu/vk/capture_batch.h"
typedef uint32_t u32;
typedef uint64_t u64, VkBuffer, VmaAllocation;
typedef struct { u32 id, xfb_started, xfb_reload; } Channel;
enum { GPU_CHANNELS = 128, VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
       VK_PIPELINE_STAGE_2_TRANSFORM_FEEDBACK_BIT_EXT,
       VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT = 1,
       VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_READ_BIT_EXT = 2,
       VK_ACCESS_2_TRANSFORM_FEEDBACK_WRITE_BIT_EXT = 4 };
typedef struct { int sType, srcStageMask, dstStageMask, srcAccessMask, dstAccessMask; } VkMemoryBarrier2;
typedef struct { int sType, memoryBarrierCount; VkMemoryBarrier2 *pMemoryBarriers; } VkDependencyInfo;
static struct { int open; } g_rp;
static int locked, src, dst;
static void vk_lock(void) { assert(!locked++); }
static void vk_unlock(void) { assert(locked-- == 1); }
#define perf_pass_why(x) ((void)0)
#define vk_stage_memo_bump() ((void)0)
#define vk_cmd() 0
static void rec_CmdPipelineBarrier2(int cb, VkDependencyInfo *di) {
    assert(!g_rp.open && !cb);
    src = di->pMemoryBarriers->srcAccessMask;
    dst = di->pMemoryBarriers->dstAccessMask;
}
''' + state + 'static void vk_render_end(void) {\n' + reset + r'''
}
static void draw(Channel *ch, int xs_on, u64 off, int fail) {
    u32 xbound = 1;
    u64 xbuf[4] = {7}, xoff[4] = {off}, xsize[4] = {16};
    src = dst = 0;
''' + prepare + r'''
    if (fail) return;
    g_rp.open = 1;
''' + finish + r'''
}
int main(void) {
    Channel c = {3, 1, 1};
    VkXfbChannel *p = &g_xfb.channel[3];
    draw(&c, 0, 0, 0);
    assert(!g_xfb.ring.cursor && !p->valid);
    g_perf_capture_batch = 1;
    draw(&c, 0, 0, 1);
    assert(!p->valid && !g_xfb.batch.n && !g_xfb.ring.pin_count[0]);
    draw(&c, 0, 0, 0);
    draw(&c, 0, 16, 0);
    assert(!src && !dst && g_xfb.batch.n == 2);
    draw(&c, 0, 31, 0);
    assert(src == 4 && dst == 4 && g_xfb.batch.n == 1);
    c.xfb_reload = 0;
    draw(&c, 0, 48, 1);
    assert(src == 1 && dst == 2 && p->valid && p->slot[0] == 3 && !g_xfb.ring.pin_count[4]);
    g_xfb.ring.cursor = 512;
    draw(&c, 0, 64, 0);
    assert(src == 1 && dst == 3 && p->valid && p->slot[0] == 0);
    c.xfb_reload = 1;
    draw(&c, 1, 64, 0);
    assert(!src && !dst && !p->valid && !g_xfb.ring.pin_count[0] && g_xfb.ring.cursor == 1);
    draw(&c, 0, 96, 0);
    vk_xfb_drop(3);
    vk_xfb_drop(128);
    assert(!locked && !p->valid && !g_xfb.ring.pin_count[1]);
    draw(&c, 0, 112, 0);
    vk_xfb_reset();
    assert(!p->valid && !g_xfb.batch.n && g_xfb.ring.cursor == 3);
    for (int i = 0; i < 512; i++) assert(!g_xfb.ring.pin_count[i]);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "draw"
    subprocess.run([*sys.argv[1:], "-I", src, "-std=c11", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
