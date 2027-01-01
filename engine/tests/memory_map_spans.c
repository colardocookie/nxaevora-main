/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The hook of a guest CPU mapping change: the ranges each mem.c caller gives, and that the landing the hook starts
   runs before the copy (T3, T4, T8, T10). The host is the test's: only address space is reserved, committed on
   demand; the alias pool is off, so views are copies as on Windows. */
#include "nx/gpu/gpu.h"
#include "nx/hle/hle.h"
#include "nx/hle/kernel/kernel_int.h"
#include "nx/memory/own.h"
#include "nx/runtime/clock.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#define MIB (1ull << 20)
static unsigned checks;

static void test_fail(const char* expr, int line) {
    fprintf(stderr, "memory_map_spans.c:%d: %s\n", line, expr);
    exit(1);
}
#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(expr)) test_fail(#expr, __LINE__);                                                                       \
    } while (0)

/* Real mutex mode enabled for Wave 18-B T1 concurrent mem_perm_check + mem_set_state TSan stress. */
static int g_real_mem_lock;
#ifdef _WIN32
static CRITICAL_SECTION g_test_mem_lk;
#else
static pthread_mutex_t g_test_mem_lk = PTHREAD_MUTEX_INITIALIZER;
#endif
void pm_init(PMutex* m) { (void)m; }
void pm_lock(PMutex* m) {
    (void)m;
    if (!g_real_mem_lock) return;
#ifdef _WIN32
    EnterCriticalSection(&g_test_mem_lk);
#else
    pthread_mutex_lock(&g_test_mem_lk);
#endif
}
void pm_unlock(PMutex* m) {
    (void)m;
    if (!g_real_mem_lock) return;
#ifdef _WIN32
    LeaveCriticalSection(&g_test_mem_lk);
#else
    pthread_mutex_unlock(&g_test_mem_lk);
#endif
}
void pm_lock_announce(PMutex* m, const char* name) { (void)m, (void)name; }
void pm_wait_note(const void* m, const void* at, int cond) { (void)m, (void)at, (void)cond; }

