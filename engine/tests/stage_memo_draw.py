# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the graphics stage lookup with a counting descriptor builder and no device."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
render = (src / "nx/gpu/vk/render.c").read_text()
start = render.index("static VkDescriptorSet stage_set_(")
lookup = render[start:render.index("/* SNX_ARCEUS_PASS_GUEST:", start)]
decl = lookup[:lookup.index(";")]
indirect = next(line for line in render.splitlines() if "unsafe && (st->bindless" in line)

bake = render[render.index("        if (memo && (memo->key.dyn_cb_mask"):render.index("        dw_cbuf(&d, set, set_index")]
start = render.index("        if (unsafe && !*unsafe) {", start)
pixel = render[start:render.index("        /* a raw load", start)]
vk = src / "nx/gpu/vk"
surface = (vk / "surface.c").read_text()
for text, function in [(render, "void vk_render_end("), (surface, "void vk_surf_use("),
                       (surface, "static u64 surf_free("), (surface, "void vk_surf_forget_all("),
                       ((vk / "texture.c").read_text(), "static int tex_upload(")]:
    body = text[text.index(function):].split("\n}", 1)[0]
    assert "vk_stage_memo_bump();" in body, function
release = (vk / "release.c").read_text()
assert "__atomic_store_n(&g_rhead," in release and "__atomic_load_n(&g_rhead," in release

host = r"""
#include <assert.h>
#include <stdio.h>
#include "nx/gpu/vk/dyn_ubo.h"
#include "nx/gpu/vk/stage_memo.h"
#define VK_NULL_HANDLE 0
#define draw_stencil_writes(r, zt) ((zt) && (zt)->f.stencil)
#define vk_bls_lit_program(s) lit
#define vk_release_head() head
static uint64_t head;
static float g_scene_shift;
static int g_vk_anisotropy, lit, drawn;
#define vk_rt_drawn_in(lo,hi,out,max) drawn
typedef uint32_t u32;
typedef uint64_t u64;
typedef uintptr_t VkDescriptorSet, VkBuffer;
typedef int TexRes, DrawImages;
typedef struct { int xs_mask; } VkDrawStorage;
static VkDrawStorage storage;
typedef struct { u32 r3d[0x1000]; u64 cbind[5][18]; u32 cbind_size[5][18]; } GpuChannel;
typedef struct { struct { int stencil; } f; u64 gva, size; u32 w, h, sw, sh; int is_rt, guest_copy; } Surf;
typedef struct { int indexed; struct { u32 cbuf_mask, ntex, ngbuf, nimg; } si; } VkSh;
enum { ST_FS = 4, SNX_TEX_INDEXED = 4 };
typedef struct { int bindless, flags; } Texture;
static Texture tex;
static struct { u64 adds, gain_gen; } g_pend_any;
static struct { u64 larger, scene; } g_spatial;
static u32 g_vk_epoch, g_vk_surf_epoch, g_vk_present;
static int g_gfx_img_any, g_vk_watch, g_perf_dyn_ubo, g_perf_own_arena;
#define shader_vk_set(stage) ((stage) == ST_FS ? 1 : 0)
static u64 g_vk_dset_reused, gw;
static int temporal, pending, change, builds;
#define vk_stage_memo_bump() (++g_vk_stage_memo_gen)
static u64 submit = 1, frame = 1, cpu_dirty = UINT64_MAX;
#define vk_submit_number() submit
#define vk_frame_id() frame
#define vk_buf_retire_gen() 0
#define vk_stage_tex_bump() (++g_vk_stage_tex_gen)
#define stage_frame_values(bits) ((void)0)
#define gpu_mem_dirty_since(g,a,n) (cpu_dirty - (a) < (n))
#define gpu_mem_generation() gw
#define vk_compute_adds() 2
static u64 adds, gfx_gain, blocked = UINT64_MAX, gfx_blocked = UINT64_MAX;
static u32 map_gen;
static int g_perf_pend_gain, event;
static VkBuffer buf = 10;
static u64 off = 256;
#define vk_buf_adds() adds
#define vk_buf_gain_gen() gfx_gain
#define vk_buf_map_gen() map_gen
#define pend_hit(p,a,n) (blocked - (a) < (n))
#define vk_buf_pending(a,n) (gfx_blocked - (a) < (n))
static u32 cb_range(const GpuChannel* c, int st, const VkSh* s, int i) {
    (void)s;
    return 16 + c->cbind_size[st][i];
}
extern u64 g_vk_stage_memo_gen;
static int cb_get(const GpuChannel* c, int st, int i, u32 sz, VkBuffer* b, u64* o) {
    (void)c; (void)st; (void)i; (void)sz;
    *b = buf; *o = off;
    switch (event) {
    case 1: *b = buf; *o = off; return 0;
    case 2: vk_stage_memo_bump(); break;
    case 3: pending = 1; break;
    case 4: map_gen++; break;
    case 5: gw++; break;
    case 6: gfx_gain++; break;
    case 7: g_pend_any.gain_gen++; break;
    case 8: head++; break;
    case 9: adds++; break;
    }
    return 1;
}
#define vk_ww_epoch() 4
#define vk_temporal_enabled() temporal
#define vk_release_writing() pending
#define temporal_readers_program(x) (x)
#define vk_vfog_on() 0
#define vfog_lit_program(x) 0
#define SNX_ZONE(a,b)
#define SNX_ZONE_END(a)
#define LOG printf
"""

