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

int main(void) {
    partial_access();
    submission();
    concurrent_access();
    return 0;
}
