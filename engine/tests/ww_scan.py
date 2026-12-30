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
static int calls, fail;
static int plat_ww_scan(u8* base, u64 len, void (*note)(u8*, u64)) {
    assert(calls < 80 && base + len <= g_mem + AS_SIZE);
    sizes[calls++] = len;
    if (write_at) {
        assert(write_at >= base && write_at + 4096 <= base + len);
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
