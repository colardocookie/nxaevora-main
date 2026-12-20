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
surface = (src / "nx/gpu/vk/surface.c").read_text()
flush = surface[surface.index("    if (s->pending_clear)"):surface.index("    /* SNX_ARCEUS_UPSCALER=spatial: every use")]
loads = render[render.index("    VkRenderingAttachmentInfo sa = za;"):render.index("        if (zt_ro)\n            vk_surf_use")]
code = r'''
#include "nx/gpu/vk/defer_clear.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
typedef uint8_t u8;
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
    int layout, drawn, pred_undefined, group, member, volume, writes, full;
    struct { int vk, stencil; } f;
    Value pending_clear_val;
} Surf;
typedef struct { u32 r3d[0x500]; int render_pred; } GpuChannel;
static struct { u32 n, open; Surf *rt[8], *zt; } g_rp;
static int diag, ends, reasons, logs, g_perf_times;
extern int g_perf_defer_clear;
enum { VK_IMAGE_LAYOUT_UNDEFINED, PE_TARGET };
#define LOG(...) do { logs++; printf(__VA_ARGS__); } while (0)
#define vk_rt_drawn(s) (s)->drawn++
static void vk_render_end(void) { ends++; g_rp.open = 0; }
static void perf_pass_why(int why) { assert(why == PE_TARGET); reasons++; }
#define vk_bls_diag4_clear(...) diag++
#define vk_surf_wrote(s) (s)->writes++
#define vk_rt_drawn_full(s) (s)->full++
static float scale = 1;
#define vk_scf(v) ((v) * scale)
#define r3d_clear_scissored(r) ((r)[0x43E] & 0x100 && ((r)[0x380] & 1))
#define vk_srgb_as(f, srgb) 0
''' + extent + defer + r'''
typedef Value VkClearValue;
typedef u32 VkImageAspectFlags;
typedef struct { u32 aspect, mip, levels, layer, layers; } VkImageSubresourceRange;
enum { VK_IMAGE_ASPECT_COLOR_BIT = 8, VK_IMAGE_ASPECT_DEPTH_BIT = 16, VK_IMAGE_ASPECT_STENCIL_BIT = 32 };
static u32 flushed;
#define vk_surf_use(cb, target, ...) assert(!(target)->pending_clear)
#define rec_CmdClearColorImage(cb, img, layout, value, count, r) (flushed = (r)->aspect)
#define rec_CmdClearDepthStencilImage(cb, img, layout, value, count, r) (flushed = (r)->aspect)
static void use(Surf* s) {
    flushed = 0;
''' + flush + r'''
}
static void begin(Surf* zt, VkExtent2D ext, int zt_ro, int depth, int stencil) {
    VkRenderingAttachmentInfo za = {0};
''' + loads + r'''
        use(zt);
    }
    assert(za.loadOp == depth && sa.loadOp == stencil);
    if (depth) assert(za.clearValue.depthStencil.depth == 0.75f);
    if (stencil) assert(sa.clearValue.depthStencil.stencil == 0xab);
}
int main(void) {
    const char *values[] = {NULL, "0", "1", "2", "", "01", "3", "1x", "-1"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        assert(vk_defer_clear_parse(values[i], &bad) == (i == 3 ? 2 : i == 2) && bad == (i > 3));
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
    VkExtent2D ext = {8,6};
    assert(z.pending_clear == (VK_PC_DEPTH | VK_PC_STENCIL));
    begin(&z, ext, 0, 1, 1);
    assert(!flushed && !z.pending_clear && !g_dc_stats.deferred && !g_dc_stats.loads);
    vk_defer_clear_line(600);
    assert(!logs);
    g_perf_times = 1;
    g_perf_defer_clear = 0;
    vk_defer_clear_line(600);
    assert(!logs);
    g_perf_defer_clear = 1;
    assert(!BOTH(1) && g_dc_stats.reject[DC_REJ_DS_PARTIAL] == 1);
    g_rp.rt[0] = &c;
    assert(!BOTH(3) && g_dc_stats.reject[DC_REJ_BOUND] == 1);
    g_perf_defer_clear = 2;
    c.f.vk = 1;
    float cc[] = {0,1,0,0.5f};
    const float invalid[] = {0.5f, -0.5f, 1.5f, NAN};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) {
            memcpy(&r[0x360], cc, sizeof cc);
            memcpy(&r[0x360+i], &invalid[j], sizeof(float));
            assert(!BOTH(3));
        }
    }
    assert(g_dc_stats.reject[DC_REJ_SRGB] == 12);
    memcpy(&r[0x360], cc, sizeof cc);
    ch.render_pred = 1; assert(!BOTH(3)); ch.render_pred = 0;
    r[0x381]++; assert(!BOTH(3)); r[0x381]--;
    c.layers++; assert(!BOTH(3)); c.layers--;
    assert(!defer_clear(&ch, rt, &z, 1, 0, 7, 0, 3, 0));
    assert(!defer_clear(&ch, rt, &z, 1, 0, 15, 1, 3, 0));
    z.group = 1; assert(!BOTH(3)); z.group = 0;
    z.sw++; assert(!BOTH(3)); z.sw--;
    assert(!BOTH(1) && !BOTH(2));
    assert(g_rp.open && !ends && !reasons && !c.pending_clear && !z.pending_clear && diag == 1);
    assert(BOTH(3) && ends == 1 && reasons == 1 && !g_rp.open);
    assert(c.pending_clear == VK_PC_COLOR && !memcmp(&c.pending_clear_val.color, cc, sizeof cc));
    assert(!BOTH(1) && !BOTH(2) && g_dc_stats.reject[DC_REJ_DS_UNDEF] == 4);
    assert(g_dc_stats.deferred == 1);
    use(&c);
    assert(flushed == VK_IMAGE_ASPECT_COLOR_BIT);
    begin(&z, ext, 0, 1, 1);
    assert(!flushed && g_dc_stats.loads == 2 && g_dc_stats.flushes == 1);
    z.layout = 1;
    g_rp.open = 1;
    g_rp.zt = &z;
    int full = z.full;
#define Z(v,d) defer_clear(&ch, rt, &z, 1, 0, 0, 0, v, d)
    assert(Z(1,0.75f) && !g_rp.open && ends == 3 && reasons == 2);
    assert(z.pending_clear == VK_PC_DEPTH);
    assert(Z(2,0.25f) && z.pending_clear == (VK_PC_DEPTH | VK_PC_STENCIL));
    assert(ends == 3 && z.drawn == 2 && z.full == full);
    VkRenderingAttachmentInfo depth = {0}, stencil = {0};
    clear_load(&z, ext, VK_PC_DEPTH, &depth);
    assert(depth.loadOp && depth.clearValue.depthStencil.depth == 0.75f && z.pending_clear == VK_PC_STENCIL);
    clear_load(&z, ext, VK_PC_STENCIL, &stencil);
    assert(stencil.loadOp && stencil.clearValue.depthStencil.stencil == 0xab && !z.pending_clear);
    assert(Z(1,0.75f)); begin(&z, ext, 0, 1, 0);
    assert(Z(2,0)); begin(&z, ext, 0, 0, 1);
    assert(Z(1,0.75f)); begin(&z, ext, 1, 0, 0);
    assert(flushed == VK_IMAGE_ASPECT_DEPTH_BIT);
    assert(Z(2,0)); begin(&z, (VkExtent2D){7,6}, 0, 0, 0);
    assert(flushed == VK_IMAGE_ASPECT_STENCIL_BIT);
    assert(Z(3,0.75f)); begin(&z, ext, 1, 0, 0);
    assert(flushed == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
    for (int i = 0; i < DC_REJ_COUNT; i++) assert(g_dc_stats.reject[i]);
    vk_defer_clear_line(600);
    assert(logs == 1 && !g_dc_stats.deferred && !g_dc_stats.flushes && !g_dc_stats.loads);
    for (int i = 0; i < DC_REJ_COUNT; i++) assert(!g_dc_stats.reject[i]);
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "clear.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
print("defer_clear PASS")
