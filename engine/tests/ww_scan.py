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
# Observe the failed scan before its early return hides the bookkeeping.
table = table.replace("if (r < 0) {\n                g_ww = 0;",
                      "assert(r >= 0 || scan_hi == hi); if (r < 0) {\n                g_ww = 0;")
table = table.replace("realloc(buf->r,", "ww_test_realloc(buf->r,")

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
typedef uint16_t u16;
typedef uint8_t u8;
#define AS_MAX (66u << 22)
#define AS_SIZE AS_MAX
static u8 g_mem[AS_MAX];
static int g_perf_ww_fast, g_perf_probes;
#define PMutex pthread_mutex_t
#define PMUTEX_INIT PTHREAD_MUTEX_INITIALIZER
#define pm_lock pthread_mutex_lock
#define pm_unlock pthread_mutex_unlock
#define PCond pthread_cond_t
#define pc_init(cv) pthread_cond_init(cv, NULL)
#define pc_wait(cv, lk, t) do { pm_unlock(lk); return; } while (0)
#define pc_signal pthread_cond_signal
#define LOG(...) ((void)0)
#define SNX_THREAD_NAME(...) ((void)0)
#define SNX_CACHELINE_ALIGN _Alignas(64)
#define perf_wait_note(...) ((void)0)
#define perf_who_set(...) ((void)0)
#define plat_ns() 0
#define plat_thread(...) (-1)
#define plat_yield() abort()
#define vk_hash(p, n) 0
static _Thread_local u8* write_at;
static u64 sizes[80];
static int calls, fail, fail_realloc;
static void* ww_test_realloc(void* ptr, size_t size) {
    if (fail_realloc) return NULL;
    return realloc(ptr, size);
}
static int plat_ww_scan(u8* base, u64 len, void (*note)(u8*, u64)) {
    assert(calls < 80 && base + len <= g_mem + AS_SIZE);
    sizes[calls++] = len;
    if (write_at && write_at >= base && write_at + 4096 <= base + len) {
        note(write_at, 4096);
        write_at = NULL;
    }
    return fail ? -1 : 0;
}
void nvn_asagiri_range_need_write_cpu(uint64_t cpu_address, uint64_t length) {
    (void)cpu_address;
    (void)length;
}
void nvn_asagiri_range_need_read_cpu(uint64_t cpu_address, uint64_t length) {
    (void)cpu_address;
    (void)length;
}
#define PLAT_ROLE_WW_SCANNER 0
static void plat_thread_role(int role) { (void)role; }
"""

tests = r"""
enum { LEAF = 1 << WW_LEAF_SHIFT, N = AS_SIZE / LEAF };
static void reset(int mode) {
    calls = fail = g_wscan_failed = g_wres_n = 0;
    g_perf_ww_fast = mode;
    g_ww = 1;
    g_ww_epoch = 64;
    g_wclock = 10;
    memset(g_ww_used, 0, sizeof g_ww_used);
    g_ww_used_i = 0;
    for (u32 i = 1; i <= 65; i++) ww_used_epoch(i);
    assert(g_ww_used_from == (mode & 4 ? 2 : 62));
    ww_used_epoch(64);
    assert(g_ww_used_i == 65);
    for (unsigned l = 0; l < N; l++) {
        assert(!g_wleaf_busy[l]);
        g_wleaf_seen[l] = g_wleaf_done[l] = 0;
        g_wleaf_used[l] = 64;
    }
}
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int claimed;
static void* owner(void* arg) {
    assert(ww_claim(1));
    pthread_mutex_lock(&lock);
    claimed = 1;
    pthread_cond_signal(&cv);
    while (claimed) pthread_cond_wait(&cv, &lock);
    pthread_mutex_unlock(&lock);
    write_at = g_mem + LEAF;
    assert(!ww_scan_leaves(1, 1, 65, &g_wstage_scanner));
    return arg;
}
static void busy(void) {
    pthread_t t;
    reset(8);
    pthread_mutex_lock(&lock);
    assert(!pthread_create(&t, NULL, owner, NULL));
    while (!claimed) pthread_cond_wait(&cv, &lock);
    assert(!vk_written_since(g_mem, 4, 10));
    assert(calls == 1 && sizes[0] == LEAF && !g_wleaf_seen[1] && g_wleaf_busy[1]);
    claimed = 0;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&lock);
    assert(!pthread_join(t, NULL));
    assert(vk_written_since(g_mem + LEAF, 4, 10) == 1 && calls == 2);
}
static void sweep_hosts(void) {
    reset(0);
    g_wclock = 100;
    const u8* hosts[3] = {g_mem + 1 * LEAF, g_mem + 5 * LEAF, g_mem + 11 * LEAF};
    const u64 lens[3] = {4096, 4096, 4096};
    write_at = g_mem + 5 * LEAF;
    /* Gap 1..5 (3 leaves <= 4) bridges into one 5-leaf run; gap 5..11 (5 leaves > 4) splits. */
    assert(vk_ww_sweep_hosts(hosts, lens, 3, 1) == 1);
    assert(g_ww_epoch == 65 && calls == 2);
    assert(sizes[0] == 5u * LEAF && sizes[1] == 1u * LEAF);
    /* Subsequent vk_written_since queries over swept leaves make 0 extra plat_ww_scan calls. */
    assert(vk_written_since(hosts[0], 4096, 100) == 0 && calls == 2);
    assert(vk_written_since(hosts[1], 4096, 100) == 1 && calls == 2);
    assert(vk_written_since(hosts[2], 4096, 100) == 0 && calls == 2);
    /* Same-epoch re-sweep makes 0 calls; adding an unswept leaf scans only that new leaf. */
    assert(vk_ww_sweep_hosts(hosts, lens, 3, 0) == 1 && calls == 2);
    const u8* extra_h[1] = {g_mem + 12 * LEAF};
    const u64 extra_l[1] = {4096};
    assert(vk_ww_sweep_hosts(extra_h, extra_l, 1, 0) == 1 && calls == 3 && sizes[2] == 1u * LEAF);
    for (unsigned l = 0; l < N; l++) assert(!g_wleaf_busy[l]);
    /* Failure path disables g_ww cleanly and leaks no leaf claims. */
    reset(0);
    fail = 1;
    assert(vk_ww_sweep_hosts(hosts, lens, 1, 1) == 0 && !g_ww);
    for (unsigned l = 0; l < N; l++) assert(!g_wleaf_busy[l]);
}
static struct { u64 at, n; } wr_runs[16];
static int wr_count;
static void wr_cb(void* user, u64 at, u64 n) {
    (void)user;
    assert(wr_count < 16);
    wr_runs[wr_count].at = at;
    wr_runs[wr_count].n = n;
    wr_count++;
}
static void written_runs_test(void) {
    for (int sub = 0; sub < 2; sub++) {
        reset(sub ? VK_WW_FAST_SUBLEAF : 0);
        for (unsigned l = 0; l < 6; l++) {
            free(g_wleaf[l]);
            g_wleaf[l] = NULL;
            g_wleaf_max[l] = 0;
        }
        /* Leaf 0: clean (skipped in O(1)). Leaf 1: pages 1, 2 and page 20 dirty. Leaf 2+3: whole-dirty (!g_wleaf). */
        g_wleaf[1] = calloc(1, sizeof(WwLeaf));
        assert(g_wleaf[1]);
        g_wleaf_max[1] = 20;
        g_wleaf[1]->page[1] = 20;
        g_wleaf[1]->page[2] = 20;
        g_wleaf[1]->page[20] = 20;
        g_wleaf[1]->sub[0] = 20;
        g_wleaf[1]->sub[20 >> WW_SUB_SHIFT] = 20;
        g_wleaf_max[2] = 20; /* whole leaf 2 dirty */
        g_wleaf_max[3] = 20; /* whole leaf 3 dirty -> merges with leaf 2 */
        g_wleaf_max[4] = 5;  /* <= since (10): skipped */
        wr_count = 0;
        vk_ww_written_runs(g_mem + 128u, 5u * LEAF - 128u, 10u, wr_cb, NULL);
        assert(wr_count == 3);
        assert(wr_runs[0].at == LEAF + 4096u - 128u && wr_runs[0].n == 8192u);
        assert(wr_runs[1].at == LEAF + 20u * 4096u - 128u && wr_runs[1].n == 4096u);
        assert(wr_runs[2].at == 2u * LEAF - 128u && wr_runs[2].n == 2u * LEAF);
        /* Unaligned end clipping inside a dirty page. */
        wr_count = 0;
        vk_ww_written_runs(g_mem + LEAF + 4096u + 512u, 4096u, 10u, wr_cb, NULL);
        assert(wr_count == 1 && wr_runs[0].at == 0 && wr_runs[0].n == 4096u);
    }
}
static void sweep_tracked_test(void) {
    enum { SUB = 1u << WW_TRACK_SUB_SHIFT };
    for (int sub = 0; sub < 2; sub++) {
        reset(sub ? VK_WW_FAST_SUBLEAF : 0);
        vk_ww_track_reset();
        for (unsigned l = 0; l < N; l++) {
            free(g_wleaf[l]);
            g_wleaf[l] = NULL;
            g_wleaf_max[l] = 0;
        }
        g_wclock = 200;
        /* Empty track set + 0 extras makes 0 plat_ww_scan calls. */
        wr_count = 0;
        assert(vk_ww_sweep_tracked(200u, 1, 1, NULL, NULL, 0, wr_cb, NULL) == 1 && calls == 0 && wr_count == 0);
        /* Track page 1 of leaf 0 (sub 0) and page 0 of leaf 1 (sub 0); pass untracked leaf 5 sub 0 via extra_hosts. */
        vk_ww_track_host(g_mem + 4096u, 4096u);
        vk_ww_track_host(g_mem + LEAF, 4096u);
        const u8* extra_h[1] = {g_mem + 5u * LEAF + 8192u};
        const u64 extra_l[1] = {4096u};
        /* Dirty: tracked leaf 0 pg 1, UNSEEN leaf 0 pg 2 in the SAME 64 KiB sub-leaf, tracked leaf 1 pg 0 via
           plat_ww_scan, untracked extra_hosts leaf 5 pg 2 via g_wres, and untracked leaf 10. */
        vk_mem_changed(4096u, 8192u);
        write_at = g_mem + LEAF;
        g_wres[0] = (WwRange){5u * LEAF + 8192u, 5u * LEAF + 12288u};
        g_wres_n = 1;
        g_wleaf_max[10] = 205;
        wr_count = 0;
        assert(vk_ww_sweep_tracked(200u, 1, 1, extra_h, extra_l, 1, wr_cb, NULL) == 1);
        assert(!write_at);
        /* Must sweep ONLY the three 64 KiB sub-leaves (NOT 4 MiB leaves). */
        assert(calls == 3 && sizes[0] == SUB && sizes[1] == SUB && sizes[2] == SUB);
        /* Must emit ONLY tracked 4 KiB pages (filtering out unseen pg 2 in leaf 0 sub 0 and untracked extra_hosts). */
        assert(wr_count == 2);
        assert(wr_runs[0].at == 4096u && wr_runs[0].n == 4096u);
        assert(wr_runs[1].at == LEAF && wr_runs[1].n == 4096u);
        /* In-memory vk_ww_page_written_since checks all swept pages (including extra_hosts) with 0 extra scans. */
        assert(vk_ww_page_written_since(g_mem + 4096u, 4096u, 200u) == 1 && calls == 3);
        assert(vk_ww_page_written_since(g_mem + 8192u, 4096u, 200u) == 1 && calls == 3);
        assert(vk_ww_page_written_since(g_mem + 5u * LEAF + 8192u, 4096u, 200u) == 1 && calls == 3);
        assert(vk_ww_page_written_since(g_mem + 5u * LEAF, 4096u, 200u) == 0 && calls == 3);
        /* Legacy isolation (kills Mutant M5): partial sub-leaf sweep must NOT advance g_wleaf_seen[0] or done[0],
           so a subsequent legacy vk_written_since on an unswept sub-leaf of leaf 0 still scans and detects writes. */
        assert(g_wleaf_seen[0] == 0 && g_wleaf_done[0] == 0);
        write_at = g_mem + 2u * SUB;
        assert(vk_written_since(g_mem + 2u * SUB, 4096u, 200u) == 1 && calls == 4);
        /* Sub-leaf gap <= 24 coalescing (W10-C1 T7): sub 0 + sub 20 (gap=19 <= 24) merge into 21*SUB,
           sub 60 (gap=39 > 24) stays a separate 1*SUB scan; dirty pages in untracked gap [1..19] are filtered out. */
        calls = 0;
        vk_ww_track_reset();
        vk_ww_track_host(g_mem + 2u * LEAF, 4096u);
        vk_ww_track_host(g_mem + 2u * LEAF + 20u * SUB, 4096u);
        vk_ww_track_host(g_mem + 2u * LEAF + 60u * SUB, 4096u);
        const u32 c_gap = g_wclock;
        vk_mem_changed(2u * LEAF, 4096u);
        vk_mem_changed(2u * LEAF + 10u * SUB, 4096u); /* untracked gap page: MUST NOT emit */
        vk_mem_changed(2u * LEAF + 20u * SUB, 4096u);
        write_at = g_mem + 2u * LEAF + 60u * SUB;
        wr_count = 0;
        assert(vk_ww_sweep_tracked(c_gap, 1, 1, NULL, NULL, 0, wr_cb, NULL) == 1);
        assert(!write_at && calls == 2 && sizes[0] == 21u * SUB && sizes[1] == SUB);
        assert(wr_count == 3);
        assert(wr_runs[0].at == 2u * LEAF && wr_runs[0].n == 4096u);
        assert(wr_runs[1].at == 2u * LEAF + 20u * SUB && wr_runs[1].n == 4096u);
        assert(wr_runs[2].at == 2u * LEAF + 60u * SUB && wr_runs[2].n == 4096u);
        /* Targeted vk_ww_sweep_hosts_sub scans ONLY the 64 KiB sub-leaf without bumping g_ww_epoch or g_wleaf_seen. */
        const u32 ep_before = g_ww_epoch;
        const u32 ck_before = g_wclock;
        calls = 0;
        const u8* sub_h[1] = {g_mem + 6u * LEAF + SUB + 128u};
        const u64 sub_l[1] = {256u};
        write_at = g_mem + 6u * LEAF + SUB;
        assert(vk_ww_sweep_hosts_sub(sub_h, sub_l, 1) == 1);
        assert(calls == 1 && sizes[0] == SUB && g_ww_epoch == ep_before && g_wleaf_seen[6] == 0);
        assert(vk_ww_page_written_since(sub_h[0], sub_l[0], ck_before) == 1 && calls == 1);
        /* W12-B2 T5: vk_ww_sweep_hosts_pages sweeps exact 4 KiB page runs, preserves neighbor dirty stamps,
           and delegates >256 intervals to 64 KiB sub-leaf sweep without advancing g_wleaf_seen. */
        const u32 pg_ep = g_ww_epoch;
        const u32 pg_ck = g_wclock;
        calls = 0;
        const u8* pg_h[3] = {
            g_mem + 7u * LEAF + 10u * 4096u + 16u, /* page 10 */
            g_mem + 7u * LEAF + 12u * 4096u + 32u, /* page 12 (gap=1 <= 4 -> merges with page 10 into 3 pages!) */
            g_mem + 7u * LEAF + 40u * 4096u + 8u,  /* page 40 (gap=27 > 4 -> separate 1-page scan!) */
        };
        const u64 pg_l[3] = {8u, 8u, 8u};
        write_at = g_mem + 7u * LEAF + 10u * 4096u;
        assert(vk_ww_sweep_hosts_pages(pg_h, pg_l, 3) == 1);
        assert(!write_at && calls == 2 && sizes[0] == 3u * 4096u && sizes[1] == 4096u);
        assert(g_ww_epoch == pg_ep && g_wleaf_seen[7] == 0);
        assert(vk_ww_page_written_since(pg_h[0], 8u, pg_ck) == 1);
        assert(vk_ww_page_written_since(g_mem + 7u * LEAF + 10u * 4096u + 512u, 16u, pg_ck) == 1);
        assert(vk_ww_page_written_since(pg_h[2], 8u, pg_ck) == 0);
        /* 400 spans on 20 disjoint 4 KiB pages stays on exact 4 KiB page-run path (no 64 KiB fallback). */
        const u8* med_h[400];
        u64 med_l[400];
        for (int k = 0; k < 400; k++) {
            med_h[k] = g_mem + 8u * LEAF + (u64)(k % 20) * 6u * 4096u + (u64)(k / 20) * 16u;
            med_l[k] = 8u;
        }
        calls = 0;
        write_at = g_mem + 8u * LEAF + 18u * 6u * 4096u;
        assert(vk_ww_sweep_hosts_pages(med_h, med_l, 400) == 1);
        assert(!write_at && calls == 20 && sizes[0] == 4096u && g_wleaf_seen[8] == 0);
        /* >1024 disjoint intervals falls back cleanly to 64 KiB sub-leaf sweep. */
        const u8* many_h[1030];
        u64 many_l[1030];
        for (int k = 0; k < 1030; k++) {
            many_h[k] = g_mem + 8u * LEAF + (u64)k * 4096u;
            many_l[k] = 8u;
        }
        calls = 0;
        write_at = g_mem + 8u * LEAF + 200u * 4096u;
        assert(vk_ww_sweep_hosts_pages(many_h, many_l, 1030) == 1);
        assert(!write_at && calls == 1 && sizes[0] == 65u * SUB && g_wleaf_seen[8] == 0);
        /* Whole-leaf fallback (!g_wleaf[l]) emits only tracked 4 KiB pages and coalesces contiguous tracked ranges. */
        vk_ww_track_reset();
        vk_ww_track_host(g_mem + 0u, 2u * SUB);
        vk_ww_track_host(g_mem + 5u * LEAF + 4096u, 8192u);
        const u32 c_before = g_wclock;
        free(g_wleaf[0]); g_wleaf[0] = NULL; g_wleaf_max[0] = c_before + 1u;
        free(g_wleaf[5]); g_wleaf[5] = NULL; g_wleaf_max[5] = c_before + 1u;
        wr_count = 0;
        assert(vk_ww_sweep_tracked(c_before, 1, 1, NULL, NULL, 0, wr_cb, NULL) == 1);
        assert(wr_count == 2);
        assert(wr_runs[0].at == 0u && wr_runs[0].n == 2u * SUB);
        assert(wr_runs[1].at == 5u * LEAF + 4096u && wr_runs[1].n == 8192u);
        for (unsigned l = 0; l < N; l++) assert(!g_wleaf_busy[l]);
    }
    /* OOM during plat_ww_scan callback after reset disables g_ww cleanly (kills Mutant M4). */
    reset(0);
    vk_ww_track_reset();
    vk_ww_track_host(g_mem + LEAF, 4096u);
    free(g_wsweep_all_buf.r);
    g_wsweep_all_buf.r = NULL;
    g_wsweep_all_buf.cap = 0;
    fail_realloc = 1;
    write_at = g_mem + LEAF;
    assert(vk_ww_sweep_tracked(10u, 1, 1, NULL, NULL, 0, wr_cb, NULL) == 0 && !g_ww);
    fail_realloc = 0;
    for (unsigned l = 0; l < N; l++) assert(!g_wleaf_busy[l]);
    /* Clock saturation at UINT32_MAX disables g_ww cleanly. */
    reset(0);
    g_wclock = UINT32_MAX;
    assert(vk_ww_sweep_tracked(10u, 1, 1, NULL, NULL, 0, wr_cb, NULL) == 0 && !g_ww);
    for (unsigned l = 0; l < N; l++) assert(!g_wleaf_busy[l]);
    vk_ww_track_reset();
}
int main(void) {
    for (int mode = 0; mode < 16; mode++) {
        reset(mode);
        ww_scanner(NULL); /* pc_wait stops the scanner after one epoch */
        assert(calls == (mode & 4 ? 2 : 9));
        assert(sizes[0] == (mode & 4 ? 64u : 8u) * LEAF && sizes[calls-1] == 2 * LEAF);
        reset(mode);
        if (mode & 8) write_at = g_mem + 16 * LEAF;
        assert(!vk_written_since(g_mem, 4, 10));
        unsigned limit = mode & 8 ? 17 : 1;
        assert(calls == 1 && sizes[0] == limit * LEAF);
        for (unsigned l = 0; l < N; l++) {
            assert(g_wleaf_seen[l] == (l < limit ? 65 : 0));
            assert(g_wleaf_done[l] == g_wleaf_seen[l]);
        }
        if (mode & 8) assert(vk_written_since(g_mem + 16 * LEAF, 4, 10) == 1 && calls == 1);
        reset(mode);
        assert(!vk_written_since(g_mem + AS_SIZE - 4, 4, 10) && sizes[0] == LEAF);
        reset(mode);
        g_wleaf_used[2] = 1;
        assert(!vk_written_since(g_mem, 4, 10) && sizes[0] == (mode & 8 ? 2u : 1u) * LEAF);
        reset(mode);
        fail = 1;
        assert(vk_written_since(g_mem, 4, 10) == -1 && !g_ww);
        for (unsigned l = 0; l < N; l++) assert(!g_wleaf_seen[l] && !g_wleaf_done[l] && !g_wleaf_busy[l]);
        reset(mode);
        g_wclock = UINT32_MAX - 1;
        vk_mem_changed(4096, 4);
        write_at = g_mem;
        assert(vk_written_since(g_mem, 4, 10) == -1 && !g_ww && g_wclock == UINT32_MAX);
        assert(!g_wleaf_seen[0] && g_wres_n);
    }
    busy();
    sweep_hosts();
    written_runs_test();
    sweep_tracked_test();
    free(g_wsweep_all_buf.r);
    g_wsweep_all_buf.r = NULL;
    g_wsweep_all_buf.cap = 0;
    for (unsigned l = 0; l < N; l++) free(g_wleaf[l]);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "scan.c"
    exe = source.with_suffix(".exe")
    source.write_text(host + table + tests)
    subprocess.run((args or ["cc"]) + ["-std=gnu11", "-pthread", "-I", str(src), str(source), "-o", str(exe)],
                   check=True)
    subprocess.run([exe], check=True, timeout=20)
