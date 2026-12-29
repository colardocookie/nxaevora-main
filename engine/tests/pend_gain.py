# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the renderer's texture and constant buffer cache decisions without Vulkan."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
vk = src / "nx/gpu/vk"
render = (vk / "render.c").read_text()
header = (vk / "vk.h").read_text()
buffer = (vk / "buffer.c").read_text()


def section(text, first, after):
    start = text.index(first)
    return text[start:text.index(after, start)]


host = r"""
#include <stdint.h>
#include <assert.h>
#include <string.h>
#include <stdlib.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint8_t u8;
typedef int VkBuffer, VkImageView, VkSampler;
#define VK_NULL_HANDLE 0
#define vk_tex_bind_fast_recheck(mask) 0
#define vk_tex_recheck_memo(t, ...) (t)
static int copies;
static void* counted(void* d, const void* s, size_t n) { copies++; return memcpy(d, s, n); }
#define memcpy counted
#include "nx/gpu/vk/tex_memo_fast.h"
#include "nx/gpu/vk/pend_gain.h"
#undef memcpy
typedef struct { u64 adds, gain_gen, page; } Pages;
static Pages g_out_pages, g_held_pages, g_pend_any;
static int pend_hit(const Pages* p, u64 a, u64 n) {
    return n && p->page && a <= p->page + 4095 && a + n > p->page;
}
extern int g_perf_pend_gain;
typedef struct { u32 r3d[0x600]; u64 cbind[5][18]; } GpuChannel;
typedef struct { u64 gva, size; int is_rt, layout; } Surf;
static GpuChannel ch;
static Surf tex = {0x30000, 8192, 0, 1};
static int reads, rt_reads, dirty, g_gfx_img_any, g_perf_draw = 1;
static u32 g_vk_surf_epoch, g_vk_epoch;
static u64 compute, submit;
static int queries, overlap, fetches, g_cs_any, g_gfx_any = 1, g_gfx_held_any;
static struct { int tex_hit, tex_miss; } g_perf;
#define LOG_LIMIT(...) ((void)0)
#define VK_IMAGE_LAYOUT_UNDEFINED 0
#define vk_surf_defined(t) ((t)->layout != VK_IMAGE_LAYOUT_UNDEFINED)
#define vk_rt_find(a) (tex.is_rt ? &tex : NULL)
#define vk_rt_note_read(t) rt_reads++
#define vk_tex_recheck(t) (t)
#define vk_tex_from_tic(t) (&tex)
static u32 ww_epoch = 1, map_gen = 1;
static u64 image, frame = 1, retire;
static int g_perf_stage_memo, is_safe, writes, ww_checks;
static const u8 headers[32];
#define vk_ww_epoch() ww_epoch
#define vk_ww_now() 7
#define vk_ww_active() 1
#define vk_buf_map_gen() map_gen
#define vk_buf_retire_gen() retire
#define vk_frame_id() frame
#define vk_buf_frame_safe(...) is_safe
#define vk_release_need(...) ((void)0)
#define vk_gfx_image_pending(a,n) (image - (a) < (n))
#define gmem_host(a,n) headers
static int vk_written_since(const u8* p, u64 n, u32 ws) {
    assert(p == headers && n == 32 && ws == 7);
    ww_checks++;
    return writes;
}
#define gpu_mem_generation() 1
#define gpu_mem_dirty_since(...) dirty
#define vk_submit_number() submit
#define vk_compute_adds() compute
#define vk_compute_mem_need(...) (g_vk_epoch++)
#define vk_buf_pending(a,n) (queries++, overlap)
#define perf_bind(...) ((void)0)
#define vk_buf_copy(a,n,b,o) 0
#define vk_buf_get_strict(a,n,b,o) (*(b) = ++fetches, *(o) = (a), 1)
static void vk_gmem_words(u64 a, u32* dst, int count) {
    reads++;
    for (int k = 0; k < count; k++) dst[k] = (u32)a + k;
}
"""
host += section(buffer, "u64 vk_buf_adds(void) {", "int vk_buf_pending_unsubmitted(")
host += section(header, "typedef struct {\n    u64 adds, gain_gen;", "int vk_buf_pending_any(")
host += section(render, "typedef struct TexMemo TexMemo;", "/* The frame pass census")
host += section(render, "struct TexMemo {", "static void tex_resolve(")
host += section(render, "static void tex_resolve(GpuChannel* ch, u32 handle, TexRes* x) {", "/* The surface of the first fragment")
host += section(render, "typedef struct CbCache {", "static int cb_get(")
host += section(render, "static int cb_get(", "\n}\n") + "\n}\n"

