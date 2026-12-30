# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""SNX_ARCEUS_PERF_SAMPLE (PERF-24) and SNX_ARCEUS_PATCH_HASH through buffer.c's own buf_get, Vb and patches
(patch_own, patch_apply, patch_dirty, written_runs), copied out of the source as they are, run against small
stand-ins for the rest: guest memory, write tracking and GPU-side writes by page, the staging ring and an own buffer
whose bytes are what a draw reads (no Vulkan).

With the switch at 0 the sample is taken at every full check once an entry has been the same 63 times, and the
check without write tracking reads it. With the switch and write tracking no sample is taken. Tracking lost after a
skip, through buf_get or another caller of vk_written_since, sends the next check to the full hash, which samples
again. Contents A, B, A with tracking lost after B take the full check and draw A. At 256 KB or more, B patched in
place (patch_own, or patch_dirty after a GPU-side write) leaves e->hash as A's, so A afterwards is drawn as B: the
defect astra found (23:15). With PATCH_HASH the next full check takes a patched entry as changed, and the three
checks without write tracking pass it by.

Run: python3 tests/vulkan_sample.py [buffer.c] [compiler and flags], for example
    python3 tests/vulkan_sample.py src/nx/gpu/vk/buffer.c clang -std=gnu11 -O2 -fsanitize=address,undefined
