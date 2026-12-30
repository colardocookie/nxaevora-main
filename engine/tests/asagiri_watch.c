/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* GPU-written bytes are tracked independently of the optional page probe. */
#include "common/filesystem/host.h"
#include "nx/memory/mem.h"
#include "nx/memory/own.h"
#include "nx/gpu/vk/readwatch.h"
#include "nx/runtime/platform/log.h"
#include <assert.h>
#include <stdlib.h>

static u8 guest[256];
u8* g_mem = guest;
static unsigned calls;
static u64 last_gpu, last_cpu, last_size;
static u8 clean[8];
static int paused, entered, second_done;
static unsigned bulk_calls;
static size_t bulk_span_count;
static OwnWatchSpan bulk_spans_seen[1024];
static int bulk_paused, bulk_entered, bulk_second_done;

void logf_(int level, const char* fmt, ...) {
    (void)level;
    (void)fmt;
}

void fatal(const char* fmt, ...) {
    (void)fmt;
    abort();
}

static int land(void* ctx, u64 gva, u64 cpu, u64 size) {
    assert(ctx == guest && cpu < sizeof guest && size <= sizeof guest - cpu);
    calls++;
    last_gpu = gva;
    last_cpu = cpu;
    last_size = size;
    if ((gva >> 12) == 4) {
        /* Once read back, a GPU range stays clean for this submission. */
        for (u64 i = 0; i < size; ++i) assert(!clean[gva - 0x4000 + i]++);
    }
    /* A readback can bracket its own copy. This cannot start a second landing. */
    readwatch_runtime_begin(cpu, size);
    if (__atomic_load_n(&paused, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&entered, 1, __ATOMIC_RELEASE);
        while (__atomic_load_n(&paused, __ATOMIC_ACQUIRE)) {}
    }
    memset(guest + cpu, (int)(gva >> 12), size);
    readwatch_runtime_end(cpu, size);
    return 1;
}

static void partial_access(void) {
    assert(!g_readwatch_on);
    own_watch_write(64, 16, 0x1000, land, guest);
    own_watch_write(80, 16, 0x1010, land, guest);
    own_watch_write(4, 0, 0x1000, land, guest);
    own_watch_write(UINT64_MAX - 1, 4, 0x1000, land, guest);
    own_watch_write(32, 4, UINT64_MAX - 1, land, guest);
    own_watch_acquire(UINT64_MAX - 1, 4);
    assert(!gr32(60) && !gr64(96) && !calls);
    assert(gr32(72) == 0x01010101 && calls == 1);
    assert(last_gpu == 0x1008 && last_cpu == 72 && last_size == 4);
    assert(gr32(72) == 0x01010101 && calls == 1);
    /* A short host write must preserve GPU data in the unwritten suffix. */
    const int token = readwatch_host_begin(76, 8, 1, "test");
    assert(calls == 2 && last_gpu == 0x100c && last_size == 8);
    guest[76] = 99;
    readwatch_host_end(token);
    gw16(70, 0x0302);
    assert(calls == 3 && last_gpu == 0x1006 && last_size == 2);
    readwatch_copy_begin(84, 12, 0, "test");
    assert(calls == 4 && last_gpu == 0x1014 && last_size == 12);
    readwatch_runtime_end(84, 12);
    own_watch_flush();
    assert(calls == 5 && last_gpu == 0x1000 && last_size == 6);
    assert(guest[70] == 2 && guest[71] == 3 && guest[76] == 99 && guest[77] == 1);
    assert(!g_own_watch_any);
}

static void submission(void) {
    own_watch_begin();
    own_watch_write(16, 8, 0x3000, land, guest);
    assert(!gr32(16));
    own_watch_cancel();
    own_watch_flush();
    assert(!gr32(16) && !g_own_watch_any);
    own_watch_begin();
    own_watch_write(16, 8, 0x4000, land, guest);
    own_watch_write(20, 8, 0x5000, land, guest);
    own_watch_write(20, 2, 0x4004, land, guest);
    own_watch_flush();
    /* Raw guest loads now see the last writer through each alias. */
    assert(guest[16] == 4 && guest[19] == 4 && guest[20] == 4 && guest[21] == 4);
    assert(guest[22] == 5 && guest[27] == 5 && !g_own_watch_any);
}