/* Commit and decommit use whole host pages, including 16 KiB pages on Apple silicon. */
u64 plat_vm_page(void) {
#ifdef _WIN32
    return 0x1000;
#else
    long page = sysconf(_SC_PAGESIZE);
    CHECK(page > 0);
    return (u64)page;
#endif
}
/* address space reserved only, a page aligned run; committed on demand and zero again after a decommit */
static u8* reservation;
#ifndef _WIN32
static u64 reservation_size;
#endif
u8* plat_vm_reserve(u64 size) {
#ifdef _WIN32
    void* p = VirtualAlloc(NULL, (SIZE_T)size, MEM_RESERVE, PAGE_NOACCESS);
    if (!p) {
        errno = ENOMEM;
        return NULL;
    }
#else
    void* p = mmap(NULL, (size_t)size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        errno = ENOMEM;
        return NULL;
    }
    reservation_size = size;
#endif
    reservation = (u8*)p;
    return reservation;
}
int plat_vm_commit(u8* p, u64 size) {
#ifdef _WIN32
    return VirtualAlloc(p, (SIZE_T)size, MEM_COMMIT, PAGE_READWRITE) ? 0 : -1;
#else
    return mprotect(p, (size_t)size, PROT_READ | PROT_WRITE);
#endif
}
void plat_vm_decommit(u8* p, u64 size) {
#ifdef _WIN32
    if (!VirtualFree(p, (SIZE_T)size, MEM_DECOMMIT)) abort();
#else
#if defined(__linux__)
    if (madvise(p, (size_t)size, MADV_DONTNEED) || mprotect(p, (size_t)size, PROT_NONE)) abort();
#else
    if (mmap(p, (size_t)size, PROT_NONE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED) abort();
#endif
#endif
}
/* no alias pool here: views are copies (memory_alias tests the pool) */
int plat_alias_init(u64 size) {
    (void)size;
    return -1;
}
int plat_alias_map(u8* p, u64 off, u64 size) {
    (void)p, (void)off, (void)size;
    return -1;
}
int plat_alias_unmap(u8* p, u64 size) {
    (void)p, (void)size;
    return -1;
}
int plat_alias_write(u64 off, const void* src, u64 size) {
    (void)off, (void)src, (void)size;
    return -1;
}
int plat_alias_read(u64 off, void* dst, u64 size) {
    (void)off, (void)dst, (void)size;
    return -1;
}
void plat_alias_free(u64 off, u64 size) { (void)off, (void)size; }
u8* plat_alias_host(u64 off, u64 size) {
    (void)off, (void)size;
    return NULL;
}
void plat_alias_host_free(u8* p, u64 size) { (void)p, (void)size; }
/* memory/own.c's calls: nothing is GPU-owned here */
void own_acquire(u64 addr, u64 size) { (void)addr, (void)size; }
void own_acquire_pages(u64 addr, u64 size) { own_acquire(addr, size); }
void own_drop(u64 addr, u64 size) { (void)addr, (void)size; }
u32 own_lookup(u64 addr, u64 size, OwnRange* out, u32 max) {
    (void)addr, (void)size, (void)out, (void)max;
    return 0;
}
void plat_freeze(u8* p, u64 size) { (void)p, (void)size; }
void plat_thaw(void) {}
static int mapping_depth;
void gpu_mem_changed(u64 a, u64 size) {
    (void)a, (void)size;
    CHECK(mapping_depth == 0);
}

/* the hook: one begin, one end, the site and the spans of each change; the action runs at the begin */
#define MAP_REC_MAX 4
static struct {
    unsigned begins, ends;
    u64 gva, size;
    int full, ncpu, site;
    GuestSpan cpu[MAP_REC_MAX];
} map_rec;
static void (*map_action)(const GpuMapChange*);
static void map_rec_clear(void) {
    memset(&map_rec, 0, sizeof map_rec);
    CHECK(mapping_depth == 0);
}
static void map_rec_none(void) { CHECK(map_rec.begins == 0 && map_rec.ends == 0 && mapping_depth == 0); }
static void map_rec_expect(int full, int ncpu, int site) {
    CHECK(map_rec.begins == 1 && map_rec.ends == 1 && mapping_depth == 0); /* one begin, then one end */
    CHECK(map_rec.gva == 0 && map_rec.size == 0 && map_rec.full == full && map_rec.ncpu == ncpu && map_rec.site == site);
}
static void map_rec_span(int i, u64 addr, u64 size) {
    CHECK(map_rec.cpu[i].addr == addr && map_rec.cpu[i].size == size);
}
static void mapping_begin(const GpuMapChange* ch) {
    CHECK(ch != NULL && ch->gva == 0 && ch->size == 0 && ch->full == 1);
    CHECK(mapping_depth == 0);
    map_rec.begins++;
    map_rec.gva = ch->gva;
    map_rec.size = ch->size;
    map_rec.full = ch->full;
    map_rec.ncpu = ch->ncpu;
    map_rec.site = ch->site;
    CHECK(ch->ncpu >= 0 && ch->ncpu <= MAP_REC_MAX);
    if (ch->ncpu > 0) {
        CHECK(ch->cpu != NULL);
        for (int i = 0; i < ch->ncpu; i++) map_rec.cpu[i] = ch->cpu[i];
    }
    if (map_action) map_action(ch);
    mapping_depth++;
}
static void mapping_end(void) {
    CHECK(mapping_depth == 1); /* the end comes after its begin */
    mapping_depth--;
    map_rec.ends++;
}
void (*g_gpu_mapping_begin)(const GpuMapChange*);
void (*g_gpu_mapping_end)(void);
void logf_(int level, const char* fmt, ...) {
    (void)level;
    (void)fmt;
}
void fatal(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    abort();
}
u64 plat_ns(void) { return 1; }
u64 guest_ticks(void) { return 1; }
int kthread_live_count(void) { return 1; }
KObj* h_get_ref(u32 h, int type) {
    (void)h, (void)type;
    return NULL;
}
void kobj_ref(KObj* o) { (void)o; }
void kobj_unref(KObj* o) { (void)o; }

static void base_process(void) {
    CHECK(g_heap_size == 0 && g_phys_mapped == 0);
    g_settings.memory_gb = 0;
    g_code_memory = 55 * MIB;
    g_main_stack_size = MIB;
    g_hle.kernel.sysres_size = 0;
    g_heap_max = 0;
}

/* T3, T4: the hook recorder copies the spans; the landing action writes at the hook call, so the copy that follows
   it shows the order */
static u64 act_addr, act_value;
static void map_action_write(const GpuMapChange* ch) {
    (void)ch;
    gw32(act_addr, (u32)act_value);
}
#if SNX_ASAGIRI_WATCH
static int land_gpu_write(void* ctx, u64 gpu, u64 cpu, u64 size) {
    CHECK(map_rec.begins == 0 && mapping_depth == 0);
    CHECK(ctx == GP(cpu) && gpu == 0x1234 && size == 4);
    CHECK(mem_mapped_run(cpu, size) == size);
    gw32(cpu, 0xAAAABBCC);
    return 1;
}
#endif
static void test_copy_landing(void) {
    const u64 src = HEAP_BASE + 0x10000, dst = STACK_BASE + 0x40000, back = HEAP_BASE + 0x20000;
    const u64 size = 0x2000;
    CHECK(mem_map(src, size, MS_NORMAL, PERM_RW) == 0);
    gw32(src, 0x11111111);
    /* T3: the source range of mem_alias_map has a held result: the copy at the hook call reaches dst */
    map_rec_clear();
    act_addr = src, act_value = 0x5A5A5A5A;
    map_action = map_action_write;
#if SNX_ASAGIRI_WATCH
    /* A GPU-written word in the source has to reach even a copy-backed
       alias. The new address itself has no watch. */
    own_watch_write(src + 12, 4, 0x1234, land_gpu_write, GP(src + 12));
#endif
    CHECK(mem_alias_map(dst, src, size, MS_STACK, PERM_RW) == 0);
    map_action = NULL;
    map_rec_expect(1, 2, MAP_SITE_ALIAS_MAP);
    map_rec_span(0, dst, size);
    map_rec_span(1, src, size);
    CHECK(gr32(src) == 0x5A5A5A5A && gr32(dst) == 0x5A5A5A5A);
#if SNX_ASAGIRI_WATCH
    CHECK(!g_own_watch_any && gr32(dst + 12) == 0xAAAABBCC);
#endif
    /* T4: a held result on dst lands before dst is copied over back */
    CHECK(mem_map(back, size, MS_NORMAL, PERM_RW) == 0);
    map_rec_clear();
    act_addr = dst, act_value = 0x6B6B6B6B;
    map_action = map_action_write;
    CHECK(mem_alias_unmap(dst, size, back) == 0);
    map_action = NULL;
    map_rec_expect(1, 2, MAP_SITE_ALIAS_UNMAP);
    map_rec_span(0, dst, size);
    map_rec_span(1, back, size);
    CHECK(gr32(back) == 0x6B6B6B6B);
    /* T4: a held result on back lands before the copy from dst overwrites it */
    CHECK(mem_map(dst, size, MS_STACK, PERM_RW) == 0);
    gw32(dst, 0x33333333);
    map_rec_clear();
    act_addr = back, act_value = 0x7C7C7C7C;
    map_action = map_action_write;
    CHECK(mem_alias_unmap(dst, size, back) == 0);
    map_action = NULL;
    map_rec_expect(1, 2, MAP_SITE_ALIAS_UNMAP);
    map_rec_span(0, dst, size);
    map_rec_span(1, back, size);
    CHECK(gr32(back) == 0x33333333);
    CHECK(mem_unmap(back, size) == 0 && mem_unmap(src, size) == 0);
}

/* T10: the alias callers give the ranges of the design table */
static void test_alias_hook_spans(void) {
    const u64 src = HEAP_BASE + 0x40000, dst = STACK_BASE + 0x60000, size = 0x2000;
    map_rec_clear();
    CHECK(mem_map(src, size, MS_NORMAL, PERM_RW) == 0);
    map_rec_expect(1, 1, MAP_SITE_MAP);
    map_rec_span(0, src, size);
    map_rec_clear();
    CHECK(mem_alias_begin(src, size) == 0);
    map_rec_expect(1, 1, MAP_SITE_ALIAS_BEGIN);
    map_rec_span(0, src, size);
    map_rec_clear();
    CHECK(mem_alias_map(dst, src, size, MS_STACK, PERM_RW) == 0);
    map_rec_expect(1, 2, MAP_SITE_ALIAS_MAP);
    map_rec_span(0, dst, size);
    map_rec_span(1, src, size);
    map_rec_clear();
    CHECK(mem_alias_unmap(dst, size, src) == 0);
    map_rec_expect(1, 2, MAP_SITE_ALIAS_UNMAP);
    map_rec_span(0, dst, size);
    map_rec_span(1, src, size);
    map_rec_clear();
    CHECK(mem_alias_map(dst, src, size, MS_STACK, PERM_RW) == 0);
    map_rec_clear();
    CHECK(mem_alias_unmap(dst, size, 0) == 0);
    map_rec_expect(1, 1, MAP_SITE_ALIAS_UNMAP);
    map_rec_span(0, dst, size);
    map_rec_clear();
    mem_alias_end(src, size);
    map_rec_expect(1, 1, MAP_SITE_ALIAS_END);
    map_rec_span(0, src, size);
    map_rec_clear();
    CHECK(mem_unmap(src, size) == 0);
    map_rec_expect(1, 1, MAP_SITE_UNMAP);
    map_rec_span(0, src, size);
}

/* T8, T9, T10: the hook sees the ranges of mem.c's callers, the heap's span, and a full change where no range is
   known */
static void test_map_hook_spans(void) {
    const u64 map_addr = ALIAS_BASE + 0x600000, phys_addr = ALIAS_BASE + 0x700000, pool_addr = ALIAS_BASE + 0x800000;
    base_process();
    map_rec_clear();
    CHECK(mem_map(map_addr, 0x2000, MS_SHARED, PERM_RW) == 0);
    map_rec_expect(1, 1, MAP_SITE_MAP);
    map_rec_span(0, map_addr, 0x2000);
    map_rec_clear();
    CHECK(mem_unmap(map_addr, 0x2000) == 0);
    map_rec_expect(1, 1, MAP_SITE_UNMAP);
    map_rec_span(0, map_addr, 0x2000);
    map_rec_clear();
    CHECK(mem_map_physical(phys_addr, 0x2000, mem_total()) == 0);
    map_rec_expect(1, 1, MAP_SITE_MAP_PHYSICAL);
    map_rec_span(0, phys_addr, 0x2000);
    map_rec_clear();
    CHECK(mem_unmap_physical(phys_addr, 0x2000) == 0);
    map_rec_expect(1, 1, MAP_SITE_UNMAP_PHYSICAL);
    map_rec_span(0, phys_addr, 0x2000);
    /* T8: the heap span from HEAP_BASE + min(size, heap size now) to HEAP_BASE + HEAP_SIZE */
    map_rec_clear();
    CHECK(mem_heap_set(0x4000, mem_total()) == 0);
    map_rec_expect(1, 1, MAP_SITE_HEAP_SET);
    map_rec_span(0, HEAP_BASE, HEAP_SIZE);
    map_rec_clear();
    CHECK(mem_heap_set(0x2000, mem_total()) == 0); /* shrink */
    map_rec_expect(1, 1, MAP_SITE_HEAP_SET);
    map_rec_span(0, HEAP_BASE + 0x2000, HEAP_SIZE - 0x2000);
    map_rec_clear();
    CHECK(mem_heap_set(0x4000, mem_total()) == 0); /* grow: the old size is the start */
    map_rec_expect(1, 1, MAP_SITE_HEAP_SET);
    map_rec_span(0, HEAP_BASE + 0x2000, HEAP_SIZE - 0x2000);
    map_rec_clear();
    CHECK(mem_heap_set(0x4000, mem_total()) == 0); /* early return: no hook call */
    map_rec_none();
    map_rec_clear();
    CHECK(mem_heap_set(0, mem_total()) == 0);
    map_rec_expect(1, 1, MAP_SITE_HEAP_SET);
    map_rec_span(0, HEAP_BASE, HEAP_SIZE);
    /* T10: a pool map gives no range (the pool is needed: full) */
    map_rec_clear();
    CHECK(mem_map_pool(pool_addr, 0, 0x1000, MS_SHARED, PERM_RW) == MEM_NOMEM);
    map_rec_expect(1, 0, MAP_SITE_MAP_POOL);
    map_rec_clear();
    CHECK(mem_unmap_pool(pool_addr, 0, 0x1000, MS_SHARED) == MEM_BADSTATE);
    map_rec_expect(1, 0, MAP_SITE_UNMAP_POOL);
}

/* T9, T10: a code view gives no range, as its base is not known before the lock */
static void test_code_hook_spans(void) {
    MemCodeMap m = {0, HEAP_BASE + 0x20000, 0x3000, HEAP_BASE + 0x40000, 0x2000};
    base_process();
    CHECK(mem_map(m.source, m.size, MS_NORMAL, PERM_RW) == 0);
    CHECK(mem_map(m.bss, m.bss_size, MS_NORMAL, PERM_RW) == 0);
    gw32(m.source, 0x4E524F30);
    map_rec_clear();
    CHECK(mem_map_code(&m) == 0 && m.base);
    map_rec_expect(1, 0, MAP_SITE_MAP_CODE);
    CHECK(gr32(m.base) == 0x4E524F30);
    map_rec_clear();
    CHECK(mem_unmap_code(&m) == 0);
    map_rec_expect(1, 0, MAP_SITE_UNMAP_CODE);
    CHECK(mem_unmap(m.source, m.size) == 0 && mem_unmap(m.bss, m.bss_size) == 0);
}

typedef struct {
    u64 base;
    int* stop;
} W18PermCtx;

#ifdef _WIN32
static DWORD WINAPI w18_perm_reader_thread(LPVOID arg) {
#else
static void* w18_perm_reader_thread(void* arg) {
#endif
    const W18PermCtx* c = arg;
    for (int i = 0; i < 1000; i++) {
        (void)mem_perm_check(c->base, 0x1000, PERM_R);
        (void)mem_perm_check(c->base + 0x1000, 0x1000, PERM_W);
        (void)mem_perm_check(c->base, 0x2000, PERM_RW);
    }
    return 0;
}

/* Wave 18-B T1: mem_perm_check lock-free TLS, multi-block perms, perm downgrade invalidation (kills M1), TSan stress. */
static void test_wave18_mem_perm_check(void) {
    base_process();
    const u64 b0 = HEAP_BASE + 0x80000;
    const u64 b1 = b0 + 0x2000;
    /* Out-of-bounds / null / unmapped checks. */
    CHECK(!mem_perm_check(0, 4, PERM_R));
    CHECK(mem_perm_check(b0, 0, PERM_R));
    CHECK(!mem_perm_check(AS_END, 4, PERM_R));
    CHECK(!mem_perm_check(b0, 0x1000, PERM_R));

    /* Map [b0, b0+0x2000) RW and [b1, b1+0x2000) R-only; verify single & multi-block perm checks + TLS hits. */
    CHECK(mem_map(b0, 0x2000, MS_NORMAL, PERM_RW) == 0);
    CHECK(mem_map(b1, 0x2000, MS_NORMAL, PERM_R) == 0);
    CHECK(mem_perm_check(b0, 0x2000, PERM_R) == 1);
    CHECK(mem_perm_check(b0, 0x2000, PERM_W) == 1);
    CHECK(mem_perm_check(b0, 0x2000, PERM_RW) == 1);
    CHECK(mem_perm_check(b0, 0x4000, PERM_R) == 1);
    CHECK(mem_perm_check(b0, 0x4000, PERM_W) == 0); /* 2nd block lacks PERM_W */
    CHECK(mem_perm_check(b1, 0x2000, PERM_R) == 1);
    CHECK(mem_perm_check(b1, 0x2000, PERM_W) == 0);

    /* Prime TLS cache on b0 with PERM_RW, then downgrade b0 to PERM_R via mem_set_state (kills M1!). */
    CHECK(mem_perm_check(b0, 0x1000, PERM_RW) == 1);
    CHECK(mem_set_state(b0, 0x2000, MS_NORMAL, PERM_R) == 0);
    CHECK(mem_perm_check(b0, 0x1000, PERM_W) == 0);
    CHECK(mem_perm_check(b0, 0x1000, PERM_R) == 1);

    /* Restore RW and verify unmap invalidates TLS immediately. */
    CHECK(mem_set_state(b0, 0x2000, MS_NORMAL, PERM_RW) == 0);
    CHECK(mem_perm_check(b0, 0x1000, PERM_RW) == 1);
    CHECK(mem_unmap(b0, 0x2000) == 0);
    CHECK(mem_perm_check(b0, 0x1000, PERM_R) == 0);
    CHECK(mem_unmap(b1, 0x2000) == 0);

    /* 4-thread concurrent mem_perm_check + mem_set_state stress under TSan. */
    CHECK(mem_map(b0, 0x2000, MS_NORMAL, PERM_RW) == 0);
#ifdef _WIN32
    InitializeCriticalSection(&g_test_mem_lk);
#endif
    g_real_mem_lock = 1;
    int stop = 0;
    W18PermCtx ctx = {b0, &stop};
#ifdef _WIN32
    HANDLE th[3];
    for (int i = 0; i < 3; i++) {
        th[i] = CreateThread(NULL, 0, w18_perm_reader_thread, &ctx, 0, NULL);
        CHECK(th[i] != NULL);
    }
    for (int r = 0; r < 200; r++) {
        CHECK(mem_set_state(b0, 0x2000, MS_NORMAL, (r & 1) ? PERM_RW : PERM_R) == 0);
    }
    for (int i = 0; i < 3; i++) {
        WaitForSingleObject(th[i], INFINITE);
        CloseHandle(th[i]);
    }
    g_real_mem_lock = 0;
    DeleteCriticalSection(&g_test_mem_lk);
#else
    pthread_t th[3];
    for (int i = 0; i < 3; i++) CHECK(!pthread_create(&th[i], NULL, w18_perm_reader_thread, &ctx));
    for (int r = 0; r < 200; r++) {
        CHECK(mem_set_state(b0, 0x2000, MS_NORMAL, (r & 1) ? PERM_RW : PERM_R) == 0);
    }
    for (int i = 0; i < 3; i++) CHECK(!pthread_join(th[i], NULL));
    g_real_mem_lock = 0;
#endif
    CHECK(mem_unmap(b0, 0x2000) == 0);
}

int main(void) {
    hle_init();
    mem_init();
    g_gpu_mapping_begin = mapping_begin;
    g_gpu_mapping_end = mapping_end;
    test_copy_landing();
    test_alias_hook_spans();
    test_map_hook_spans();
    test_code_hook_spans();
    test_wave18_mem_perm_check();
    CHECK(mapping_depth == 0);
    g_gpu_mapping_begin = NULL;
    g_gpu_mapping_end = NULL;
#ifdef _WIN32
    CHECK(VirtualFree(reservation, 0, MEM_RELEASE) != 0);
#else
    CHECK(munmap(reservation, reservation_size) == 0);
#endif
    printf("memory map spans: %u checks passed\n", checks);
    return 0;
}
