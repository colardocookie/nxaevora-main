# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the production clear selection and load operation without a device."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
render = (src / "nx/gpu/vk/render.c").read_text()
extent = render[render.index("static VkExtent2D render_extent"):render.index("/* opens a rendering pass")]
defer = render[render.index("int g_perf_defer_clear;"):render.index("/* v: bit 0 depth")]
code = r'''
#include "nx/gpu/vk/defer_clear.h"
#include <assert.h>
#include <string.h>
typedef uint32_t u32;
typedef int32_t i32;
typedef struct { u32 width, height; } VkExtent2D;
typedef struct { struct { i32 x, y; } offset; VkExtent2D extent; } VkRect2D;
typedef struct { float depth; u32 stencil; } VkClearDepthStencilValue;
typedef union { u32 color[4]; VkClearDepthStencilValue depthStencil; } Value;
typedef struct { int loadOp; Value clearValue; } VkRenderingAttachmentInfo;
enum { VK_ATTACHMENT_LOAD_OP_CLEAR = 1 };
typedef struct {
    u32 sw, sh, layers, gva;
    uint8_t pending_clear;
    int pred_undefined, group, member, volume, writes, full;
    struct { int vk, stencil; } f;
    Value pending_clear_val;
} Surf;
typedef struct { u32 r3d[0x500]; int render_pred; } GpuChannel;
static struct { u32 n, open; Surf *rt[8], *zt; } g_rp;
static int diag;
#define vk_bls_diag4_clear(...) diag++
#define vk_surf_wrote(s) (s)->writes++
#define vk_rt_drawn_full(s) (s)->full++
static float scale = 1;
#define vk_scf(v) ((v) * scale)
#define r3d_clear_scissored(r) ((r)[0x43E] & 0x100 && ((r)[0x380] & 1))
#define vk_srgb_as(f, srgb) 0
''' + extent + defer + r'''
int main(void) {
    const char *values[] = {NULL, "0", "1", "", "01", "2", "1 ", "-1"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        assert(vk_defer_clear_parse(values[i], &bad) == (i == 2) && bad == (i > 2));
    }
    for (int i = 0; i < 256; i++) {
        int on = !(i & 1), pred = i & 2, sc = i & 4, layer = i & 8, layers = i & 16 ? 2 : 1, bound = i & 32;
        assert(vk_defer_clear_color_ok(on, pred, sc, layer, layers, i & 64 ? 7 : 15, bound, i & 128) == !i);
        for (int v = 0; v < 4; v++)
            assert(vk_defer_clear_depth_ok(on, pred, sc, layer, layers, v, i & 64, bound) ==
                   (!(i & 63) && (v & 1) && (!(i & 64) || v == 3)));
    }
    Surf c = {.sw=8, .sh=6, .layers=1}, z = c;
    Surf *rt[] = {&c};
    GpuChannel ch = {0};
    ch.r3d[0x360] = 0xff800001;
    ch.r3d[0x368] = 0x1ab;
    z.f.stencil = z.pred_undefined = 1;
    g_perf_defer_clear = 1;
#define BOTH(v) defer_clear(&ch, rt, &z, 1, 0, 15, 0, v, 0.75f)
    assert(!BOTH(1));
    c.group = 1; assert(!BOTH(3)); c.group = 0;
    z.member = 1; assert(!BOTH(3)); z.member = 0;
    c.f.vk = 1; assert(!BOTH(3)); c.f.vk = 0;
    z.sh--; assert(!BOTH(3)); z.sh++;
    c.sw--; assert(!BOTH(3)); c.sw++;
    g_rp.open = g_rp.n = 1;
    g_rp.rt[0] = &c; assert(!BOTH(3)); g_rp.rt[0] = NULL;
    g_rp.zt = &z; assert(!BOTH(3)); g_rp.zt = NULL;
    assert(!diag && !c.writes && !z.writes && !c.pending_clear && !z.pending_clear);
    u32 *r = ch.r3d;
    r[0x43E] = 0x100;
    r[0x380] = 1;
    r[0x381] = 8 << 16;
    r[0x382] = 6 << 16;
    g_perf_defer_clear = 0;
    assert(!BOTH(3));
    g_perf_defer_clear = 1;
    assert(BOTH(3)); /* exact */
    r[0x381] = 9 << 16;
    r[0x382] = 10 << 16;
    assert(BOTH(3)); /* clipped */
    r[0x381] |= 1;
    assert(!BOTH(3));
    r[0x381] = 7 << 16;
    assert(!BOTH(3));
    r[0x381] = 8 << 16;
    r[0x382] = 5 << 16;
    assert(!BOTH(3));
    r[0x382] = (6 << 16) | 6;
    assert(!BOTH(3));
    r[0x382] = (6 << 16) | 1;
    assert(!BOTH(3));
    r[0x4EB] = 1;
    r[0x3FE] = 10 << 16;
    r[0x382] = (12 << 16) | 4;
    assert(BOTH(3)); /* flipped, clips negative y to zero */
    r[0x382] = (9 << 16) | 4;
    assert(!BOTH(3));
    r[0x4EB] = 0;
    scale = 2;
    r[0x381] = 4 << 16;
    r[0x382] = 3 << 16;
    diag = 0;
    assert(BOTH(3) && diag == 1 && c.writes && c.full && z.writes && z.full && !z.pred_undefined);
    VkRenderingAttachmentInfo a = {0};
    clear_load(&c, (VkExtent2D){7,6}, 1, &a);
    clear_load(&c, (VkExtent2D){8,5}, 1, &a);
    assert(!a.loadOp && c.pending_clear && z.pending_clear);
    clear_load(&c, render_extent(rt,&z,1), 1, &a);
    assert(a.loadOp && !c.pending_clear && a.clearValue.color[0] == 0xff800001);
    clear_load(&z, render_extent(rt,&z,1), 2, &a);
    assert(!z.pending_clear && a.clearValue.depthStencil.depth == 0.75f && a.clearValue.depthStencil.stencil == 0xab);
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "clear.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
print("defer_clear PASS")
