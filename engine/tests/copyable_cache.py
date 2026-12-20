# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the actual result-page walk and cache against a remappable three-page guest."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
buffer = (src / "nx/gpu/vk/buffer.c").read_text()
main = (src / "nx/runtime/main.c").read_text()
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
static u64 gpu = 1, frame = 1, pages[3] = {1,2,3};
static u32 g_vk_present, test_epoch, stamp, gen = 1;
static u8 bytes[12288], org[12288];
#define vk_frame_id() frame
#define vk_buf_map_gen() gen
#define vk_ww_epoch() test_epoch
#define vk_ww_now() stamp
#define gpu_mem_generation() gpu
#define getenv(name) (assert(!strcmp(name,"SNX_ARCEUS_PERF_COPYABLE_FAST")), (const char*)NULL)
#define WARN(...) abort()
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
for sig in ["static void out_spans(", "static void out_rebase(", "static void copyable_span(",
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
int main(void) {
''' + parse + r'''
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
    test_epoch++; assert(check(&o, 0, 8192) && !comparisons && checks == 1);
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
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "cache.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
print("copyable_cache PASS")
