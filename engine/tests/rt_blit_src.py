# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the source selection and direct copy against a synthetic pending list."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
surface = (src / "nx/gpu/vk/surface.c").read_text()
blit = (src / "nx/gpu/vk/blit.c").read_text()
start = surface.index("int vk_rt_blit_src(")
direct = surface[start:surface.index("\n}", start) + 2]
select = blit[blit.index("    const int fast ="):blit.index("    dhi = dspan;")]

code = r'''
#include "nx/gpu/vk/copyable_fast.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef int VkBuffer, VkCommandBuffer;
typedef struct { u64 a, b, n; } VkBufferCopy;
typedef struct { u64 addr; u32 wb, h, bl, bh, bd, z, pitch; } GpuDmaSide;
typedef struct { GpuDmaSide src, dst; } Blit;
typedef struct {
    u64 gva, size;
    u32 w, h, bl, bh, bd, layers, volume;
    struct { u32 bpp; } f;
} Surf;
static Surf targets[20];
static u32 count;
static int async_want, dst_hit, dst_checks;
static int vk_rt_pages_hit(u64 addr, u64 span) {
    assert(addr == 32768 && span == 16384);
    dst_checks++;
    return dst_hit;
}
static int compute_hit, buffer_hit;
static int vk_compute_pages_hit(u64 a, u64 n) {
    assert(a == 4096 && n == 8192);
    return compute_hit;
}
static int vk_buf_pending_pages_hit(u64 a, u64 n) {
    assert(a == 4096 && n == 8192);
    return buffer_hit;
}
static int hit, available, events, lookups, inputs, staged, copies, g_perf_copyable_fast;
#define pend_hit_va(p,a,n) (++lookups, hit)
#define rt_bytes(s) ((s)->size)
#define flush_bytes(s) ((s)->size)
#define surf_volume(s) ((s)->volume)
static u32 rt_pending_over(u64 a, u64 n, Surf** local, u32 cap, Surf*** list) {
    assert(a == 4096 && n == 8192);
    *list = count > cap ? malloc(count * sizeof *local) : local;
    for (u32 i = 0; i < count; i++) (*list)[i] = &targets[i];
    return count;
}
#define vk_render_end() (events = 1)
#define vk_cmd() 7
#define vk_all_barrier(cb) (assert((cb) == 7), events = events * 10 + 2)
static void flush_copy(int cb, Surf* s, int scr, u64 at, u32 pitch) {
    assert(cb == 7 && s == &targets[count - 1] && scr == 9 && !at && pitch == 64);
    events = events * 10 + 3;
}
''' + direct + r'''
#define vk_release_need(...) ((void)0)
#define g_gfx_img_any 0
#define vk_gfx_image_pending(...) 0
#define vk_gfx_image_mem_need(...) ((void)0)
#define vk_bl_scratch(...) 9
#define vk_buf_get_strict(...) (++inputs, available)
#define stage_range(...) (++staged)
#define vk_bl_range(...) ((void)0)
#define vk_bl_move(...) (++copies)
#define rec_CmdCopyBuffer(cb,sb,scr,num,p) (assert((p)->n == 8192), ++copies)
static int run(Blit* b, int mode) {
    int cb, scr = 9;
    u64 dspan = 16384, sspan = 8192, at_a = 0, sat = 0;
    u32 pa = 64;
    g_perf_copyable_fast = mode;
    dst_checks = events = lookups = inputs = staged = copies = 0;
''' + select + r'''
    return cached;
}
int main(void) {
    Blit b = {.src = {4096, 64, 128, 1, 4, 0, 0, 64}, .dst = {.addr = 32768}};
    Surf exact = {4096, 8192, 16, 128, 1, 4, 0, 1, 0, {4}};
    hit = available = 1;
    for (int mode = 0; mode < 2; mode++)
        assert(!run(&b, mode) && staged == 1 && !lookups && !inputs && !events);
    /* Both cached inputs and direct RT copies would be clobbered by a destination overlay. */
    targets[0] = exact;
    dst_hit = 1;
    for (count = 0; count <= 1; ++count) {
        async_want = 0;
        assert(!run(&b, 2) && dst_checks == 1 && staged == 1 && !lookups && !inputs && !copies && !events);
        async_want = 1;
        assert(run(&b, 2) && !dst_checks && !staged && events == (count ? 1232 : 22));
    }
    count = 0;
    dst_hit = async_want = 0;
    assert(run(&b, 2) && inputs == 1 && copies == 1 && events == 22 && !staged);
    available = 0;
    assert(!run(&b, 3) && inputs && staged && !events);
    available = 1;
    count = 20;
    for (u32 i = 0; i < count; ++i) targets[i] = exact;
    targets[0].size = 4096;
    assert(run(&b, 3) && events == 1232 && !inputs && !staged && !copies);
    /* Even an exact target cannot bypass pending results on the same backing pages. */
    compute_hit = 1;
    assert(!run(&b, 3) && staged == 1 && !inputs && !events && !copies);
    compute_hit = 0;
    buffer_hit = 1;
    assert(!run(&b, 3) && staged == 1 && !inputs && !events && !copies);
    buffer_hit = 0;
    targets[0].gva--;
    assert(!run(&b, 2) && staged && !inputs && !events);
    targets[0].gva = 8193;
    assert(!run(&b, 2) && staged && !inputs && !events);
    targets[0] = exact;
    for (int i = 0; i < 10; ++i) {
        Surf* t = &targets[count - 1];
        *t = exact;
        switch (i) {
        case 0: t->size--; break;
        case 1: t->layers++; break;
        case 2: t->volume++; break;
        case 3: t->w--; break;
        case 4: t->h--; break;
        case 5: t->bl--; break;
        case 6: t->bh--; break;
        case 7: t->bd++; break;
        case 8: b.src.z++; break;
        case 9: b.src.z = 0; t->gva++; t->size--; break;
        }
        assert(!run(&b, 2) && staged && !inputs && !events);
    }
    count = 1;
    b.src.bl = targets[0].bl = 0;
    assert(run(&b, 2) && events == 1232 && !copies && !staged);
    b.src.pitch++;
    assert(!run(&b, 2) && staged && !events);
    b.src.pitch--;
    assert(vk_rt_blit_src(&b.src, 8192, 9, 0, 60) == -1);
    assert(vk_rt_blit_src(&b.src, 8192, 9, 0, 68) == -1);
    hit = 0;
    assert(run(&b, 2) && inputs && copies && events == 22);
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "blit.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
print("rt_blit_src PASS")