cases = r"""
static void texture(int mode, u64 occupied, int rt) {
    memset(g_tex_memo, 0, sizeof g_tex_memo);
    tex.is_rt = rt;
    g_pend_any.page = occupied;
    reads = rt_reads = copies = 0;
    TexRes x = {0}, y = {0};
    tex_resolve(&ch, 0, &x);
    assert(reads == 2);
    g_pend_any.adds++;
    tex_resolve(&ch, 0, &y);
    int hit = (mode & 1) && (!occupied || (rt && occupied == 0x31000));
    assert(reads == (hit ? 2 : 4) && rt_reads == (rt && hit));
    assert(copies == (mode & 2 ? 0 : 4));
    assert(y.t == &tex && y.have && !y.handle);
    for (int k = 0; k < 8; k++) {
        assert(y.tic[k] == 0x10000u + k && y.tsc[k] == 0x20000u + k);
    }
    int before = reads;
    g_pend_any.gain_gen++; /* new alias of a pending page, unchanged adds */
    tex_resolve(&ch, 0, &x);
    assert(reads == before + 2 * hit);
    /* A different handle in the same bucket must leave the first draw's words intact. */
    u32 h = 1;
    while ((h * 0x9E3779B1u) >> 22) h++;
    tex_resolve(&ch, h, &x);
    assert(x.tic[0] != y.tic[0] && y.tic[7] == 0x10007 && y.tsc[7] == 0x20007);
}
static void constant(int mode, Pages* table, int shared) {
    submit++;
    g_out_pages = g_held_pages = (Pages){0};
    table->page = shared ? 0x41000 : 0x90000;
    queries = fetches = overlap = 0;
    u64 off;
    VkBuffer buf;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off) && buf == 1 && queries == 1);
    table->adds++;
    overlap = shared;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off));
    assert(queries == (shared || !(mode & 1) ? 2 : 1));
    assert(buf == (shared ? 2 : 1));
    overlap = 0;
    int before = queries;
    compute++;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off) && queries == before + 1);
    submit++;
    table->page = 0;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off));
    table->gain_gen++;
    table->page = 0x41000;
    before = queries;
    assert(cb_get(&ch, 0, 0, 32, &buf, &off) && queries == before + (mode & 1));
    overlap = 1;
    table->adds++;
    before = fetches;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off) && fetches == before + 1);
    overlap = 0;
    submit++;
    table->page = 0;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off));
    table->gain_gen++;
    table->adds++;
    before = queries;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off) && queries == before + 1);
    table->adds++;
    assert(cb_get(&ch, 0, 0, 8192, &buf, &off) && queries == before + (mode & 1 ? 1 : 2));
}
static void fast(void) {
    g_perf_tex_memo_fast = 1;
    g_perf_stage_memo = 3;
    g_gfx_img_any = 1;
    g_pend_any.page = 0;
    dirty = overlap = 0;
    image = 0xf0000;
    tex.is_rt = 1;
    memset(g_tex_memo, 0, sizeof g_tex_memo);
    TexRes x = {0};
    reads = 0;
    tex_resolve(&ch, 0, &x);
    ww_epoch++;
    tex_resolve(&ch, 0, &x);
    assert(reads == 2 && ww_checks == 2);
    map_gen++; ww_epoch++;
    tex_resolve(&ch, 0, &x);
    assert(reads == 4 && ww_checks == 2);
    image = tex.gva;
    tex_resolve(&ch, 0, &x);
    assert(reads == 6);
    image = 0x10000;
    tex_resolve(&ch, 0, &x);
    assert(reads == 8);
    image = 0;
    writes = 1; ww_epoch++;
    tex_resolve(&ch, 0, &x);
    assert(reads == 10);
    TexMemo empty = {.map_gen = map_gen, .ww_epoch = ww_epoch};
    assert(tex_headers_valid(&empty, 0x10000, 0x20000));
    VkBuffer b;
    u64 off;
    is_safe = 1;
    g_vk_epoch++;
    int before = fetches;
    for (unsigned i = 0; i < 8; i++) {
        ch.cbind[0][0] = 0x80000 + (i % 4) * 4096;
        assert(cb_get(&ch, 0, 0, 128, &b, &off) && off == ch.cbind[0][0]);
        submit++;
    }
    assert(fetches == before + 4);
    retire++;
    assert(cb_get(&ch, 0, 0, 128, &b, &off) && fetches == before + 5);
    frame++; submit++; is_safe = 0;
    assert(cb_get(&ch, 0, 0, 128, &b, &off) && fetches == before + 6);
    submit++;
    assert(cb_get(&ch, 0, 0, 128, &b, &off) && fetches == before + 7);
    g_cs_any = 1;
    compute++;
    assert(cb_get(&ch, 0, 0, 128, &b, &off) && fetches == before + 8);
}
int main(void) {
    assert(vk_pend_gain_parse(NULL) == 3 && vk_pend_gain_parse("0") == 0);
    assert(!vk_pend_gain_parse("") && !vk_pend_gain_parse("4") && !vk_pend_gain_parse("03"));
    g_pend_any.adds = 99;
    ch.r3d[0x55E] = 0x10000;
    ch.r3d[0x558] = 0x20000;
    ch.r3d[0x55F] = 0xfffff;
    ch.r3d[0x559] = 0xfff;
    ch.cbind[0][0] = 0x40000;
    for (int mode = 0; mode < 4; mode++) {
        g_perf_pend_gain = mode;
        _Alignas(8) u32 a[10] = {0,1,2,3,4,5,6,7,8,9}, b[10] = {0};
        vk_pend_copy_header(mode, b + 1, a + 1);
        assert(!b[0] && !b[9] && !memcmp(a + 1, b + 1, 32));
        for (int rt = 0; rt < 2; rt++) {
            texture(mode, 0, rt);
            texture(mode, 0x10000, rt);
            texture(mode, 0x20000, rt);
            texture(mode, 0x31000, rt);
        }
        for (int shared = 0; shared < 2; shared++) {
            constant(mode, &g_out_pages, shared);
            constant(mode, &g_held_pages, shared);
        }
    }
    fast();
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "gain.c"
    exe = Path(tmp) / "gain.exe"
    source.write_text(host + cases)
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
