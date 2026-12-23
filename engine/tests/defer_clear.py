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
colors = render[render.index("        const u32 before = nic;"):render.index("        /* a target left in the feedback-loop")]
feedback = render[render.index("    g_rp.fb_read = 0;"):render.index("    if (zloop &&")]
emit = render[render.index("    for (u32 k = 0; k < nic;"):render.index("    memcpy(g_rp.rt, rt,")]
code = r'''
#include "nx/gpu/vk/defer_clear.h"
#include "nx/gpu/vk/depth_feedback.h"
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
typedef struct { int loadOp, storeOp, imageView, imageLayout, sType; Value clearValue; } VkRenderingAttachmentInfo;
enum { VK_ATTACHMENT_LOAD_OP_CLEAR = 1 };
typedef struct {
    u32 sw, sh, layers, gva;
    uint8_t pending_clear;
    int layout, att, drawn, pred_undefined, group, member, volume, writes, traced, full;
    struct { int vk, stencil; } f;
    Value pending_clear_val;
    VkRect2D pending_clear_rect;
} Surf;
typedef struct { u32 r3d[0x500]; int render_pred; } GpuChannel;
static struct { u32 n, open, fb_read, fb_written; Surf *rt[8], *zt; } g_rp;
static int diag, ends, reasons, logs, g_perf_times;
extern int g_perf_defer_clear;
enum { VK_IMAGE_LAYOUT_UNDEFINED, PE_TARGET };
#define LOG(...) do { logs++; printf(__VA_ARGS__); } while (0)
#define vk_rt_drawn(s) (s)->drawn++
static void vk_render_end(void) { ends++; g_rp.open = 0; }
static void perf_pass_why(int why) { assert(why == PE_TARGET); reasons++; }
#define vk_bls_diag4_clear(...) diag++
enum { XFB_ORDER_SRC_CLEAR = 1 };
static void xfb_order_target_write(Surf* s, u8 src) {
    assert(src == XFB_ORDER_SRC_CLEAR);
    s->traced++;
}
#define vk_surf_wrote(s) (s)->writes++
#define vk_rt_drawn_full(s) (s)->full++
static float scale = 1;
#define vk_scf(v) ((v) * scale)
#define r3d_clear_scissored(r) ((r)[0x43E] & 0x100 && ((r)[0x380] & 1))
#define vk_srgb_as(f, srgb) 0
typedef Value VkClearValue;
typedef u32 VkImageAspectFlags;
typedef int VkCommandBuffer, VkImageView, VkImageLayout;
typedef struct { u32 aspect, mip, levels, layer, layers; } VkImageSubresourceRange;
typedef struct { u32 aspectMask, colorAttachment; Value clearValue; } VkClearAttachment;
typedef struct { VkRect2D rect; u32 baseArrayLayer, layerCount; } VkClearRect;
typedef struct {
    int sType;
    VkRect2D renderArea;
    u32 layerCount, colorAttachmentCount;
    VkRenderingAttachmentInfo *pColorAttachments, *pDepthAttachment, *pStencilAttachment;
} VkRenderingInfo;
enum { VK_IMAGE_ASPECT_COLOR_BIT = 8, VK_IMAGE_ASPECT_DEPTH_BIT = 16, VK_IMAGE_ASPECT_STENCIL_BIT = 32 };
enum { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, VK_STRUCTURE_TYPE_RENDERING_INFO,
       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
       VK_ATTACHMENT_LOAD_OP_LOAD = 0, VK_ATTACHMENT_STORE_OP_STORE = 1 };
static u32 flushed, fallback, commands;
static VkClearAttachment last;
static VkClearRect area;
static void rec_CmdBeginRendering(int cb, VkRenderingInfo* ri) {
    assert(cb && !g_rp.open && !fallback && ri->layerCount == 1);
    VkRenderingAttachmentInfo* a = ri->colorAttachmentCount ? ri->pColorAttachments : ri->pDepthAttachment;
    assert(a && a->imageView && a->loadOp == VK_ATTACHMENT_LOAD_OP_LOAD && a->storeOp == VK_ATTACHMENT_STORE_OP_STORE);
    assert(!ri->renderArea.offset.x && !ri->renderArea.offset.y);
    assert(ri->renderArea.extent.width == 64 && ri->renderArea.extent.height == 33);
    assert(ri->colorAttachmentCount ? !ri->pDepthAttachment && !ri->pStencilAttachment : ri->pStencilAttachment == a);
    fallback = 1;
}
static void rec_CmdClearAttachments(int cb, int n, VkClearAttachment* a, int count, VkClearRect* rect) {
    assert(cb && n == 1 && count == 1 && !rect->baseArrayLayer && rect->layerCount == 1);
    last = *a;
    area = *rect;
    if (fallback) {
        assert(fallback == 1 && !g_rp.open && !a->colorAttachment);
        fallback = 2;
    }
    commands++;
}
static void rec_CmdEndRendering(int cb) {
    assert(cb && fallback == 2 && !g_rp.open);
    fallback = 0;
}
#define vk_rt_attachment(s, srgb) 0 /* Simulate unavailable linear view. */
#define vk_surf_use(cb, target, ...) assert(!(target)->pending_clear)
#define rec_CmdClearColorImage(cb, img, layout, value, count, r) (flushed = (r)->aspect)
#define rec_CmdClearDepthStencilImage(cb, img, layout, value, count, r) (flushed = (r)->aspect)
''' + extent + defer + r'''
static void use(Surf* s) {
    int cb = 1;
    flushed = 0;
''' + flush + r'''
}
static void emit(InPassClear* ic, u32 nic) {
    int cb = 1;
''' + emit + r'''
}
static u32 color_begin(Surf* s, VkExtent2D ext, u32 fb, int load) {
    Surf* rt[3] = {NULL, NULL, s};
    u32 i = 2, nic = 0, color_clears = 0, loops = 5; /* slots 0 and 2 retain feedback layouts */
    VkRenderingAttachmentInfo ca[3] = {0};
    InPassClear ic[9];
''' + colors + r'''
    assert(ca[i].loadOp == load);
    use(s);
    emit(ic, nic);
''' + feedback + r'''
    return g_rp.fb_written;
}
static u32 fb;
static void begin(Surf* zt, VkExtent2D ext, int zt_ro, int depth, int stencil) {
    InPassClear ic[9];
    u32 nic = 0;
    VkRenderingAttachmentInfo za = {0};
''' + loads + r'''
        use(zt);
    }
    emit(ic, nic);
    assert(za.loadOp == depth && sa.loadOp == stencil);
    if (depth) assert(za.clearValue.depthStencil.depth == 0.75f);
    if (stencil) assert(sa.clearValue.depthStencil.stencil == 0xab);
}
int main(void) {
    const char *values[] = {NULL, "0", "1", "2", "3", "", "01", "4", "1x", "-1", "03", "3x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        assert(vk_defer_clear_parse(values[i], &bad) == (i && i < 5 ? (int)i - 1 : 0) && bad == (i > 4));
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
    assert(!c.traced && !z.traced);
    u32 *r = ch.r3d;
    r[0x43E] = 0x100;
    r[0x380] = 1;
    r[0x381] = 8 << 16;
    r[0x382] = 6 << 16;
    g_perf_defer_clear = 0;
    assert(!BOTH(3));
    g_perf_defer_clear = 1;
    assert(BOTH(3)); /* exact */
    assert(c.traced == 1 && z.traced == 1);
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
    assert(c.traced == c.writes && z.traced == z.writes);
    const int color_events = c.traced, depth_events = z.traced;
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
    assert(c.traced == color_events && z.traced == depth_events);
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
    scale = 1;
    c = (Surf){.sw=64, .sh=33, .layers=1, .att=1};
    z = c;
    r[0x381] = 64 << 16;
    r[0x382] = 33 << 16;
#define COLOR() defer_clear(&ch, rt, NULL, 1, 0, 15, 0, 0, 0)
#define MISSING() defer_clear(&ch, rt, NULL, 1, 2, 15, 0, 0, 0)
    for (int mode = 1; mode <= 2; mode++) {
        g_perf_defer_clear = mode;
        assert(!MISSING() && !Z(2,0));
        r[0x381] = 60 << 16;
        assert(!COLOR());
        r[0x381] = 64 << 16;
    }
    assert(g_dc_stats.reject[DC_REJ_NULL] == 2);
    g_perf_defer_clear = 3;
    assert(COLOR());
    g_rp.open = 1;
    int before = ends;
    assert(MISSING() && Z(2,0));
    assert(defer_clear(&ch, rt, NULL, 1, 0, 0, 0, 1, 0));
    r[0x381] = 0;
    assert(COLOR() && g_dc_stats.noops == 4);
    assert(g_rp.open && ends == before && c.pending_clear == VK_PC_COLOR && c.writes == 1);
    ext = (VkExtent2D){64,33};
    g_rp.open = 0;
    assert(color_begin(&c, ext, 4, 1) == 4);
    assert(color_begin(&c, ext, 0, 0) == 0);
    assert(!commands && !flushed && !c.pending_clear);
    assert(c.traced == 1 && !z.traced);
    r[0x381] = 60 << 16;
    assert(!COLOR() && !Z(1,0));
    assert(g_dc_stats.reject[DC_REJ_SUB_UNDEF] == 2);
    c.layout = z.layout = 1;
    z.f.stencil = 1;
    assert(defer_clear(&ch, rt, NULL, 1, 0, 15, 0, 3, 0));
    VkDcRect sub = {0,0,60,33};
    assert(vk_dc_rect_eq(dc_rect(c.pending_clear_rect), sub) && c.drawn == 1 && c.full == 1);
    assert(COLOR());
    g_rp.open = 1;
    r[0x381] = 50 << 16;
    assert(!COLOR());
    r[0x381] = (64 << 16) | 60;
    assert(!COLOR() && g_rp.open && ends == before && vk_dc_rect_eq(dc_rect(c.pending_clear_rect), sub));
    r[0x381] = 62 << 16;
    assert(COLOR() && !g_rp.open && ends == before + 1);
    assert(color_begin(&c, ext, 0, 0) == 4);
    assert(commands == 1 && !flushed && !c.pending_clear && last.colorAttachment == 2);
    assert(last.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT && area.rect.extent.width == 62);
    assert(!memcmp(last.clearValue.color, &r[0x360], 16));
    r[0x381] = 60 << 16;
    c.att = 0;
    assert(!COLOR() && !c.pending_clear);
    c.att = 1;
    c.f.vk = 1;
    memcpy(&r[0x360], cc, sizeof cc);
    assert(COLOR() && color_begin(&c, ext, 4, 0) == 0);
    c.f.vk = 0;
    assert(commands == 2 && !fallback && !flushed && !last.colorAttachment && vk_dc_rect_eq(dc_rect(area.rect), sub));
    assert(COLOR()); color_begin(&c, (VkExtent2D){59,33}, 0, 0);
    assert(commands == 3 && !flushed && !last.colorAttachment && g_dc_stats.inpass == 1);
    assert(Z(1,0.75f));
    r[0x381] = 61 << 16;
    g_rp.open = 1;
    assert(!BOTH(2) && g_rp.open && !c.pending_clear && z.pending_clear == VK_PC_DEPTH);
    assert(g_dc_stats.reject[DC_REJ_OVERLAP] == 3);
    r[0x381] = 60 << 16;
    assert(Z(2,0) && z.pending_clear == (VK_PC_DEPTH | VK_PC_STENCIL) && !g_rp.open);
    begin(&z, ext, 0, 0, 0);
    assert(commands == 4 && !flushed && !z.pending_clear && z.drawn == 2 && !z.full);
    assert(last.aspectMask == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
    assert(last.clearValue.depthStencil.depth == 0.75f && last.clearValue.depthStencil.stencil == 0xab);
    assert(Z(2,0)); begin(&z, ext, 1, 0, 0);
    assert(commands == 5 && !flushed && last.aspectMask == VK_IMAGE_ASPECT_STENCIL_BIT && !fallback);
    r[0x380] = 0;
    c.sw = 512; c.sh = 270; z.sw = 480; z.sh = 270;
    c.layout = 0;
    assert(!BOTH(0));
    c.layout = 1;
    assert(BOTH(0) && c.full == 1);
    color_begin(&c, (VkExtent2D){480,270}, 0, 0);
    assert(commands == 6 && !flushed && g_dc_stats.inpass == 3);
    assert(vk_dc_rect_eq(dc_rect(area.rect), (VkDcRect){0,0,480,270}));
    z.sw = 64; z.sh = 33;
    r[0x380] = 1;
    fb = VK_FB_DEPTH_BIT;
    assert(Z(1,0.75f)); begin(&z, (VkExtent2D){64,33}, 0, 0, 0);
    assert(commands == 7 && !flushed && last.aspectMask == VK_IMAGE_ASPECT_DEPTH_BIT && g_dc_stats.inpass == 3);
    for (int i = 0; i < DC_REJ_COUNT; i++) assert(g_dc_stats.reject[i]);
    vk_defer_clear_line(600);
    assert(!g_dc_stats.inpass && !g_dc_stats.noops);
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