#ifdef _WIN32
static DWORD WINAPI worker(void* submit)
#else
static void* worker(void* submit)
#endif
{
    if (submit) {
        own_watch_begin();
        own_watch_write(128, 8, 0x6000, land, guest);
        own_watch_flush();
    } else {
        assert(gr64(128) == UINT64_C(0x0606060606060606));
        __atomic_store_n(&second_done, 1, __ATOMIC_RELEASE);
    }
    return 0;
}
static void concurrent_access(void) {
    const unsigned before = calls;
    pm_wait_hook_set(NULL); /* enable contention records for pm_waits */
    __atomic_store_n(&paused, 1, __ATOMIC_RELEASE);
#ifdef _WIN32
    HANDLE submitter = CreateThread(NULL, 0, worker, guest, 0, NULL);
    assert(submitter);
#else
    pthread_t submitter, reader;
    assert(!pthread_create(&submitter, NULL, worker, guest));
#endif
    while (!__atomic_load_n(&entered, __ATOMIC_ACQUIRE)) {}
#ifdef _WIN32
    HANDLE reader = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    assert(reader);
#else
    assert(!pthread_create(&reader, NULL, worker, NULL));
#endif
    PmWait waiter;
    while (!pm_waits(&waiter, 1)) assert(!__atomic_load_n(&second_done, __ATOMIC_ACQUIRE));
    assert(!gr64(136)); /* An unrelated access can proceed during the copy. */
    assert(!__atomic_load_n(&second_done, __ATOMIC_ACQUIRE));
    __atomic_store_n(&paused, 0, __ATOMIC_RELEASE);
#ifdef _WIN32
    assert(WaitForSingleObject(submitter, INFINITE) == WAIT_OBJECT_0);
    assert(WaitForSingleObject(reader, INFINITE) == WAIT_OBJECT_0);
    CloseHandle(submitter);
    CloseHandle(reader);
#else
    assert(!pthread_join(submitter, NULL) && !pthread_join(reader, NULL));
#endif
    assert(calls == before + 1 && !g_own_watch_any);
}

static int bulk_land(void* ctx, const OwnWatchSpan* spans, size_t count) {
    assert(ctx == guest && spans && count > 0);
    bulk_calls++;
    bulk_span_count = count;
    if (count <= sizeof bulk_spans_seen / sizeof *bulk_spans_seen)
        memcpy(bulk_spans_seen, spans, count * sizeof *spans);
    /* Re-entrant acquire while reading=1 must not deadlock. */
    readwatch_runtime_begin(spans[0].cpu, spans[0].size);
    if (__atomic_load_n(&bulk_paused, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&bulk_entered, 1, __ATOMIC_RELEASE);
        while (__atomic_load_n(&bulk_paused, __ATOMIC_ACQUIRE)) {}
    }
    for (size_t i = 0; i < count; i++) {
        if (spans[i].cpu < sizeof guest && spans[i].size <= sizeof guest - spans[i].cpu)
            memset(guest + spans[i].cpu, (int)(spans[i].gva >> 12), spans[i].size);
    }
    readwatch_runtime_end(spans[0].cpu, spans[0].size);
    return 1;
}

static void bulk_disjoint_and_coalesce(void) {
    /* 1,000 disjoint spans pushed in reverse order, run twice to exercise stash reuse. */
    for (int round = 0; round < 2; round++) {
        const unsigned calls_before = calls;
        bulk_calls = 0;
        bulk_span_count = 0;
        own_watch_begin();
        for (int i = 999; i >= 0; i--)
            own_watch_write(4096u + (u64)i * 8u, 4u, 0x100000u + (u64)i * 8u, land, guest);
        own_watch_flush_bulk(bulk_land, guest);
        assert(bulk_calls == 1 && calls == calls_before && bulk_span_count == 1000 && !g_own_watch_any);
        for (size_t i = 0; i < 1000; i++) {
            assert(bulk_spans_seen[i].cpu == 4096u + (u64)i * 8u);
            assert(bulk_spans_seen[i].size == 4u);
            assert(bulk_spans_seen[i].gva == 0x100000u + (u64)i * 8u);
        }
    }

    /* Same-GVA overlapping and adjacent spans merge into one span. Different-GVA adjacent spans stay separate. */
    bulk_calls = 0;
    bulk_span_count = 0;
    own_watch_begin();
    own_watch_write(32, 16, 0x2000, land, guest);
    own_watch_write(40, 16, 0x2008, land, guest);
    own_watch_write(56, 8, 0x2018, land, guest);
    own_watch_write(24, 8, 0x1ff8, land, guest);
    own_watch_write(64, 8, 0x9000, land, guest);
    own_watch_flush_bulk(bulk_land, guest);
    assert(bulk_calls == 1 && bulk_span_count == 2 && !g_own_watch_any);
    assert(bulk_spans_seen[0].cpu == 24 && bulk_spans_seen[0].size == 40 && bulk_spans_seen[0].gva == 0x1ff8);
    assert(bulk_spans_seen[1].cpu == 64 && bulk_spans_seen[1].size == 8 && bulk_spans_seen[1].gva == 0x9000);
}