builder = r""" {
    (void)ch; (void)stage; (void)s; (void)rt; (void)zt; (void)n; (void)zt_ro; (void)fb;
    (void)scaled; (void)aspect; (void)res; (void)draw; (void)images; (void)base_fs;
    int set_index = shader_vk_set(stage), i = 6;
    VkBuffer b = buf;
    u64 o = off;
    u32 sz = cb_range(ch, stage, s, i);
    BAKE
    if (dyn_offs) vk_dyn_ubo_offset_stage(g_perf_dyn_ubo, set_index, g_perf_own_arena, i, &o, dyn_offs);
    const Texture* st = &tex;
    if (memo) {
        Surf image = {.gva = 0x5000, .size = 128}, *t = &image;
        u32 handle = (2u << 20) | 1;
        PIXEL
    }
    if (change) gw++;
    INDIRECT
    return ++builds;
}
static GpuChannel ch;
static VkSh sh = {.si = {.cbuf_mask = 64, .ntex = 1}};
static Surf a, b, *rt[1] = {&a};
static u32 offsets[4];
static VkDescriptorSet draw(void) {
    offsets[0] = 0;
    offsets[1] = 99;
    VkDescriptorSet set = stage_set(&ch, 0, &sh, rt, NULL, 1, NULL, NULL, NULL, NULL, NULL, &storage, NULL, 0, offsets, NULL);
    if (g_perf_dyn_ubo == 1) assert(offsets[0] == (u32)off && offsets[1] == 99);
    else assert(offsets[2] == (u32)off);
    return set;
}
static void bypass(int* flag) {
    vk_stage_memo_reset();
    *flag = 1;
    int before = builds;
    draw();
    draw();
    assert(builds == before + 2 && !g_stage_memo[0][0].valid);
    *flag = 0;
}
int main(void) {
    g_perf_dyn_ubo = 1;
    ch.r3d[0x982] = 3;
    assert(draw() == 1 && draw() == 2);
    g_perf_stage_memo = 1;
    assert(draw() == 3 && draw() == 3 && g_vk_dset_reused == 1);
    ch.cbind[0][5]++;
    assert(draw() == 3);
    ch.cbind[0][3]++;
    assert(draw() == 4);
    ch.cbind_size[0][6]++;
    assert(draw() == 5);
    rt[0] = &b;
    assert(draw() == 6);
    ch.r3d[0x55F]++;
    assert(draw() == 7);
    vk_stage_memo_bump();
    assert(draw() == 8);
    ch.cbind[0][6] += 256;
    assert(draw() == 9); /* Level one still keys the full dynamic address. */
    bypass(&tex.bindless);
    bypass(&sh.indexed);
    bypass(&temporal);
    bypass(&storage.xs_mask);
    bypass(&drawn);
    b.gva = 0x4fff;
    b.size = 2;
    vk_stage_memo_reset();
    draw();
    assert(!g_stage_memo[0][0].valid);
    b.size = 1;
    bypass(&g_pg_draw);
    bypass(&g_vk_watch);
    bypass(&g_gfx_img_any);
    bypass(&pending);
    bypass(&change);
    TexRes res = 0;
    VkStageMemoClock resolved = stage_clock();
    lit = 1;
    stage_set(&ch, 4, &sh, rt, NULL, 1, NULL, NULL, NULL, NULL, &res, NULL, NULL, 0, offsets, &resolved);
    assert(!g_stage_memo[4][0].valid);
    lit = 0;
    head++;
    stage_set(&ch, 4, &sh, rt, NULL, 1, NULL, NULL, NULL, NULL, &res, NULL, NULL, 0, offsets, &resolved);
    assert(!g_stage_memo[4][0].valid);
    g_perf_stage_memo = 2;
    g_perf_dyn_ubo = 3;
    g_perf_own_arena = 1;
    g_perf_pend_gain = 1;
    ch.r3d[0x55E] = 0x1000;
    ch.r3d[0x558] = 0x2000;
    ch.cbind[0][3] = 0x3000;
    ch.cbind_size[0][3] = 128;
    ch.cbind[0][6] = 0x4000;
    VkDescriptorSet set = draw();
    g_scene_shift = -0.5f;
    assert(draw() == ++set);
    g_vk_anisotropy = 4;
    assert(draw() == ++set);
    head++;
    assert(draw() == ++set);
    for (int j = 0; j < 256; ++j) {
        ch.cbind[0][6] += 256;
        off += 256;
        adds++;
        g_pend_any.adds++;
        offsets[3] = 42;
        assert(draw() == set && !offsets[0] && !offsets[1] && !offsets[3]);
    }
    buf++;
    assert(draw() == ++set);
    off += 1ull << 32;
    assert(draw() == ++set);
    ch.cbind_size[0][6]++;
    assert(draw() == ++set);
    ch.cbind[0][3]++;
    assert(draw() == ++set);
    ch.r3d[0x982] = 6;
    assert(draw() == ++set);
    ch.cbind[0][6]++;
    assert(draw() == ++set);
    ch.r3d[0x982] = 3;
    for (event = 1; event <= 8; event++) {
        vk_stage_memo_reset();
        set = draw();
        assert(draw() == set + 1);
        pending = 0;
    }
    event = 9;
    vk_stage_memo_reset();
    set = draw();
    assert(draw() == set);
    event = 0;
    const u64 ranges[] = {0x103f, 0x205f, 0x307f, 0x507f};
    for (unsigned j = 0; j < 4; j++) {
        vk_stage_memo_reset();
        blocked = ranges[j];
        set = draw();
        g_pend_any.adds++;
        assert(draw() == set + 1);
    }
    blocked = UINT64_MAX;
    gfx_blocked = 0x3001;
    vk_stage_memo_reset();
    set = draw();
    adds++;
    assert(draw() == set + 1);
    gfx_blocked = UINT64_MAX;
    g_perf_pend_gain = 0;
    set = draw();
    adds++;
    assert(draw() == set + 1);
    g_perf_pend_gain = 1;
    resolved = stage_clock();
    adds++;
    stage_set(&ch, 4, &sh, rt, NULL, 1, NULL, NULL, NULL, NULL, &res, NULL, NULL, 0, offsets, &resolved);
    assert(!g_stage_memo[4][0].valid);
    g_perf_stage_memo = 3;
    vk_stage_memo_reset();
    set = draw();
    vk_stage_memo_bump(); /* a pass boundary */
    submit++; head++; gw++;
    assert(draw() == set);
    u64 old = ch.cbind[0][3];
    ch.cbind[0][3] += 4096;
    assert(draw() != set);
    ch.cbind[0][3] = old;
    assert(draw() == set);
    for (unsigned j = 0; j < 4; j++) {
        cpu_dirty = ranges[j];
        gw++;
        int next = draw();
        assert(next != set);
        set = next;
    }
    cpu_dirty = UINT64_MAX;
    vk_stage_tex_bump();
    assert(draw() != set);
    set = draw();
    frame++;
    assert(draw() != set);
    set = draw();
    VkStageMemoKey key = stage_key(&ch, 0, &sh, rt, NULL, 1);
    g_stage_memo[0][vk_stage_memo_slot(&key)].tex_overflow = 1;
    gw++;
    assert(draw() != set);
    pending = 1;
    set = draw();
    assert(draw() != set);
    pending = 0;
    vk_stage_memo_line(600);
    assert(!g_stage_memo_hits && !g_stage_memo_misses);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "draw.c"
    exe = Path(tmp) / "draw.exe"
    source.write_text(host + lookup + decl + builder.replace("INDIRECT", indirect).replace("BAKE", bake).replace("PIXEL", pixel))
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    print("stage_memo_draw PASS")
