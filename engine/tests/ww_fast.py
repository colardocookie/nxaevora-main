# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run buffer.c's write-watch table and scan handoff on a host without GetWriteWatch."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
args = sys.argv[1:]
path = Path(args.pop(0)) if args and args[0].endswith(".c") else src / "nx/gpu/vk/buffer.c"
text = path.read_text()
table = text[text.index("#define WW_LEAF_SHIFT"):text.index("static void written_runs(")]
# Count individual generation reads in the query, without a production counter.
read = "leaf->page[q & (WW_LEAF_PAGES - 1)]"
assert table.count(read) == 1
table = table.replace(read, "(++reads, " + read + ")")

host = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "nx/gpu/vk/ww_fast.h"
typedef uint64_t u64;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint8_t u8;
#define AS_MAX (4u << 22)
#define AS_SIZE AS_MAX
static u8 g_mem[AS_MAX];
static unsigned reads;
static int g_perf_ww_fast, g_perf_probes;
#define PMutex pthread_mutex_t
#define PMUTEX_INIT PTHREAD_MUTEX_INITIALIZER
#define pm_lock pthread_mutex_lock
#define pm_unlock pthread_mutex_unlock
#define PCond pthread_cond_t
#define pc_init(cv) pthread_cond_init(cv, NULL)
#define pc_wait(cv, lk, t) pthread_cond_wait(cv, lk)
#define pc_signal pthread_cond_signal
#define LOG(...) ((void)0)
#define SNX_CACHELINE_ALIGN _Alignas(64)
#define SNX_THREAD_NAME(...) ((void)0)
#define plat_thread_role(role) ((void)0)
#define nvn_asagiri_range_need_write_cpu(cpu, len) ((void)0)
#define perf_wait_note(...) ((void)0)
#define perf_who_set(...) ((void)0)
#define plat_ns() 0
#define plat_thread(...) (-1)
#define plat_yield() ((void)0)
#define vk_hash(p, n) 0
static _Thread_local u8* write_at;
static int plat_ww_scan(u8* base, u64 len, void (*note)(u8*, u64)) {
    if (write_at) {
        assert(write_at >= base && write_at + 4096 <= base + len);
        note(write_at, 4096);
        write_at = NULL;
    }
    return 0;
}
"""

tests = r"""
static void parse(void) {
    const char* bad_values[] = {"-1", "16", "01", "1 ", " 2", "3x"};
    int bad;
    for (int i = 0; i <= 15; ++i) {
        char v[3];
        snprintf(v, sizeof v, "%d", i);
        assert(vk_ww_fast_parse(v, &bad) == i && !bad);
    }
    assert(!vk_ww_fast_parse(NULL, &bad) && !bad);
    assert(!vk_ww_fast_parse("", &bad) && !bad);
    for (size_t i = 0; i < sizeof bad_values / sizeof *bad_values; ++i)
        assert(!vk_ww_fast_parse(bad_values[i], &bad) && bad);
    assert(VK_WW_FAST_SUBLEAF == 1 && VK_WW_FAST_ADVANCE == 2 && VK_WW_FAST_MASK == 15);
}