static void bulk_cross_gva_alias_fallback(void) {
    /* Direct A -> B -> A alias must fall back to exact publication order. */
    memset(guest, 0, sizeof guest);
    memset(clean, 0, sizeof clean);
    bulk_calls = 0;
    own_watch_begin();
    own_watch_write(16, 8, 0x4000, land, guest);
    own_watch_write(20, 8, 0x5000, land, guest);
    own_watch_write(20, 2, 0x4004, land, guest);
    own_watch_flush_bulk(bulk_land, guest);
    assert(bulk_calls == 0);
    assert(guest[16] == 4 && guest[19] == 4 && guest[20] == 4 && guest[21] == 4);
    assert(guest[22] == 5 && guest[27] == 5 && !g_own_watch_any);

    /* Transitive out-of-order overlap: S2 overlaps S0 across same-GVA S1.
       S2 written first, then S0, then S1: fallback must restore seq order so S0 wins over S2. */
    memset(guest, 0, sizeof guest);
    bulk_calls = 0;
    own_watch_begin();
    own_watch_write(70, 10, 0x8000, land, guest);
    own_watch_write(40, 60, 0x7000, land, guest);
    own_watch_write(50, 10, 0x700a, land, guest);
    own_watch_flush_bulk(bulk_land, guest);
    assert(bulk_calls == 0 && !g_own_watch_any);
    assert(guest[40] == 7 && guest[55] == 7 && guest[70] == 7 && guest[79] == 7 && guest[99] == 7);

    /* Reverse seq order (S0, S1, S2): S2 written last must win at [70, 80). */
    memset(guest, 0, sizeof guest);
    bulk_calls = 0;
    own_watch_begin();
    own_watch_write(40, 60, 0x7000, land, guest);
    own_watch_write(50, 10, 0x700a, land, guest);
    own_watch_write(70, 10, 0x8000, land, guest);
    own_watch_flush_bulk(bulk_land, guest);
    assert(bulk_calls == 0 && !g_own_watch_any);
    assert(guest[40] == 7 && guest[69] == 7 && guest[70] == 8 && guest[79] == 8 && guest[80] == 7);
}

static void bulk_live_and_empty_paths(void) {
    /* Empty pending flush does not call bulk_land. */
    bulk_calls = 0;
    own_watch_begin();
    own_watch_flush_bulk(bulk_land, guest);
    assert(bulk_calls == 0 && !g_own_watch_any);

    /* Pre-existing live watch forces fallback to per-item ordering. */
    memset(guest, 0, sizeof guest);
    bulk_calls = 0;
    own_watch_write(8, 4, 0x1000, land, guest);
    own_watch_begin();
    own_watch_write(32, 4, 0x2000, land, guest);
    own_watch_flush_bulk(bulk_land, guest);
    assert(bulk_calls == 0 && guest[8] == 1 && guest[32] == 2 && !g_own_watch_any);

    /* Context mismatch forces fallback. */
    memset(guest, 0, sizeof guest);
    bulk_calls = 0;
    own_watch_begin();
    own_watch_write(32, 4, 0x2000, land, guest);
    own_watch_flush_bulk(bulk_land, guest + 1);
    assert(bulk_calls == 0 && guest[32] == 2 && !g_own_watch_any);
}

#ifdef _WIN32
static DWORD WINAPI bulk_worker(void* submit)
#else
static void* bulk_worker(void* submit)
#endif
{
    if (submit) {
        own_watch_begin();
        /* 80 non-coalescing spans cross PENDING_INLINE_CAP=64 so worker heap stash is exercised. */
        for (int i = 79; i >= 0; i--) own_watch_write(128u + (u64)i, 1u, 0x6000u + (u64)i * 4u, land, guest);
        own_watch_flush_bulk(bulk_land, guest);
    } else {
        assert(gr64(128) == UINT64_C(0x0606060606060606));
        __atomic_store_n(&bulk_second_done, 1, __ATOMIC_RELEASE);
    }
    return 0;
}

static void bulk_concurrent_access(void) {
    memset(guest, 0, sizeof guest);
    bulk_calls = 0;
    __atomic_store_n(&bulk_entered, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&bulk_second_done, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&bulk_paused, 1, __ATOMIC_RELEASE);
#ifdef _WIN32
    HANDLE submitter = CreateThread(NULL, 0, bulk_worker, guest, 0, NULL);
    assert(submitter);
#else
    pthread_t submitter, reader;
    assert(!pthread_create(&submitter, NULL, bulk_worker, guest));
#endif
    while (!__atomic_load_n(&bulk_entered, __ATOMIC_ACQUIRE)) {}
#ifdef _WIN32
    HANDLE reader = CreateThread(NULL, 0, bulk_worker, NULL, 0, NULL);
    assert(reader);
#else
    assert(!pthread_create(&reader, NULL, bulk_worker, NULL));
#endif
    PmWait waiter;
    while (!pm_waits(&waiter, 1)) assert(!__atomic_load_n(&bulk_second_done, __ATOMIC_ACQUIRE));
    assert(!gr64(216)); /* An unrelated access outside [128, 208) proceeds during bulk readback. */
    assert(!__atomic_load_n(&bulk_second_done, __ATOMIC_ACQUIRE));
    __atomic_store_n(&bulk_paused, 0, __ATOMIC_RELEASE);
#ifdef _WIN32
    assert(WaitForSingleObject(submitter, INFINITE) == WAIT_OBJECT_0);
    assert(WaitForSingleObject(reader, INFINITE) == WAIT_OBJECT_0);
    CloseHandle(submitter);
    CloseHandle(reader);
#else
    assert(!pthread_join(submitter, NULL) && !pthread_join(reader, NULL));
#endif
    assert(bulk_calls == 1 && !g_own_watch_any);
}