"""
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
SRC = HERE.parent / "src"


def function(text, signature):
    """The definition starting at signature, through its closing brace"""
    start = text.index(signature)
    at = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += (text[at] == "{") - (text[at] == "}")
        at += 1
    return text[start:at] + "\n"


def between(text, first, last):
    start = text.index(first)
    return text[start:text.index(last, start) + len(last)] + "\n"


HEAD = r'''
#include "nx/gpu/vk/buf_fast.h"
#include "nx/gpu/vk/own_defer.h"
#include "nx/gpu/vk/uma_own.h"
#include "nx/gpu/vk/stage_hash_skip.h"
#include "nx/gpu/vk/ww_fast.h"
int g_perf_stage_hash_skip, g_perf_ww_fast;
static int advance_during_patch;
#include "nx/gpu/maxwell/write_subpage.h"
#include "nx/gpu/perf_times.h"
#include "nx/gpu/vk/perf_cpu_fast.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64;
int g_perf_buf_fast, g_perf_draw, g_perf_bind;
u64 g_perf_exact;
static int g_perf_input, g_perf_input_missed, rel_hit, writing, drains, walks, slots;
static u64 rel_gain;
static int vk_release_pages_hit(u64 a, u64 n) { return rel_hit; }
static u64 vk_release_gain_gen(void) { return rel_gain; }
static int vk_release_writing(void) { return writing; }
static void vk_release_need(u64 a, u64 n) { drains++; }
static int vk_buf_pending(u64 a, u64 n) { walks++; return rel_hit; }

PerfTimes g_perf;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint8_t u8;
typedef int VkBuffer;
typedef void* VmaAllocation;
typedef struct { u64 srcOffset, dstOffset, size; } VkBufferCopy;
#define VK_NULL_HANDLE 0
#define VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT 1
#define VK_PIPELINE_STAGE_2_COPY_BIT 2
#define VK_ACCESS_2_TRANSFER_WRITE_BIT 1
#define VK_ACCESS_2_MEMORY_READ_BIT 2
#define ST_NEW 1
#define ST_NOBUF 2
#define ST_SUBMIT 3
#define ST_DIRTY 4
#define ST_WRITTEN 5
#define ST_EPOCH 6
#define PB_INPUT 0
#define LEN_MAX (256u << 10)
int g_perf_times, g_perf_sample, g_patch_hash, g_perf_uma_own, g_perf_write_subpage;
static int g_perf_own_defer, uma, pass_open, fail_own, promotions, protected_promotions;
static int g_ww = 1; /* as buffer.c's: -1 not tried, 0 not available, 1 on */
static u32 g_vk_epoch = 100, g_wclock = 1, g_lose;
static u32 g_pagew[LEN_MAX >> 12];      /* the write clock each page was last written at */
static u64 g_gpu_gen, g_pageg[LEN_MAX >> 12]; /* GPU-side writes: their generation, and each page's */
static int g_perf_cpu_fast, owned, no_host, pending_write;
static u32 g_vb_map_gen = 1;
static u64 stage_frame = 5;
static u64 vk_frame_id(void) { return stage_frame; }
static u64 g_submit = 7, g_uploads, g_upload_bytes;
static unsigned g_stage_fail; /* the next this many vk_stage_upload calls fail */
static u8 g_guest[LEN_MAX], g_stage[LEN_MAX], g_own[LEN_MAX];
static u8* g_mem = g_guest;
static unsigned g_samples, g_hashes, g_patches, g_full;
#define GVA 0x10000ull
'''

STUBS = r'''
static Vb g_vb[2];
static struct { u32 idx; } g_vbi_one[1], *g_vbi = g_vbi_one;
static u64 plat_ns(void) { return 0; }
static int own_why(int why) { return why; }
static u32 vb_slot(u64 gva, u32 len) { slots++; return (void)gva, (void)len, 0; }
static u32 vb_new(u64 start, u32 len) {
    memset(&g_vb[1], 0, sizeof g_vb[1]);
    g_vb[1].start = start, g_vb[1].len = len;
    g_vbi[0].idx = 1;
    return 1;
}
static int g_perf_pend_gain, shared_page, probes;
static u64 compute_adds, gfx_adds, gfx_gain;
static u64 vk_compute_adds(void) { return compute_adds; }
static u64 vk_buf_adds(void) { return gfx_adds; }
static u64 vk_buf_gain_gen(void) { return gfx_gain; }
static int vk_buf_pending_pages_hit(u64 a, u64 n) { assert(a == GVA && n); return shared_page; }
PENDING_HELPERS
static int gfx_gpu_src(u64 a, u64 n, VkBuffer* b, u64* o, int w, u64 al, int k) {
    probes++;
    return (void)a, (void)n, (void)b, (void)o, (void)w, (void)al, (void)k, 0;
}
static int gfx_composed(u64 a, u64 n, VkBuffer* b, u64* o) { return (void)a, (void)n, (void)b, (void)o, assert(0), 0; }
static int vk_compute_gpu_src(u64 a, u64 n, VkBuffer* b, u64* o) { return (void)a, (void)n, (void)b, (void)o, 0; }
static void vk_compute_mem_need(u64 a, u64 n) { (void)a, (void)n; }
static int g_cs_any;
static u64 vk_submit_number(void) { return g_submit; }
static int gpu_mem_dirty_since(u64 gw, u64 a, u64 n) {
    if (pending_write) return 1;
    for (u64 pg = (a - GVA) >> 12; pg <= (a - GVA + n - 1) >> 12; pg++)
        if (g_pageg[pg] > gw) return 1;
    return 0;
}
static u64 gpu_mem_generation(void) { return g_gpu_gen; }
static const u8* entry_host(Vb* e, u64 gva, u64 len) { e->host_gen = g_vb_map_gen; return (void)len, no_host ? NULL : g_guest + (gva - GVA); }
/* write tracking: a write the test made after since, or -1 once tracking is lost, as vk_written_since gives it */
static int vk_written_since(const u8* host, u64 len, u32 since) {
    if (!g_ww) return -1;
    if (g_lose) {
        g_ww = 0; /* as its failure paths do */
        return -1;
    }
    for (u64 pg = (u64)(host - g_mem) >> 12; pg <= (u64)(host - g_mem + len - 1) >> 12; pg++)
        if (g_pagew[pg] > since) return 1;
    return 0;
}
static int page_written(u64 pg, u32 since) { return g_pagew[pg] > since; }
static int written_since_gva(u64 gva, u64 len, u32 since) {
    assert(no_host);
    return vk_written_since(g_guest + (gva - GVA), len, since);
}
static u32 vk_ww_now(void) { return g_wclock; }
/* a patch's copy from staging into the own buffer */
static int vk_cmd(void) { return 1; }
static void rec_CmdCopyBuffer(int cb, VkBuffer src, VkBuffer dst, u32 n, const VkBufferCopy* r) {
    (void)cb, (void)src;
    assert(dst == 77);
    for (u32 k = 0; k < n; k++) memcpy(g_own + r[k].dstOffset, g_stage + r[k].srcOffset, r[k].size);
    if (advance_during_patch) ++g_wclock;
    g_patches++;
}
static void copy_barrier(int a, int b, int c, int d) { (void)a, (void)b, (void)c, (void)d; }
static int vk_render_is_open(void) { return pass_open; }
static int vk_is_uma(void) { return uma; }
static void vk_render_end(void) {}
static void vk_perf_copy(int k) { (void)k; }
static void vk_perf_copy_bytes(u64 n) { (void)n; }
static u64 g_copy_owned;
static void own_note(int what, int why, u64 gva, u64 len, const u64* ns) {
    (void)what, (void)why, (void)gva, (void)len, (void)ns;
}
static void vk_perf_steps(int what, const u64* st, const u8* ran) { (void)what, (void)st, (void)ran; }
static void vk_perf_quiet(u64 ns) { (void)ns; }
static void vk_perf_sample_skip(void) {}
PerfCopies g_perf_cp;
static void landed_note(int made, u64 gva, u64 len, u64 ns, u64 ends, int slot) {
    (void)made, (void)gva, (void)len, (void)ns, (void)ends, (void)slot;
}
static void vk_perf_gsame(int real, int q, unsigned k) { (void)real, (void)q, (void)k; }
static void vk_perf_cleared(unsigned c) { (void)c; }
static void vk_perf_csame(int a, int b, u64 c, u64 d) { (void)a, (void)b, (void)c, (void)d; }
static void vk_perf_probe(u64 ns) { (void)ns; }
static int gpu_mem_written_ask(u64 s, int r, u64 a, u64 n, int* o, unsigned* k) {
    return (void)s, (void)r, (void)a, (void)n, *o = 0, *k = 0, 0;
}
static u64 written_pages_note(u64 a, u64 n, u32 s) { return (void)a, (void)n, (void)s, 0; }
static u64 perf_step(u64* st, u8* ran, int k, u64 since) { return (void)st, (void)ran, (void)k, since; }
static int copy_stats_on(void) { return 0; }
static u64 g_copy_stage;
static void stage_note(int why, int changed, u64 gva, u64 len) { (void)why, (void)changed, (void)gva, (void)len; }
static int range_owned(u64 a, u64 n) { return (void)a, (void)n, owned; }
static void vk_guest_read(u64 a, u64 n, u8* out, VkBuffer b, u64 off) {
    assert(owned && b == 50 && !off);
    memcpy(out, g_guest + (a - GVA), n);
}
static const u8* guest_bytes(u64 gva, u64 len) { return (void)len, g_guest + (gva - GVA); }
static u64 vk_stage_align(void) { return 4; }
static u8* vk_stage_upload(u64 len, u64 al, VkBuffer* sb, u64* so) {
    (void)al;
    if (g_stage_fail) return g_stage_fail--, NULL;
    g_uploads++, g_upload_bytes += len;
    return *sb = 50, *so = 0, g_stage;
}
static u64 fnv(const u8* p, u64 n) {
    u64 h = 1469598103934665603ull;
    for (u64 k = 0; k < n; k++) h = (h ^ p[k]) * 1099511628211ull;
    return h;
}
static u64 vk_hash(const void* p, u64 n) { return g_hashes++, fnv(p, n); }
static int write_during_copy;
static u64 vk_hash_copy(void* d, const void* s, u64 n) {
    memcpy(d, s, n);
    const u64 hash = vk_hash(s, n);
    if (write_during_copy) {
        write_during_copy = 0;
        g_guest[0] = 9;
        g_pageg[0] = ++g_gpu_gen;
    }
    return hash;
}
static void readwatch_gpu_bracket(u64 gva, u64 len, int end) { (void)gva, (void)len, (void)end; }
/* 64 pieces of the range, as cmd.c samples it */
static u64 vk_sample_hash(u64 gva, u64 len) {
    const u8* p = g_guest + (gva - GVA);
    u64 h = fnv(p, 64) ^ fnv(p + len - 64, 64), step = (len - 32) / 62;
    for (int k = 0; k < 62; k++) h = h * 31 + fnv(p + k * step, 32);
    return g_samples++, h;
}
static void drop_own(u32 i) { own_pagehash_free(&g_vb[i]); g_vb[i].own = 0, g_vb[i].buf = 0; }
/* the staged bytes become the entry's own buffer */
static int make_own(u32 i, VkBuffer sb, u64 so, const u8* staged, int no_pass_split) {
    promotions++;
    protected_promotions += no_pass_split;
    if (fail_own) return 0;
    (void)sb, (void)so, (void)staged;
    memcpy(g_own, g_stage, g_vb[i].len);
    g_vb[i].own = 1, g_vb[i].buf = 77, g_vb[i].off = 0;
    return 1;
}
static void use(u32 i, VkBuffer* buf, u64* off) { *buf = g_vb[i].buf, *off = g_vb[i].off; }
'''

TESTS = r'''
/* one submit later, one read of the range; the bytes the draw reads */
static const u8* draw(u64 len, u32 gap) {
    VkBuffer b = 0;
    u64 off = 0;
    g_vk_epoch += gap;
    g_submit++;
    const unsigned hashes = g_hashes;
    assert(buf_get(GVA, len, &b, &off, 0, 4));
    g_full += g_hashes != hashes;
    assert(b == 77 || b == 50);
    return b == 77 ? g_own : g_stage;
}
static void touch(u64 at, u64 len) {
    ++g_wclock;
    for (u64 pg = at >> 12; pg <= (at + len - 1) >> 12; pg++) g_pagew[pg] = g_wclock;
}
static void fill(u64 len, u8 v) {
    memset(g_guest, v, len);
    g_guest[len / 3] = (u8)(v + 1); /* not all one byte */
    touch(0, len);
}
static void reset(int sample, int ww) {
    memset(g_vb, 0, sizeof g_vb);
    g_vbi[0].idx = 0;
    g_perf_sample = sample, g_ww = ww, g_lose = 0, g_stage_fail = 0;
    g_samples = g_hashes = g_patches = g_full = 0;
}
/* an entry the same for n full checks: each draw after a rewrite of the same bytes (a written check finding them) */
static void settle(u64 len, u8 v, unsigned n) {
    fill(len, v);
    for (unsigned k = 0; k < n; k++) {
        touch(0, len);
        assert(!memcmp(draw(len, 1), g_guest, len));
    }
}
static void staged_reuse(void) {
    for (int mode = 0; mode <= 3; mode++) {
        g_perf_cpu_fast = mode;
        for (int scenario = 0; scenario < 14; scenario++) {
            reset(0, 1);
            fill(64, 1);
            write_during_copy = scenario == 13;
            assert(draw(64, 1) == g_stage);
            u64 uploads = g_uploads;
            switch (scenario) {
            case 0: break; /* unchanged */
            case 1: fill(64, 2); break;
            case 2: g_guest[0] = 3; g_pageg[0] = ++g_gpu_gen; break;
            case 3: pending_write = 1; break;
            case 4: stage_frame++; break;
            case 5: g_lose = 1; break;
            case 6: g_vb[1].owned_stage = 1; break;
            case 7: owned = 1; break;
            case 8: no_host = 1; break;
            case 9: no_host = 1; fill(64, 4); break;
            case 10: g_ww = 0; break;
            case 11: g_vb_map_gen++; g_guest[0] = 5; break;
            case 12: g_vb[1].buf = 0; break;
            }
            const u8* bytes = draw(64, 0); /* another submit, even with the same epoch */
            if (owned) assert(bytes == g_stage && g_vb[1].owned_stage && g_uploads == uploads + 1);
            else {
                int reuse = (mode & 1) && (scenario == 0 || scenario == 8);
                assert(g_uploads == uploads + !reuse && !memcmp(bytes, g_guest, 64));
                assert(g_vb[1].frame == g_submit);
            }
            owned = no_host = pending_write = 0;
        }
    }
    reset(0, 1);
    draw(64, 1);
    u64 uploads = g_uploads, off = 0;
    VkBuffer b;
    g_submit++;
    g_vk_epoch++;
    assert(buf_get(GVA, 64, &b, &off, 1, 4));
    assert(g_uploads == uploads && g_vb[1].strict_epoch == g_vk_epoch && g_vb[1].epoch == g_vk_epoch);
    g_perf_cpu_fast = 0;
}
static void pending_reuse(void) {
    for (int mode = 0; mode < 4; mode++) {
        g_perf_pend_gain = mode;
        reset(0, 1);
        owned = 1;
        shared_page = 0;
        gfx_gain++;
        gfx_adds++;
        draw(64, 1);
        assert(g_vb[1].owned_stage && g_vb[1].gfx.adds == gfx_adds);
        if (mode & 1) assert(g_vb[1].gfx.disjoint && g_vb[1].gfx.gain_gen == gfx_gain);
        owned = 0;
        reset(0, 1);
        probes = shared_page = 0;
        fill(64, 1);
        draw(64, 1);
        assert(probes == 1);
        gfx_adds++;
        draw(64, 1);
        assert(probes == (mode & 1 ? 1 : 2));
        int before = probes;
        shared_page = 1;
        gfx_gain++;
        gfx_adds++;
        draw(64, 1);
        assert(probes == before + 1);
        gfx_adds++;
        draw(64, 1);
        assert(probes == before + 2); /* a second pending output on a shared page */
        shared_page = 0;
        compute_adds++;
        draw(64, 1);
        assert(probes == before + 3);
        gfx_gain++; /* a remap, without a new result */
        draw(64, 1);
        assert(probes == before + 3 + (mode & 1));
    }
    g_perf_pend_gain = 0;
}
static void inpass_promotion(void) {
    const Vb* e = &g_vb[1];
    pass_open = 1;
    g_perf_own_defer = 3;
    for (int mode = 0; mode <= 2; mode++) {
        for (uma = 0; uma <= 1; uma++) {
            reset(0, 0);
            g_perf_uma_own = mode;
            promotions = protected_promotions = 0;
            fail_own = 1;
            settle(4096, 3, 65);
            assert(!e->own && e->stable == 64 && g_samples == (mode == 2 ? 0 : 2));
            assert(promotions == (mode == 2 && uma ? 63 : 0) && protected_promotions == promotions);
            fail_own = 0;
            if (mode == 2 && uma) {
                assert(draw(4096, 9) == g_own && e->stable == 65 && e->own);
                assert(g_samples == 1 && e->schk == g_vk_epoch && !e->sskip && protected_promotions == 64);
                const unsigned full = g_full;
                assert(draw(4096, 5) == g_own && g_samples == 2 && g_full == full);
                reset(0, 0);
                settle(64, 3, 8);
                assert(!e->own && e->stable == 7);
                assert(draw(64, 1) == g_own && protected_promotions == 65);
                reset(0, 1);
                settle(4096, 3, 65);
                assert(e->own && e->stable == 64 && g_samples == 2);
            }
        }
    }
    pass_open = uma = g_perf_uma_own = g_perf_own_defer = 0;
}
static void sample_reuse(void) {
    const Vb* e = &g_vb[1];
    for (int mode = 0; mode <= 2; mode++) {
        g_perf_write_subpage = mode;
        reset(0, 1);
        settle(4096, 3, 70);
        assert(e->own && e->stable == 69 && e->shash_ok && e->schk == g_vk_epoch);
        assert(g_samples == (mode == 2 ? 1 : 7));
    }
    const u64 old = e->shash;
    fill(4096, 4);
    (void)draw(4096, 1);
    assert(!e->shash_ok && !e->stable);
    settle(4096, 4, 63);
    assert(e->shash_ok && e->shash != old && g_samples == 2);
    g_perf_sample = 1;
    settle(4096, 4, 1);
    assert(!e->shash_ok && e->sskip && g_samples == 2);
    g_perf_sample = 0;
    settle(4096, 4, 1);
    assert(e->shash_ok && !e->sskip && g_samples == 3 && e->schk == g_vk_epoch);

    /* Force full checks up to the sample threshold, then patch identical bytes via either writer.
       Even without PATCH_HASH the next full check has to rebuild the sample. */
    for (int gpu = 0; gpu <= 1; gpu++) {
        reset(0, 1);
        fill(LEN_MAX, 3);
        (void)draw(LEN_MAX, 1);
        for (int k = 0; k < 64; k++) {
            touch(0, 4096);
            g_stage_fail = 1;
            (void)draw(LEN_MAX, 1);
        }
        assert(e->shash_ok && g_samples == 1);
        if (gpu) g_pageg[0] = ++g_gpu_gen;
        else touch(0, 1);
        (void)draw(LEN_MAX, 1);
        assert(g_patches == 1 && !e->shash_ok && !e->patched);
        touch(0, 4096);
        g_stage_fail = 1;
        (void)draw(LEN_MAX, 1);
        assert(e->shash_ok && g_samples == 2 && e->schk == g_vk_epoch);
    }
    g_perf_write_subpage = 0;
}
static void stage_hash_skip(void) {
    for (int mode = 0; mode <= 1; ++mode) {
        reset(0, 1);
        g_perf_stage_hash_skip = mode;
        for (int i = 0; i < 19; ++i) {
            fill(64, i == 18 ? 2 : i);
            assert(!memcmp(draw(64, 1), g_guest, 64));
            assert(g_hashes == (unsigned)(mode && i >= 3 ? 3 + (i == 18) : i + 1));
        }
        assert(!mode || (!g_vb[1].churn && g_vb[1].stable == 1));
    }
    g_perf_stage_hash_skip = 0;
}
static void clean_baseline(void) {
    g_perf_cpu_fast = 1;
    for (int mode = 0; mode <= 3; ++mode) {
        g_perf_ww_fast = mode;
        for (int own = 0; own <= 1; ++own) {
            u64 len = own ? LEN_MAX : 64;
            for (int split = 0; split <= 1; ++split) {
                reset(0, 1);
                fill(len, 1);
                assert(draw(len, 1) == (own ? g_own : g_stage));
                u32 before = g_vb[1].wseen;
                ++g_wclock; /* unrelated page */
                no_host = split;
                u64 uploads = g_uploads;
                assert(!memcmp(draw(len, 1), g_guest, len) && uploads == g_uploads);
                assert(g_vb[1].wseen == ((mode & 2) && !split ? g_wclock : before));
                no_host = 0;
                fill(len, 2);
                before = g_wclock;
                advance_during_patch = own;
                assert(!memcmp(draw(len, 1), g_guest, len));
                assert(g_vb[1].wseen == before); /* a patch keeps its pre-copy baseline */
                advance_during_patch = 0;
            }
        }
    }
    reset(0, 1);
    fill(LEN_MAX, 3);
    assert(draw(LEN_MAX, 1) == g_own);
    u32 before = g_vb[1].wseen;
    g_ww = -1; /* a clean result without native write tracking */
    ++g_wclock;
    assert(draw(LEN_MAX, 1) == g_own && g_vb[1].wseen == before);
    g_perf_ww_fast = g_perf_cpu_fast = 0;
}
static void fast_inputs(void) {
    const u64 len = 16384;
    reset(0, 1);
    g_perf_buf_fast = 7;
    settle(len, 9, 5);
    Vb* e = &g_vb[1];
    assert(e->own && e->page_hash && e->page_hash_n == 4);
    unsigned hashes = g_hashes;
    touch(4096, 1);
    assert(draw(len, 1) == g_own && g_hashes == hashes + 1 && e->wseen == g_wclock);
    VkBuffer b;
    int used;
    u64 off;
    slots = drains = walks = 0;
    shared_page = 1;
    assert(vk_buf_get_input_exact(GVA, len, 4096, 4, &b, &off, &used));
    assert(!used && !walks && slots == 1 && !drains);
    writing = 1;
    draw(len, 1);
    assert(drains == 1);
    writing = 0;
    rel_gain++;
    draw(len, 1);
    assert(drains == 2);
    g_vb_map_gen++;
    touch(0, 1);
    draw(len, 1);
    assert(drains == 3 && e->page_hash_gen == g_vb_map_gen);
    g_guest[8193] ^= 1;
    touch(8193, 1);
    assert(!memcmp(draw(len, 1), g_guest, len) && !e->page_hash && !e->own);
    gfx_adds++;
    rel_hit = 1;
    g_vbi[0].idx = 0;
    assert(vk_buf_get_input_exact(GVA, len, 4096, 4, &b, &off, &used));
    assert(used && walks == 1 && e->len == 4096);
    rel_hit = shared_page = g_perf_buf_fast = 0;
}
int main(void) {
    clean_baseline();
    fast_inputs();
    stage_hash_skip();
    sample_reuse();
    inpass_promotion();
    pending_reuse();
    staged_reuse();
    const Vb* e = &g_vb[1];
    /* at 0, write tracking on: the first check makes the entry, 62 more bring it to 63, and from there every full
       check takes the sample (today's sequence) */
    reset(0, 1);
    settle(16u << 10, 3, 100);
    assert(g_full == 100 && e->stable == 99 && g_samples == 100 - 63 && !e->sskip);
    /* at 0, no write tracking: the same sequence of samples, then the check without tracking reads it at 64 and on */
    reset(0, 0);
    fill(16u << 10, 3);
    for (unsigned k = 0; k < 65; k++) (void)draw(16u << 10, 9);
    assert(e->stable == 64 && g_samples == 2 && !e->sskip && g_full == 65);
    const unsigned full = g_full, samples = g_samples;
    for (unsigned k = 0; k < 8; k++) assert(!memcmp(draw(16u << 10, 5), g_guest, 16u << 10)); /* 40 < 64 epochs */
    assert(g_full == full && g_samples == samples + 8); /* each read the sample, none hashed the range */
    /* the switch and write tracking: no sample at any full check, the flag set */
    reset(1, 1);
    settle(16u << 10, 3, 100);
    assert(g_full == 100 && e->stable == 99 && g_samples == 0 && e->sskip);
    /* the switch with tracking not tried yet (g_ww -1, kept so by this stand-in): the sample is taken, as without it */
    reset(1, -1);
    settle(16u << 10, 3, 100);
    assert(g_samples == 100 - 63 && !e->sskip);
    reset(1, 1);
    settle(16u << 10, 3, 100);
    /* tracking lost after a skip, through another caller of vk_written_since: the next check is a full one (the flag
       keeps it from the sample shortcut), samples again and clears the flag; the one after reads that sample */
    g_lose = 1;
    (void)vk_written_since(g_guest, 64, 0);
    assert(!g_ww);
    unsigned f = g_full;
    assert(!memcmp(draw(16u << 10, 9), g_guest, 16u << 10));
    assert(g_full == f + 1 && g_samples == 1 && !e->sskip);
    assert(!memcmp(draw(16u << 10, 9), g_guest, 16u << 10) && g_full == f + 1 && g_samples == 2);
    /* the same, tracking lost inside buf_get's own written check */
    reset(1, 1);
    settle(16u << 10, 3, 100);
    g_lose = 1;
    f = g_full;
    assert(!memcmp(draw(16u << 10, 9), g_guest, 16u << 10) && g_full == f + 1 && !e->sskip && !g_ww);
    /* A, B, A below 256 KB: A sampled (the switch off then), B with tracking on and the switch set (samples skipped),
       tracking lost, A again: the old sample of A matches, so only the flag sends it to the full check. A is drawn */
    reset(0, 1);
    settle(64u << 10, 0xa0, 70);
    g_perf_sample = 1;
    settle(64u << 10, 0xb0, 70);
    assert(e->sskip && e->stable >= 64);
    g_lose = 1;
    (void)vk_written_since(g_guest, 64, 0);
    fill(64u << 10, 0xa0);
    f = g_full;
    const u8* drawn = draw(64u << 10, 9);
    assert(g_full == f + 1 && !memcmp(drawn, g_guest, 64u << 10));
    /* A, B, A at 256 KB: B lands by patch_own, which leaves e->hash as A's. Tracking lost, A again: the full check
       finds A's hash, keeps the own buffer and draws B. The defect astra found, today and with PERF-24: recorded as it
       is, until PATCH-HASH */
    for (int sample = 0; sample < 2; sample++) {
        reset(sample, 1);
        settle(256u << 10, 0xa0, 70);
        fill(256u << 10, 0xb0);
        const unsigned patches = g_patches;
        assert(!memcmp(draw(256u << 10, 1), g_guest, 256u << 10) && g_patches == patches + 1);
        g_lose = 1;
        (void)vk_written_since(g_guest, 64, 0);
        fill(256u << 10, 0xa0);
        f = g_full;
        drawn = draw(256u << 10, 9);
        assert(g_full == f + 1 && drawn[0] == 0xb0); /* KNOWN DEFECT: the guest holds A */
    }
    /* PATCH-HASH (research 22:48, astra 23:35): each case unset as today (B drawn), then set (A drawn) */
    const u64 big = 256u << 10;
    for (int set = 0; set < 2; set++) {
        /* (a) the full check: B patched in by patch_own, tracking lost, A again */
        reset(0, 1);
        g_patch_hash = set;
        settle(big, 0xa0, 70);
        assert(e->stable < 16); /* every check of it was a patch: no shortcut without tracking can take it */
        fill(big, 0xb0);
        assert(!memcmp(draw(big, 1), g_guest, big) && e->patched == set);
        g_lose = 1;
        (void)vk_written_since(g_guest, 64, 0);
        fill(big, 0xa0);
        f = g_full;
        drawn = draw(big, 9);
        assert(g_full == f + 1 && drawn[0] == (set ? 0xa0 : 0xb0) && !e->patched);
        /* (b) the checks without tracking: an entry the same 70 full checks (each patch failing on staging, so the
           check runs) with A sampled, B patched in, tracking lost, A again. At 2 submits after the full check the
           first shortcut, at 10 the sampled one (PERF_SAMPLE 0), and with PERF_SAMPLE 1 the full check */
        for (int sample = 0; sample < 2; sample++)
            for (int gap = 0; gap < 2; gap++) {
                reset(sample, 1);
                g_patch_hash = set;
                fill(big, 0xa0);
                (void)draw(big, 1);
                for (unsigned k = 0; k < 70; k++) {
                    touch(0, 4096);
                    g_stage_fail = 1;
                    (void)draw(big, 1);
                }
                assert(e->stable >= 64 && e->own && !e->patched && e->sskip == sample);
                g_guest[100] = 0xb0;
                touch(100, 1);
                const unsigned patches = g_patches;
                assert(draw(big, 1)[100] == 0xb0 && g_patches == patches + 1 && e->patched == set);
                g_lose = 1;
                (void)vk_written_since(g_guest, 64, 0);
                g_guest[100] = 0xa0;
                f = g_full;
                drawn = draw(big, gap ? 8 : 1);
                assert(drawn[100] == (set ? 0xa0 : 0xb0));
                assert(g_full == f + (set || (sample == 1 && gap))); /* unset: a shortcut, or the full check */
            }
        /* (c) patch_dirty: a GPU-side write of B patched in, then A written back by the GPU with the next patch's
           staging failing: the full check after it */
        reset(0, 1);
        g_patch_hash = set;
        settle(big, 0xa0, 3);
        g_guest[5000] = 0xb0;
        g_pageg[1] = ++g_gpu_gen;
        const unsigned patches = g_patches;
        assert(draw(big, 1)[5000] == 0xb0 && g_patches == patches + 1 && e->patched == set);
        g_guest[5000] = 0xa0;
        g_pageg[1] = ++g_gpu_gen;
        g_stage_fail = 1;
        f = g_full;
        const u64 uploads = g_uploads, bytes = g_upload_bytes;
        drawn = draw(big, 1);
        assert(g_full == f + 1 && drawn[5000] == (set ? 0xa0 : 0xb0) && !e->patched);
        /* (e) the recopy is one upload of the range, and the next check under tracking takes the early return */
        assert(g_uploads == uploads + set && g_upload_bytes == bytes + (set ? big : 0));
        f = g_full;
        assert(!memcmp(draw(big, 1), set ? g_guest : g_own, big) && g_full == f);
    }
    /* (d) straight on the patches: one that fails on staging does not mark, one with no written page copies nothing and
       does not mark either (it returns 1), one that copies a run marks */
    reset(0, 1);
    g_patch_hash = 1;
    settle(big, 0xa0, 3); /* its patches marked it */
    g_vb[1].patched = 0;
    touch(8192, 16);
    g_stage_fail = 1;
    assert(!patch_own(1, g_guest, e->wseen) && !e->patched);
    const u32 now = g_wclock;
    assert(patch_own(1, g_guest, now) && !e->patched);
    assert(patch_own(1, g_guest, e->wseen) && e->patched);
    g_vb[1].patched = 0;
    assert(patch_dirty(1, GVA, g_guest, gpu_mem_generation(), now) && !e->patched); /* nothing GPU- or CPU-written */
    /* the switch unset never writes the mark */
    g_patch_hash = 0;
    assert(patch_own(1, g_guest, e->wseen) && !e->patched);
    printf("vulkan_sample: all checks passed\n");
    return 0;
}
'''


def main():
    args = sys.argv[1:]
    path = pathlib.Path(args.pop(0)) if args and args[0].endswith(".c") else SRC / "nx/gpu/vk/buffer.c"
    cc = args or ["cc", "-std=gnu11", "-O1"]
    text = path.read_text()
    vb = between(text, "typedef struct {\n    u64 start, len, hash, shash;", "} Vb;")
    patches = text[text.index("#define PATCH_MIN"):text.index("/* An own buffer is device memory")]
    runs = function(text, "static void written_runs(")
    vk = (SRC / "nx/gpu/vk/vk.h").read_text()
    stamp = between(vk, "typedef struct {\n    u64 adds, gain_gen;", "} VkBufPending;")
    helpers = function(vk, "static inline int vk_buf_pending_valid(")
    helpers += function(vk, "static inline void vk_buf_pending_stamp(")
    body = HEAD + stamp + vb + function(text, "static void own_pagehash_free(") + STUBS.replace("PENDING_HELPERS", helpers) + runs + patches
    body += function(text, "static int buf_get_owned(")
    for sig in ("static void own_pagehash_seed(", "static int own_pagehash_same(", "static u32 buf_index(",
                "static int buf_get_slot(", "static int buf_get(u64 gva, u64 len", "static int buf_input(",
                "int vk_buf_get_input_exact("):
        body += function(text, sig)
    body += TESTS
    with tempfile.TemporaryDirectory() as d:
        c = pathlib.Path(d) / "sample.c"
        c.write_text(body)
        exe = pathlib.Path(d) / "sample"
        subprocess.run(cc + ["-Wall", "-Wno-unused-function", "-I", str(SRC), str(c), "-o", str(exe)], check=True)
        sys.exit(subprocess.run([str(exe)]).returncode)


if __name__ == "__main__":
    main()
