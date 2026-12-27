# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the actual result-page walk and cache against remappable guest pages."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
buffer = (src / "nx/gpu/vk/buffer.c").read_text()
main = (src / "nx/runtime/main.c").read_text()
start = main.index("static const char* default_perf_env(")
helper = main[start:main.index("\n}", start) + 2]
parse = main[main.index("        int copyable_bad;"):main.index("\n", main.index("        if (copyable_bad)"))]


def function(signature):
    start = buffer.index(signature)
    return buffer[start:buffer.index("\n}", start) + 2]


code = r'''
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "nx/gpu/vk/copyable_fast.h"
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
typedef struct {
    u64 addr, size, frame_id, *vmap, *pages, copyable_gw;
    u32 npages, map_gen, wseen, copyable_wseen, copyable_epoch, copyable_present;
    u8 *initial, *org, dup_pages, copyable_valid;
} GfxOut;
typedef struct { const GfxOut* o; u64 gva; int ok; } Copyable;
typedef struct { const GfxOut* e; GfxOut* o; } Rebase;
static int g_perf_copyable_fast, split, watched, searches, maps, checks, bracket, comparisons;
static u64 gpu = 1, frame = 1, pages[64] = {1,2,3};
static u32 g_vk_present, test_epoch, stamp, gen = 1;
static u8 bytes[12288], org[12288];
static int dirty, probes, pending_write;
static int vk_ww_current(void) { return watched >= 0 && stamp != UINT32_MAX && !pending_write; }
static int gpu_mem_dirty_since(u64 since, u64 a, u64 n) {
    assert(since < gpu && a == 0 && n == sizeof bytes);
    probes++;
    return dirty;
}
#define vk_frame_id() frame
#define vk_buf_map_gen() gen
#define vk_ww_epoch() test_epoch
#define vk_ww_now() stamp
#define gpu_mem_generation() gpu
static const char* env_value;
#define getenv(name) (assert(!strcmp(name,"SNX_ARCEUS_PERF_COPYABLE_FAST")), env_value)
static int warnings;
#define WARN(...) (++warnings)
#define bsearch(...) (searches++, bsearch(__VA_ARGS__))
static u64 gmmu_translate(u64 a) { return pages[a / 4096] << 12; }
static u64* range_map(u64 a, u64 n, u64* local) {
    maps++;
    for (u64 i = a / 4096; i <= (a+n-1) / 4096; i++) local[i-a/4096] = pages[i];
    return local;
}
static u8* gmem_host(u64 a, u64 n) { return split && n > 4096 ? NULL : bytes + a; }
static int vk_written_since(const u8* p, u64 n, u32 since) {
    assert(p && n && !since);
    checks++;
    if (pending_write) {
        pending_write = 0;
        stamp++;
        watched = 1;
    }
    return watched;
}
static void readwatch_gpu_bracket(u64 a, u64 n, int end) {
    assert(a+n <= sizeof bytes && bracket == end);
    bracket = !end;
}
static u8* gmem_ptr_untracked(u64 a, u64 n) {
    assert(bracket && a+n <= sizeof bytes);
    comparisons++;
    return bytes+a;
}
static void rebase_span(void* u, u64 a, u64 b, u64 n) {
    Rebase* r = u;
    memcpy(r->o->org+a, r->e->org+b, n);
}
''' + function("static int page_cmp(const void* a, const void* b) {") + function("static void out_map(")
code += buffer[buffer.index("typedef void (*SpanFn)"):buffer.index("static void out_spans(")]
code += buffer[buffer.index("typedef struct {\n    u64 page[16];"):buffer.index("static void range_pages(")]
for sig in ["static void range_pages(", "static int backing_overlap(", "static void any_span(",
            "static void out_spans(", "static int out_meets(", "static int out_meets_known_overlap(",
            "static void copyable_seed(", "static void out_rebase(", "static void copyable_span(",
            "static int copyable_contiguous(", "static int out_still_copyable("]:
    code += "\n" + function(sig)