static void lazy_publish_exact_supersede(void) {
    memset(guest, 0, sizeof guest);
    OwnWatchSpan* newly = NULL;
    size_t newly_cap = 0;
    OwnWatchLiveSpan* snap = NULL;
    size_t snap_cap = 0;

    /* Frame 1 publishes 1,000 disjoint spans lazily (0 landings, all 1,000 reported as new). */
    const unsigned calls_before = calls;
    own_watch_begin();
    for (int i = 999; i >= 0; i--)
        own_watch_write(4096u + (u64)i * 8u, 4u, 0x100000u + (u64)i * 8u, land, guest);
    size_t new_n = own_watch_publish(10u, &newly, &newly_cap);
    assert(new_n == 1000 && calls == calls_before && g_own_watch_any);
    assert(own_watch_snapshot_live(&snap, &snap_cap) == 1000);
    own_watch_refresh_wseen(newly, new_n, 10u, 11u);
    assert(own_watch_snapshot_live(&snap, &snap_cap) == 1000 && snap[0].wseen == 11u);

    /* Frames 2..5 republish the exact same 1,000 spans: 0 new spans, bounded at 1,000 nodes. */
    for (u32 f = 2; f <= 5; f++) {
        own_watch_begin();
        for (int i = 0; i < 1000; i++)
            own_watch_write(4096u + (u64)i * 8u, 4u, 0x100000u + (u64)i * 8u, land, guest);
        new_n = own_watch_publish(10u + f, &newly, &newly_cap);
        assert(new_n == 0 && calls == calls_before);
        assert(own_watch_snapshot_live(&snap, &snap_cap) == 1000 && snap[0].wseen == 10u + f);
    }

    /* Unrelated acquire hits region filter without landing; exact drop checks wseen. */
    own_watch_acquire(0x4000000u, 64u);
    assert(calls == calls_before);
    assert(!own_watch_drop_exact(4096u, 4u, 0x100000u, 999u));
    assert(own_watch_drop_exact(4096u, 4u, 0x100000u, 15u));
    assert(own_watch_snapshot_live(&snap, &snap_cap) == 999);

    /* Drop remaining 999 spans cleanly via exact drop so guest[256] is not touched. */
    for (size_t i = 1; i < 1000; i++)
        assert(own_watch_drop_exact(4096u + (u64)i * 8u, 4u, 0x100000u + (u64)i * 8u, 15u));
    assert(!g_own_watch_any && own_watch_snapshot_live(&snap, &snap_cap) == 0);
    free(newly);
    free(snap);
}

static void lazy_publish_cross_gva_alias(void) {
    /* Publish A=[16,24) gva=0x4000 and B=[20,28) gva=0x5000, then overwrite A in a second
       lazy publish. live_has_alias must move A to live.tail instead of refreshing in place. */
    memset(guest, 0, sizeof guest);
    memset(clean, 0, sizeof clean);
    OwnWatchSpan* newly = NULL;
    size_t newly_cap = 0;

    own_watch_begin();
    own_watch_write(16, 8, 0x4000, land, guest);
    own_watch_write(20, 8, 0x5000, land, guest);
    assert(own_watch_publish(20u, &newly, &newly_cap) == 2 && g_own_watch_any);

    own_watch_begin();
    own_watch_write(16, 8, 0x4000, land, guest);
    assert(own_watch_publish(21u, &newly, &newly_cap) == 1 && g_own_watch_any);

    /* Partial acquire on [20, 24) must land B first and second A last so A wins at [20..23]. */
    own_watch_flush();
    assert(!g_own_watch_any);
    assert(guest[16] == 4 && guest[19] == 4 && guest[20] == 4 && guest[23] == 4);
    assert(guest[24] == 5 && guest[27] == 5);
    free(newly);
}

int main(void) {
    partial_access();
    submission();
    concurrent_access();
    bulk_disjoint_and_coalesce();
    bulk_cross_gva_alias_fallback();
    bulk_live_and_empty_paths();
    bulk_concurrent_access();
    lazy_publish_exact_supersede();
    lazy_publish_cross_gva_alias();
    return 0;
}