static u32 reference[AS_SIZE >> 12];
static u32 random_word(void) {
    static u32 seed = 0x8a3507;
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}
static void mark(u32 a, u32 end) {
    ++g_wclock;
    ww_mark_range(a, end);
    for (u32 i = a >> 12; i <= (end - 1) >> 12; ++i) reference[i] = g_wclock;
}
static void query(u32 a, u32 end, u32 since) {
    int dirty = 0;
    for (u32 i = a >> 12; i <= (end - 1) >> 12; ++i)
        dirty |= reference[i] > since;
    assert(page_written(a >> 12, since) == (reference[a >> 12] > since));
    for (int mode = 0; mode <= 15; ++mode) {
        g_perf_ww_fast = mode;
        assert(vk_written_since(g_mem + a, end - a, since) == dirty);
    }
}
static void differential(void) {
    const u32 leaf = 1u << 22;
    mark(leaf, 2 * leaf);
    assert(!g_wleaf[1]);
    query(leaf, 2 * leaf, g_wclock - 1);
    mark(leaf + 1, leaf + 2);
    query(leaf + 65536, 2 * leaf, g_wclock - 2); /* inherited whole-leaf generation */
    query(leaf + 4096, 2 * leaf, g_wclock - 1);
    mark(65536, 65537);
    query(65535, 65537, g_wclock - 1);
    query(1, 65536, g_wclock - 1);
    query(65536 + 4096, leaf, g_wclock - 1);
    query(leaf - 1, leaf + 1, g_wclock - 2);
    for (unsigned i = 0; i < 10000; ++i) {
        u32 a = random_word() % AS_SIZE;
        u32 n = 1 + random_word() % (32 * 4096);
        if (!(i % 127)) {
            a &= ~(leaf - 1);
            n = leaf;
        }
        mark(a, a + n > AS_SIZE ? AS_SIZE : a + n);
        u32 start = random_word() % AS_SIZE;
        u32 end = start + 1 + random_word() % (AS_SIZE - start);
        query(start, end, g_wclock - random_word() % (g_wclock < 16 ? g_wclock : 16));
        query(a, a + 1, g_wclock - 1);
    }
    for (u32 i = 0; i < AS_SIZE >> 12; ++i) {
        WwLeaf* t = g_wleaf[i / WW_LEAF_PAGES];
        assert(t && t->page[i % WW_LEAF_PAGES] == reference[i]);
        if (!(i % 16)) {
            u32 newest = 0;
            for (u32 j = i; j < i + 16; ++j)
                if (reference[j] > newest) newest = reference[j];
            assert(t->sub[(i % WW_LEAF_PAGES) / 16] == newest);
        }
    }
}

/* Publish a real scan result from a worker for the next epoch. */
static void* scan(void* arg) {
    write_at = arg;
    assert(ww_claim(0));
    assert(!ww_scan_leaves(0, 0, vk_ww_epoch() + 1, &g_wstage_scanner));
    return NULL;
}
static void sparse(void) {
    const u32 last = (1u << 22) - 4096;
    u32 since = vk_ww_now();
    mark(last, last + 1);
    g_perf_ww_fast = 0;
    reads = 0;
    assert(!vk_written_since(g_mem, last, since));
    unsigned baseline = reads;
    reads = 0;
    g_perf_ww_fast = VK_WW_FAST_MASK;
    assert(!vk_written_since(g_mem, last, since));
    assert(baseline == 1023 && reads == 15 && reads * 10 <= baseline);
    printf("sparse page reads %u -> %u\n", baseline, reads);
    since = vk_ww_now();
    reads = 0;
    g_perf_ww_fast = VK_WW_FAST_ADVANCE;
    assert(!vk_written_since(g_mem, last, since) && !reads);
    pthread_t worker;
    vk_ww_new_epoch();
    assert(!pthread_create(&worker, NULL, scan, g_mem + 4096));
    assert(!pthread_join(worker, NULL));
    assert(g_wres_n && !vk_ww_current());
    assert(vk_written_since(g_mem, last, since) == 1 && vk_ww_now() == since + 1);
    assert(page_written(1, since) && vk_ww_current());
}
static void wrap(int mode) {
    g_perf_ww_fast = mode;
    vk_ww_new_epoch();
    vk_mem_changed(4096, 1);
    scan(g_mem);
    g_wclock = UINT32_MAX - 1;
    assert(g_wchg_n && g_wres_n);
    assert(vk_written_since(g_mem, 8192, g_wclock) == -1);
    assert(!g_ww && g_wclock == UINT32_MAX && g_wres_n);
}
int main(int argc, char** argv) {
    g_ww = 1;
    if (argc == 2) {
        wrap(atoi(argv[1]));
    } else {
        parse();
        differential();
        sparse();
    }
    for (size_t i = 0; i < AS_MAX >> WW_LEAF_SHIFT; ++i) free(g_wleaf[i]);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "ww.c"
    exe = source.with_suffix(".exe")
    source.write_text(host + table + tests)
    subprocess.run((args or ["cc"]) + ["-std=gnu11", "-pthread", "-I", str(src), str(source), "-o", str(exe)],
                   check=True)
    subprocess.run([exe], check=True)
    for mode in range(16):
        subprocess.run([exe, str(mode)], check=True)