code += r'''
static u64 offsets[3], count;
static void collect(void* user, u64 at, u64 from, u64 n) {
    assert(!user && !at && n == 16 && count < 3);
    offsets[count++] = from;
}
static int check(GfxOut* o, u64 a, u64 n) {
    u64 tmp[16], *map = NULL;
    int ok = out_still_copyable(o, a, n, &map, tmp);
    assert(!bracket);
    return ok;
}
static void seed(GfxOut* o, int pending, int owned, int during_copy) {
    /* Simulate an unrelated landing in vk_stage_output after gfx_out_new recorded o->wseen. */
    stamp++;
    gpu++;
CAPTURE
    memcpy(o->org, bytes + o->addr, o->size);
    if (during_copy) stamp++, gpu++, test_epoch++;
    out_map(o, o->addr);
    o->frame_id = vk_frame_id();
SEED
}

static void range_checks(void) {
    u64 vmap[3], sorted[3];
    GfxOut o = {.size=sizeof bytes, .npages=3, .org=org, .pages=sorted, .vmap=vmap};
    pages[0] = 1; pages[1] = 2; pages[2] = 3;
    watched = 1;
    for (int mode = 0; mode < 8; mode++) {
        g_perf_copyable_fast = mode;
        seed(&o, 0, 0, 0);
        assert(o.copyable_valid == (mode == 5 || mode == 7));
    }
    g_perf_copyable_fast = 5;
    comparisons = searches = 0;
    seed(&o, 0, 0, 0);
    assert(o.copyable_valid && !o.wseen && o.copyable_wseen == stamp && o.copyable_gw == gpu);
    assert(check(&o, 1, 16) && !comparisons);
    gpu += 1ull << 32;
    assert(check(&o, 1, 16) && !comparisons && o.copyable_gw == gpu && probes == 1);
    assert(check(&o, 1, 16) && probes == 1);
    gpu++;
    dirty = 1;
    bytes[100] = 1;
    assert(check(&o, 1, 16) && comparisons == 1 && !o.copyable_valid && probes == 2);
    assert(!check(&o, 100, 1) && !o.copyable_valid);
    bytes[100] = 0;
    comparisons = 0;
    seed(&o, 0, 0, 0);
    gpu++;
    assert(check(&o, 1, 16) && comparisons == 1 && o.copyable_valid);
    dirty = 0;
    seed(&o, 0, 0, 0);
    stamp++;
    assert(check(&o, 1, 16) && comparisons == 2);
    seed(&o, 0, 0, 1);
    assert(o.copyable_epoch + 1 == test_epoch);
    assert(o.copyable_gw + 1 == gpu && o.copyable_wseen + 1 == stamp);
    assert(check(&o, 1, 16) && comparisons == 3);
    out_map(&o, 0);
    assert(!o.copyable_valid && check(&o, 1, 16) && comparisons == 4);
    u8 other[16] = {0};
    GfxOut e = {.size=16, .npages=1, .org=other, .pages=sorted, .vmap=vmap};
    out_rebase(&e, &o);
    assert(!o.copyable_valid && check(&o, 1, 16) && comparisons == 5);
    seed(&o, 2, 0, 0); assert(!o.copyable_valid);
    seed(&o, 0, 1, 0); assert(!o.copyable_valid);
    o.initial = bytes;
    seed(&o, 0, 0, 0); assert(!o.copyable_valid);
    o.initial = NULL;
    split = 1;
    seed(&o, 0, 0, 0); assert(!o.copyable_valid);
    split = 0;
    pages[2] = 1;
    seed(&o, 0, 0, 0); assert(o.dup_pages && !o.copyable_valid);
    o.npages = 1;
    o.size = 16;
    pages[0] = 0;
    seed(&o, 0, 0, 0); assert(!o.copyable_valid);
    pages[0] = 1;
    seed(&o, 0, 0, 0); assert(o.copyable_valid && !searches);
}

typedef struct { u64 at, from, n; } Span;
typedef struct { unsigned count; Span spans[64]; } Runs;
static void record(void* user, u64 at, u64 from, u64 n) {
    Runs* r = user;
    assert(r->count < 64);
    r->spans[r->count++] = (Span){at, from, n};
}

static void parity(u32 n, int duplicate, int unmapped, int same_va, int shared, u64 offset) {
    u64 vmap[20], sorted[20], query[20], local[16];
    GfxOut o = {.addr=64, .size=(n-1)*4096+64, .npages=n, .pages=sorted, .vmap=vmap};
    for (u32 i = 0; i < n; i++) {
        pages[i] = unmapped ? 0 : duplicate && i == n-1 ? 1 : i+1;
        pages[32+i] = shared ? pages[i] : 100+i;
    }
    out_map(&o, o.addr);
    const u64 a = (same_va ? 0 : 32*4096) + offset, len = (n-1)*4096 + 16;
    RangePages q;
    range_pages(a, len, &q);
    for (u32 i = 0; i < n; i++) {
        u64 page = pages[(a>>12)+i];
        query[i] = page ? page : UINT64_MAX;
    }
    u64* map = query;
    Runs before = {0};
    g_perf_copyable_fast = 0;
    int backing = backing_overlap(&q, &o);
    int meets = out_meets(&o, a, len, &q, &map, local);
    out_spans(&o, a, len, map, record, &before);
    for (int mode = 4; mode <= 7; mode++) {
        Runs after = {0};
        searches = 0;
        g_perf_copyable_fast = mode;
        assert(backing_overlap(&q, &o) == backing);
        assert(out_meets(&o, a, len, &q, &map, local) == meets);
        assert(out_meets_known_overlap(&o, a, len, n, map) == meets);
        out_spans(&o, a, len, map, record, &after);
        assert(before.count == after.count && !memcmp(before.spans, after.spans, before.count * sizeof(Span)));
        assert(searches == 0);
    }
}

static void overlap_checks(void) {
    const u32 sizes[] = {1,2,9,20};
    const u64 offsets[] = {0,48,49,64,127,128,200};
    for (unsigned i = 0; i < 4; i++)
        for (unsigned j = 0; j < 7; j++)
            for (unsigned flags = 0; flags < 16; flags++)
                parity(sizes[i], flags & 1, flags & 2, flags & 4, flags & 8, offsets[j]);
}

#undef __APPLE__
#if TEST_APPLE
#define __APPLE__ 1
#endif
''' + helper + r'''
static void configure(const char* value) {
    env_value = value;
''' + parse + r'''
}
int main(void) {
    configure(NULL);
    assert(g_perf_copyable_fast == 7 && !warnings);
    configure("8");
    assert(!g_perf_copyable_fast && warnings == 1);
    configure("0");
    assert(!g_perf_copyable_fast);
    u64 vmap[3], sorted[3];
    GfxOut o = {.size=sizeof bytes, .frame_id=1, .npages=3, .org=org, .pages=sorted, .vmap=vmap};
    out_map(&o, 0);
    assert(o.map_gen == gen && !o.dup_pages);
    out_spans(&o, 0, 16, pages, collect, NULL);
    assert(count == 1 && !searches && !offsets[0]);
    assert(!g_perf_copyable_fast && check(&o, 1, 16) && maps == 1 && !o.copyable_valid);
    g_perf_copyable_fast = 1;
    checks = 0;
    assert(check(&o, 1, 16) && checks == 1 && o.copyable_valid && !comparisons);
    assert(check(&o, 0, 8192) && checks == 1 && maps == 1);
    watched = 1;
    /* The epoch advances in this frame before the scanner publishes a pending write. */
    test_epoch++;
    bytes[42] = 1;
    assert(!pending_write && !check(&o, 41, 2) && checks == 2 && !o.copyable_valid);
    bytes[42] = 0;
    assert(check(&o, 0, 8192) && o.copyable_valid);
    /* A scan can report a write without advancing the clock until the next tracking check. */
    checks = 0;
    pending_write = 1;
    assert(check(&o, 0, 8192) && o.copyable_wseen == stamp && checks == 1);
    assert(check(&o, 0, 8192) && checks == 1);
    bytes[42] = 1;
    pending_write = 1;
    assert(!check(&o, 41, 2) && !o.copyable_valid && !pending_write && checks == 2);
    bytes[42] = 0;
    assert(check(&o, 0, 8192) && o.copyable_valid);
    comparisons = 0;
    test_epoch++;
    frame = 2;
    assert(check(&o, 0, 8192) && comparisons == 1);
    frame = 1;
    gpu += 1ull << 32; assert(check(&o, 0, 8192) && comparisons == 2);
    g_vk_present++; assert(check(&o, 0, 8192) && comparisons == 3);
    stamp++; assert(check(&o, 0, 8192) && comparisons == 4);
    frame = 3; assert(!check(&o, 1, 16)); frame = 2;
    o.initial = bytes; assert(!check(&o, 1, 16)); o.initial = NULL;
    gen++; assert(check(&o, 1, 16) && maps == 3);
    out_map(&o, 0);
    split = 1; assert(check(&o, 0, 8192) && maps == 4); split = 0;
    bytes[42] = 1;
    assert(check(&o, 4096, 16) && !o.copyable_valid);
    assert(!check(&o, 41, 2) && !check(&o, 0, sizeof bytes));
    bytes[42] = 0; watched = -1;
    assert(check(&o, 41, 2) && o.copyable_valid);
    u8 other[16] = {1};
    GfxOut e = {.addr=0, .size=16, .npages=1, .org=other, .pages=sorted, .vmap=vmap};
    out_rebase(&e, &o);
    assert(!o.copyable_valid && !check(&o, 0, 16));
    pages[2] = 1;
    out_map(&o, 0);
    assert(o.dup_pages && copyable_contiguous(&o, 0, 16) < 0);
    count = 0;
    out_spans(&o, 0, 16, pages, collect, NULL);
    assert(count == 2 && !offsets[0] && offsets[1] == 8192);
    pages[0] = pages[2] = 0;
    out_map(&o, 0);
    assert(!o.dup_pages);
    range_checks();
    overlap_checks();
}
'''
creation = function("static int buf_copy_writable_body(")
begin = creation.index("    const int seed_copyable")
end = creation.index("    if (pending == 2)", begin)
seed = creation.index("    if (seed_copyable) copyable_seed(")
assert creation.index("vk_stage_output(") < begin < creation.index("memcpy(o->org, src, len)") < seed
code = code.replace("CAPTURE", creation[begin:end]).replace("SEED", creation[seed:creation.index("\n", seed)])
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "cache.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    for apple in (0, 1):
        subprocess.run((sys.argv[1:] or ["cc"]) + [f"-DTEST_APPLE={apple}", "-I", str(src),
                                                   str(source), "-o", str(exe)], check=True)
        subprocess.run([exe], check=True)
print("copyable_cache PASS")
