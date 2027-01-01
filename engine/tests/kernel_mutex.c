/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Priority inheritance in the kernel's mutex arbitration (sync.c), as the console's kernel does it: a mutex's owner
   runs at the best priority among its waiters, up a chain of owners that wait on mutexes themselves, until the mutex
   is handed over. The rest of the kernel is stubbed: a wait returns at once with the thread still queued, so each
   step's priorities can be read */
#include "nx/hle/kernel/sync.c"
#include "nx/hle/hle.c"
#include <stdarg.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

u8* g_mem;
u64 g_as_size = AS_MAX; /* the reservation's size, mem.c's, which this test does not link */
static int g_real_klock;
static unsigned g_klock_calls; /* W21-B2: counts pm_lock calls, so the svc_wait_addr fast path is observable */
#ifdef _WIN32
static CRITICAL_SECTION g_test_klock;
static CONDITION_VARIABLE g_test_kcv;
#else
static pthread_mutex_t g_test_klock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_test_kcv = PTHREAD_COND_INITIALIZER;
#endif
void pm_lock(PMutex* m) {
    (void)m;
    __atomic_fetch_add(&g_klock_calls, 1u, __ATOMIC_RELAXED);
    if (!g_real_klock) return;
#ifdef _WIN32
    EnterCriticalSection(&g_test_klock);
#else
    pthread_mutex_lock(&g_test_klock);
#endif
}
void pm_unlock(PMutex* m) {
    (void)m;
    if (!g_real_klock) return;
#ifdef _WIN32
    LeaveCriticalSection(&g_test_klock);
#else
    pthread_mutex_unlock(&g_test_klock);
#endif
}
void logf_(int lvl, const char* fmt, ...) {
    (void)lvl;
    (void)fmt;
}
static unsigned timer_reads;
u64 plat_ns(void) {
    __atomic_fetch_add(&timer_reads, 1u, __ATOMIC_RELAXED);
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return f.QuadPart ? (u64)(((double)c.QuadPart * 1e9) / (double)f.QuadPart) : 0u;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
#endif
}
void kobj_ref(KObj* o) { (void)o; }
/* a restored thread's wait (sync_resume), which nothing here does */
const SnxArmModule* g_arm_mod;
u64 guest_ns(void) { return 0; }
KObj* kobj_at(u32 id) {
    (void)id;
    return NULL;
}
void kobj_unref(KObj* o) { (void)o; }
/* kernel.c's, for the threads a join waits on: signaled once exited */
int kobj_waitable(const KObj* o) { return o->type == KO_EVENT || o->type == KO_THREAD || o->type == KO_PROCESS; }
int kobj_signaled(const KObj* o) { return o->type == KO_THREAD && ((const KThread*)o)->state == 2; }
u32 kobj_id(const KObj* o) { return (u32)(size_t)o; } /* tells the test's objects apart */
void waiter_add(KObj* o, KThread* t) {
    (void)o;
    (void)t;
}
void waiter_del(KObj* o, KThread* t) {
    (void)o;
    (void)t;
}
static unsigned g_slept;
static u64 g_joining;
static KThread* g_ends[2]; /* the threads a join's sleep sees exit */
int sleep_nl(KThread* t, i64 timeout) {
    (void)timeout;
    if (g_real_klock) {
        const int core = __atomic_load_n(&t->on_core, __ATOMIC_ACQUIRE);
        const u32 saved_owner = (core >= 0 && core < NCORES)
                                    ? __atomic_exchange_n(&g_host.thread.core_owner_handle[core], 0u, __ATOMIC_ACQ_REL)
                                    : 0u;
        while (!__atomic_load_n(&t->woken, __ATOMIC_ACQUIRE)) {
#ifdef _WIN32
            SleepConditionVariableCS(&g_test_kcv, &g_test_klock, INFINITE);
#else
            pthread_cond_wait(&g_test_kcv, &g_test_klock);
#endif
        }
        if (saved_owner && core >= 0 && core < NCORES)
            __atomic_store_n(&g_host.thread.core_owner_handle[core], saved_owner, __ATOMIC_RELEASE);
        return 1;
    }
    g_slept++;
    g_joining = t->wait_tid;
    for (int i = 0; i < 2; i++)
        if (g_ends[i]) g_ends[i]->state = 2;
    return 1;
}
/* the word at g_watch when a thread is woken */
static u64 g_watch;
static u32 g_watched = ~0u;
void wake(KThread* t, int result) {
    t->wait_result = result;
    __atomic_store_n(&t->woken, 1, __ATOMIC_RELEASE);
    if (g_real_klock) {
#ifdef _WIN32
        WakeAllConditionVariable(&g_test_kcv);
#else
        pthread_cond_broadcast(&g_test_kcv);
#endif
        return;
    }
    if (g_watch) g_watched = snx_ld_le32(g_mem + g_watch);
}
void core_set_prio(KThread* t, int prio) { t->prio = prio; }

enum { SNX_KMT_THREADS = 6, SNX_KMT_HANDLE = 0x100 };
/* the threads are the pool's first slots, where the kernel's lists find them (kt_at) */
#define snx_kmt_thread (g_hle.thread.threads)
KObj* h_get_nl(u32 h) {
    u32 i = h - SNX_KMT_HANDLE;
    return i < SNX_KMT_THREADS ? &snx_kmt_thread[i].o : NULL;
}
static u32 handle(KThread* t) { return SNX_KMT_HANDLE + (u32)(t - snx_kmt_thread); }
/* ends once the waiter sleeps, like a joined thread */

static unsigned checks, failures;
#define CHECK(expr, ...)                                                                                               \
    do {                                                                                                               \
        __atomic_fetch_add(&checks, 1u, __ATOMIC_RELAXED);                                                             \
        if (!(expr)) {                                                                                                 \
            __atomic_fetch_add(&failures, 1u, __ATOMIC_RELAXED);                                                       \
            fprintf(stderr, "kernel_mutex.c:%d: %s: ", __LINE__, #expr);                                               \
            fprintf(stderr, __VA_ARGS__);                                                                              \
            fputc('\n', stderr);                                                                                       \
        }                                                                                                              \
    } while (0)

/* the priorities the cases start from */
static const int start_prio[] = {46, 44, 45, 40, 50, 30};
/* fresh threads at these base priorities, nobody waiting */
static KThread* reset(const int* prio) {
    memset(snx_kmt_thread, 0, sizeof snx_kmt_thread);
    memset(g_mem, 0, 0x1000);
    g_hle.sync.mwait = 0;
    for (int i = 0; i < SNX_KMT_THREADS; i++) {
        snx_kmt_thread[i].o.type = KO_THREAD;
        snx_kmt_thread[i].prio = snx_kmt_thread[i].base_prio = prio[i];
    }
    return snx_kmt_thread;
}
/* guest words are little-endian, as sync.c reads and writes them */
static u32 word(u64 addr) { return snx_ld_le32(g_mem + addr); }
/* t blocks on the mutex at addr, which owner holds: the word names owner with the waiters bit, as the SDK leaves it
   before it asks the kernel */
static void lock(KThread* t, KThread* owner, u64 addr) {
    u32 v = handle(owner) | HANDLE_WAIT;
    snx_st_le32(g_mem + addr, v);
    CHECK(svc_arbitrate_lock(t, handle(owner), addr, handle(t)) == 0, "lock");
}

void pm_init(PMutex* m) { (void)m; }

/* Wave 17-B T1: cross-core adaptive spin in svc_arbitrate_lock + 4-thread TSan stress. */
typedef struct {
    KThread* self;
    u64 addr;
    u32 owner_handle;
    u32 self_handle;
    int rounds;
    int* phase;
    int* shared_counter;
} W17SpinCtx;

#ifdef _WIN32
static DWORD WINAPI w17_spin_owner_thread(LPVOID arg) {
#else
static void* w17_spin_owner_thread(void* arg) {
#endif
    W17SpinCtx* c = arg;
    for (int r = 1; r <= c->rounds; r++) {
        word_store(uword(c->addr), c->owner_handle | HANDLE_WAIT);
        __atomic_store_n(c->phase, r * 3 - 2, __ATOMIC_RELEASE);
        while (__atomic_load_n(c->phase, __ATOMIC_ACQUIRE) < r * 3 - 1) kernel_cpu_pause();
        for (int p = 0; p < (r & 7); p++) kernel_cpu_pause();
        CHECK(svc_arbitrate_unlock(c->addr) == 0, "w17 spin unlock round %d", r);
        while (__atomic_load_n(c->phase, __ATOMIC_ACQUIRE) < r * 3) kernel_cpu_pause();
    }
    return 0;
}

#ifdef _WIN32
static DWORD WINAPI w17_bounce_thread(LPVOID arg) {
#else
static void* w17_bounce_thread(void* arg) {
#endif
    W17SpinCtx* c = arg;
    u32* wp = uword(c->addr);
    const u32 me = c->self_handle;
    for (int i = 0; i < c->rounds; i++) {
        for (;;) {
            u32 cur = 0;
            if (word_cas(wp, &cur, me, 0)) break;
            if ((cur & ~HANDLE_WAIT) == me) break;
            if (!(cur & HANDLE_WAIT)) {
                if (!word_cas(wp, &cur, cur | HANDLE_WAIT, 0)) continue;
            }
            CHECK(svc_arbitrate_lock(c->self, cur & ~HANDLE_WAIT, c->addr, me) == 0, "bounce lock");
        }
        /* Non-atomic increment: TSan catches any mutual-exclusion failure immediately. */
        (*c->shared_counter)++;
        u32 expected = me;
        if (!word_cas(wp, &expected, 0u, 0)) CHECK(svc_arbitrate_unlock(c->addr) == 0, "bounce unlock");
    }
    return 0;
}

static void test_wave17_kernel_spin(void) {
    enum { SNX_KMT_SPIN_M = 0x600 };
    int bad = 0;
    CHECK(kernel_spin_parse(NULL, &bad) == 0 && !bad, "parse NULL");
    CHECK(kernel_spin_parse("", &bad) == 0 && !bad, "parse empty");
    CHECK(kernel_spin_parse("0", &bad) == 0 && !bad, "parse 0");
    CHECK(kernel_spin_parse("1", &bad) == 1 && !bad, "parse 1");
    CHECK(kernel_spin_parse("2", &bad) == 0 && bad, "parse invalid 2");
    CHECK(kernel_spin_parse("yes", &bad) == 0 && bad, "parse invalid yes");
    /* W21-B2 (GW4): every value 0..64, plus garbage and overflow. Only 0 and odd values up to 31 are accepted. */
    for (int v = 0; v <= 64; v++) {
        char text[8];
        snprintf(text, sizeof text, "%d", v);
        const int got = kernel_spin_parse(text, &bad);
        const int ok = v == 0 || ((v & 1) && v <= 31);
        CHECK(ok ? (got == v && !bad) : (got == 0 && bad), "W21 parse %d -> %d bad=%d", v, got, bad);
        __atomic_store_n(&g_kernel_spin, ok ? v : 0, __ATOMIC_RELEASE);
        const int m = ok ? v : 0;
        CHECK(kernel_spin_on(KSPIN_NO_CORE) == ((m & 1) && !(m & 2)) &&
                  kernel_spin_on(KSPIN_NO_SLEEP) == ((m & 1) && !(m & 4)) &&
                  kernel_spin_on(KSPIN_NO_LOCK) == ((m & 1) && !(m & 8)) &&
                  kernel_spin_on(KSPIN_NO_ADDR) == ((m & 1) && !(m & 16)),
              "W21 site decode mask %d", m);
    }
    CHECK(kernel_spin_parse("1x", &bad) == 0 && bad, "parse invalid 1x");
    CHECK(kernel_spin_parse("-1", &bad) == 0 && bad, "parse invalid -1");
    CHECK(kernel_spin_parse("99999999999999999999", &bad) == 0 && bad, "parse overflow");
    __atomic_store_n(&g_kernel_spin, 0, __ATOMIC_RELEASE);

    /* T1(c) (kills M1): g_kernel_spin == 0 MUST disable lockless spin fast-path completely. */
    KThread* t = reset(start_prio);
    KThread *a = &t[0], *b = &t[1];
    memset(g_host.thread.core_owner_handle, 0, sizeof g_host.thread.core_owner_handle);
    __atomic_store_n(&a->on_core, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&b->on_core, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g_host.thread.core_owner_handle[0], handle(a), __ATOMIC_RELEASE);
    __atomic_store_n(&g_kernel_spin, 0, __ATOMIC_RELEASE);
    kernel_sync_profile_set(0);
    timer_reads = 0;
    CHECK(svc_wait_addr(b, SNX_KMT_SPIN_M, 0, 0, 0) == R_BADSTATE && !timer_reads, "GW5 profile off");
    kernel_sync_profile_set(1);
    CHECK(kernel_profile_slot(b) < 0, "unnamed thread");
    strcpy(b->name, "JobThread1");
    u64 prof[18] = {0};
    kernel_sync_profile_take(prof);
    snx_st_le32(g_mem + SNX_KMT_SPIN_M, handle(a)); /* unlocked/no waiters bit */
    CHECK(svc_arbitrate_lock(b, handle(a), SNX_KMT_SPIN_M, handle(b)) == 0, "T1(c) lock");
    kernel_sync_profile_take(prof);
    CHECK(prof[0] == 1 && prof[1] == 0 && prof[2] == 0,
          "T1(c) M1 guard: calls=%llu spin_hits=%llu sleeps=%llu", (unsigned long long)prof[0],
          (unsigned long long)prof[1], (unsigned long long)prof[2]);
    ThreadProfile extra;
    kernel_profile_take(&extra);
    CHECK(extra.threads[PROF_JOB1].svc_n == 1 && extra.threads[PROF_JOB1].svc_ns, "late job attribution");
    /* W21-B2 (GW4): mask 9 turns only the lock spin off, mask 23 keeps it on with every other site off. */
    for (int mask = 0; mask <= 31; mask += mask ? 2 : 1) {
        const int expected = mask && !(mask & 8);
        __atomic_store_n(&g_kernel_spin, mask, __ATOMIC_RELEASE);
        snx_st_le32(g_mem + SNX_KMT_SPIN_M, handle(a));
        kernel_sync_profile_take(prof);
        CHECK(svc_arbitrate_lock(b, handle(a), SNX_KMT_SPIN_M, handle(b)) == 0, "W21 lock mask %d", mask);
        kernel_sync_profile_take(prof);
        CHECK(prof[1] == (u64)expected, "W21 lock mask %d spin_hits=%llu", mask,
              (unsigned long long)prof[1]);
    }
    __atomic_store_n(&g_kernel_spin, 0, __ATOMIC_RELEASE);

    /* T1(b) (kills M2): owner parked or on same core MUST NOT spin and must enter sleep_nl + PI cleanly. */
    __atomic_store_n(&g_kernel_spin, 1, __ATOMIC_RELEASE);
    CHECK(sync_owner_on_other_core(handle(a), 0) == -1, "T1(b) same-core must return -1");
    CHECK(sync_owner_on_other_core(handle(a), 1) == 0, "T1(b) other-core must return 0");
    __atomic_store_n(&g_host.thread.core_owner_handle[0], 0u, __ATOMIC_RELEASE);
    CHECK(sync_owner_on_other_core(handle(a), 1) == -1, "T1(b) parked owner must return -1");
    kernel_sync_profile_take(prof);
    lock(b, a, SNX_KMT_SPIN_M);
    kernel_sync_profile_take(prof);
    CHECK(prof[0] == 1 && prof[1] == 0 && prof[2] == 1 && a->prio == 44,
          "T1(b) parked owner sleeps with PI: calls=%llu spin=%llu sleeps=%llu prio=%d",
          (unsigned long long)prof[0], (unsigned long long)prof[1], (unsigned long long)prof[2], a->prio);
    CHECK(svc_arbitrate_unlock(SNX_KMT_SPIN_M) == 0 && b->woken && word(SNX_KMT_SPIN_M) == handle(b),
          "T1(b) parked handover");

    /* T1(b) same-core owner check. */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    __atomic_store_n(&a->on_core, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&b->on_core, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g_host.thread.core_owner_handle[1], handle(a), __ATOMIC_RELEASE);
    kernel_sync_profile_take(prof);
    lock(b, a, SNX_KMT_SPIN_M);
    kernel_sync_profile_take(prof);
    CHECK(prof[0] == 1 && prof[1] == 0 && prof[2] == 1 && a->prio == 44, "T1(b) same-core sleeps with PI");
    CHECK(svc_arbitrate_unlock(SNX_KMT_SPIN_M) == 0 && b->woken, "T1(b) same-core handover");

    /* T1(a): g_kernel_spin == 1 cross-core spin hits + real concurrent lock/unlock handoff. */
#ifdef _WIN32
    InitializeCriticalSection(&g_test_klock);
    InitializeConditionVariable(&g_test_kcv);
#endif
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    memset(g_host.thread.core_owner_handle, 0, sizeof g_host.thread.core_owner_handle);
    __atomic_store_n(&a->on_core, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&b->on_core, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g_host.thread.core_owner_handle[0], handle(a), __ATOMIC_RELEASE);
    __atomic_store_n(&g_host.thread.core_owner_handle[1], handle(b), __ATOMIC_RELEASE);
    g_real_klock = 1;
    kernel_sync_profile_take(prof);
    /* Lockless already-unlocked fast-path hits spin_hits with 0 sleeps. */
    word_store(uword(SNX_KMT_SPIN_M), handle(a));
    CHECK(svc_arbitrate_lock(b, handle(a), SNX_KMT_SPIN_M, handle(b)) == 0, "T1(a) fast unlock");
    kernel_sync_profile_take(prof);
    CHECK(prof[0] == 1 && prof[1] == 1 && prof[2] == 0, "T1(a) fast-path spin_hit=1 sleeps=0");

    /* Concurrent cross-core unlock handoff across 400 rounds under real mutex/condvar. */
    int phase = 0;
    W17SpinCtx owner_ctx = {a, SNX_KMT_SPIN_M, handle(a), handle(a), 400, &phase, NULL};
#ifdef _WIN32
    HANDLE oth = CreateThread(NULL, 0, w17_spin_owner_thread, &owner_ctx, 0, NULL);
    CHECK(oth != NULL, "spawn T1(a) owner");
#else
    pthread_t oth;
    CHECK(!pthread_create(&oth, NULL, w17_spin_owner_thread, &owner_ctx), "spawn T1(a) owner");
#endif
    for (int r = 1; r <= owner_ctx.rounds; r++) {
        while (__atomic_load_n(&phase, __ATOMIC_ACQUIRE) < r * 3 - 2) kernel_cpu_pause();
        __atomic_store_n(&phase, r * 3 - 1, __ATOMIC_RELEASE);
        CHECK(svc_arbitrate_lock(b, handle(a), SNX_KMT_SPIN_M, handle(b)) == 0, "T1(a) lock round %d", r);
        __atomic_store_n(&phase, r * 3, __ATOMIC_RELEASE);
    }
#ifdef _WIN32
    WaitForSingleObject(oth, INFINITE);
    CloseHandle(oth);
#else
    pthread_join(oth, NULL);
#endif
    kernel_sync_profile_take(prof);
    CHECK(prof[0] == 400 && prof[3] == 400 && prof[1] >= 1,
          "T1(a) cross-core spin: calls=%llu spin_hits=%llu sleeps=%llu unlocks=%llu",
          (unsigned long long)prof[0], (unsigned long long)prof[1], (unsigned long long)prof[2],
          (unsigned long long)prof[3]);

    /* T1(d): 4-thread concurrent HOS mutex bounce stress (2,000 total lock/unlocks) under TSan. */
    t = reset(start_prio);
    memset(g_host.thread.core_owner_handle, 0, sizeof g_host.thread.core_owner_handle);
    word_store(uword(SNX_KMT_SPIN_M), 0u);
    int shared_counter = 0;
    W17SpinCtx bctx[4];
    for (int i = 0; i < 4; i++) {
        __atomic_store_n(&t[i].on_core, i, __ATOMIC_RELEASE);
        __atomic_store_n(&g_host.thread.core_owner_handle[i], handle(&t[i]), __ATOMIC_RELEASE);
        bctx[i] = (W17SpinCtx){&t[i], SNX_KMT_SPIN_M, 0u, handle(&t[i]), 500, NULL, &shared_counter};
    }
#ifdef _WIN32
    HANDLE bth[4];
    for (int i = 0; i < 4; i++) {
        bth[i] = CreateThread(NULL, 0, w17_bounce_thread, &bctx[i], 0, NULL);
        CHECK(bth[i] != NULL, "spawn T1(d) thread %d", i);
    }
    for (int i = 0; i < 4; i++) {
        WaitForSingleObject(bth[i], INFINITE);
        CloseHandle(bth[i]);
    }
#else
    pthread_t bth[4];
    for (int i = 0; i < 4; i++) CHECK(!pthread_create(&bth[i], NULL, w17_bounce_thread, &bctx[i]), "spawn T1(d) %d", i);
    for (int i = 0; i < 4; i++) pthread_join(bth[i], NULL);
#endif
    CHECK(shared_counter == 2000 && word(SNX_KMT_SPIN_M) == 0u && !g_hle.sync.mwait,
          "T1(d) 4-thread bounce: count=%d word=%x mwait=%u", shared_counter, word(SNX_KMT_SPIN_M), g_hle.sync.mwait);
    g_real_klock = 0;

    /* Wave 18-B T5 (kills M5): svc_wait_cv & svc_signal_cv populate out[5..7] when profiled, 0 when unprofiled. */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    memset(g_hle.sync.cvwait, 0, sizeof g_hle.sync.cvwait);
    kernel_sync_profile_take(prof);
    snx_st_le32(g_mem + SNX_KMT_SPIN_M, handle(b));
    CHECK(svc_wait_cv(b, SNX_KMT_SPIN_M, SNX_KMT_SPIN_M + 4, handle(b), -1) == 0, "T5 wait_cv");
    CHECK(svc_signal_cv(SNX_KMT_SPIN_M + 4, 1) == 0, "T5 signal_cv");
    kernel_sync_profile_take(prof);
    CHECK(prof[5] == 1 && prof[6] == 1, "T5 cv counters profiled: waits=%llu signals=%llu",
          (unsigned long long)prof[5], (unsigned long long)prof[6]);
    kernel_sync_profile_set(0);
    memset(g_hle.sync.cvwait, 0, sizeof g_hle.sync.cvwait);
    snx_st_le32(g_mem + SNX_KMT_SPIN_M, handle(b));
    CHECK(svc_wait_cv(b, SNX_KMT_SPIN_M, SNX_KMT_SPIN_M + 4, handle(b), -1) == 0, "T5 unprofiled wait_cv");
    CHECK(svc_signal_cv(SNX_KMT_SPIN_M + 4, 1) == 0, "T5 unprofiled signal_cv");
    kernel_sync_profile_take(prof);
    CHECK(prof[5] == 0 && prof[6] == 0 && prof[7] == 0, "T5 cv counters off");

    /* Wave 20-B T4: svc_wait_addr lockless fast-path + opt-in addr telemetry (prof[12..14]). */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    __atomic_store_n(&g_kernel_spin, 1, __ATOMIC_RELEASE);
    kernel_sync_profile_set(1);
    kernel_sync_profile_take(prof);
    snx_st_le32(g_mem + SNX_KMT_SPIN_M, 0u);
    CHECK(svc_wait_addr(b, SNX_KMT_SPIN_M, 2u, 1, -1) == R_BADSTATE, "T4 WaitIfEqual lockless fast-path");
    CHECK(svc_wait_addr(b, SNX_KMT_SPIN_M, 0u, 0, -1) == R_BADSTATE, "T4 WaitIfLessThan lockless fast-path");
    CHECK(svc_signal_addr(SNX_KMT_SPIN_M, 0u, 0, 1) == 0, "T4 signal_addr");
    kernel_sync_profile_take(prof);
    CHECK(prof[12] == 2u && prof[13] == 1u, "T4 addr telemetry: waits=%llu signals=%llu",
          (unsigned long long)prof[12], (unsigned long long)prof[13]);
    /* W21-B2 (GW4): the lockless fast path takes no klock, mask 17 forces the locked path. */
    for (int mask = 0; mask <= 31; mask += mask ? 2 : 1) {
        const int expected = mask && !(mask & 16) ? 0 : 2;
        __atomic_store_n(&g_kernel_spin, mask, __ATOMIC_RELEASE);
        __atomic_store_n(&g_klock_calls, 0u, __ATOMIC_RELAXED);
        CHECK(svc_wait_addr(b, SNX_KMT_SPIN_M, 2u, 1, -1) == R_BADSTATE, "W21 addr eq mask %d", mask);
        CHECK(svc_wait_addr(b, SNX_KMT_SPIN_M, 0u, 0, -1) == R_BADSTATE, "W21 addr lt mask %d", mask);
        CHECK(__atomic_load_n(&g_klock_calls, __ATOMIC_RELAXED) == (unsigned)expected,
              "W21 addr mask %d klock=%u", mask, __atomic_load_n(&g_klock_calls, __ATOMIC_RELAXED));
    }
    __atomic_store_n(&g_kernel_spin, 1, __ATOMIC_RELEASE);
    kernel_sync_profile_set(0);

    __atomic_store_n(&g_kernel_spin, 0, __ATOMIC_RELEASE);
    memset(g_host.thread.core_owner_handle, 0, sizeof g_host.thread.core_owner_handle);
#ifdef _WIN32
    DeleteCriticalSection(&g_test_klock);
#endif
}

static WDiag diag;
static unsigned waker_index(void) { return 0; }
static uint64_t test_clock(void) { static uint64_t n; return ++n; }
static KThread* absent(void) { return NULL; }
static const char* sdk_result;
static int fake_sdk(const KThread* t, char* dst, int n) {
    (void)t;
    return snprintf(dst, (size_t)n, "%s", sdk_result);
}

static void test_profile_cache(void) {
    KThread* t = snx_kmt_thread;
    ThreadProfile p;
    kernel_profile_take(&p);
    memset(g_host.thread.prof_slot, 0, sizeof g_host.thread.prof_slot);
    kernel_profile_current = NULL;
    kernel_profile_name = NULL;
    t->name[0] = 0;
    CHECK(kernel_profile_cached_tls() < 0 && kernel_profile_tls_slot() < 0 &&
          kernel_profile_slot(t) < 0, "absent callbacks");
    kernel_profile_current = absent;
    CHECK(kernel_profile_cached_tls() < 0 && kernel_profile_tls_slot() < 0, "absent TLS");
    kernel_profile_current = NULL;
    kernel_profile_name = fake_sdk;
    sdk_result = "";
    CHECK(kernel_profile_slot(t) < 0, "retry empty name");
    sdk_result = "JobThread1";
    CHECK(kernel_profile_slot(t) == PROF_JOB1, "same thread resolved late");
    g_host.thread.prof_slot[0] = 0;
    kernel_profile_take(&p);
    t[0].name[0] = 0;
    sdk_result = "";
    CHECK(kernel_profile_slot(t) < 0, "premature TLS");
    sdk_result = "01234567890123456789012345678901";
    CHECK(kernel_profile_slot(t) < 0, "truncated SDK name");
    sdk_result = "0123456789012345678901234567890";
    for (int i = 0; i < 100000; ++i)
        if (kernel_profile_slot(t) != PROF_OTHER) { CHECK(0, "negative cache"); break; }
    kernel_profile_take(&p);
    CHECK(p.lookups == 3 && p.negative == 1, "stable unmatched SDK name");
    sdk_result = "RenderWorker1";
    CHECK(kernel_profile_slot(t + 1) == PROF_OTHER, "exact literal");
    sdk_result = "RenderWorker";
    for (int i = 2; i < 5; ++i) {
        t[i].id = 88u + (unsigned)i;
        const int slot = kernel_profile_slot(t + i);
        CHECK(slot == PROF_RW0 + i - 2, "worker slot");
        sync_sample(slot, t[i].id, 1);
    }
    kernel_profile_take(&p);
    for (int i = 0; i < 3; ++i) {
        const ThreadTimes* stats = &p.threads[PROF_RW0 + i];
        CHECK(p.worker_id[i] == 90u + (unsigned)i && stats->svc_n == 1 && stats->cv_n == 1 &&
              stats->svc_ns == p.worker_id[i] && stats->cv_ns == p.worker_id[i], "svc attribution");
    }
    kernel_sync_profile_set(0);
    kernel_sync_profile_set(1);
    kernel_profile_take(&p);
    CHECK(p.worker_id[0] == 90 && !p.threads[PROF_RW0].svc_n, "toggle retains IDs only");
    kernel_profile_name = NULL;
}

int main(void) {
    hle_init();
    g_mem = calloc(1, 0x1000);
    if (!g_mem) return 1;
    enum { SNX_KMT_M = 0x100, SNX_KMT_M2 = 0x200, SNX_KMT_CV = 0x300 };

    /* the owner, at 46, takes the priority of a waiter at 44 while it holds the mutex, and gives it back when it
       hands the mutex over */
    KThread* t = reset((const int[]){46, 44, 45, 40, 50, 30});
    KThread *a = &t[0], *b = &t[1];
    lock(b, a, SNX_KMT_M);
    CHECK(a->prio == 44 && a->base_prio == 46, "owner at %d (base %d) with a waiter at 44", a->prio, a->base_prio);
    CHECK(svc_arbitrate_unlock(SNX_KMT_M) == 0 && b->woken && word(SNX_KMT_M) == handle(b),
          "handed to the waiter: word %x", word(SNX_KMT_M));
    CHECK(a->prio == 46, "owner back at %d after the handover", a->prio);

    /* of two waiters the best takes the mutex, and the other then waits for it: its priority goes with it */
    t = reset((const int[]){46, 44, 45, 40, 50, 30});
    a = &t[0], b = &t[1];
    KThread* e = &t[3];
    lock(b, a, SNX_KMT_M);
    lock(e, a, SNX_KMT_M);
    CHECK(a->prio == 40, "owner at %d with waiters at 44 and 40", a->prio);
    svc_arbitrate_unlock(SNX_KMT_M);
    CHECK(e->woken && !b->woken && word(SNX_KMT_M) == (handle(e) | HANDLE_WAIT), "40 takes it, 44 still waits: word %x",
          word(SNX_KMT_M));
    CHECK(b->lock_owner == kt_ix(e) && a->prio == 46 && e->prio == 40, "44 now waits for 40; old owner at %d", a->prio);

    /* a chain: the owner waits on a mutex of its own, so its owner inherits too */
    t = reset((const int[]){46, 44, 45, 40, 50, 30});
    a = &t[0], b = &t[1];
    KThread* d = &t[4];
    lock(a, d, SNX_KMT_M2);
    CHECK(d->prio == 46, "the second owner at %d with the first owner (46) waiting", d->prio);
    lock(b, a, SNX_KMT_M);
    CHECK(a->prio == 44 && d->prio == 44, "44 reaches both owners: %d and %d", a->prio, d->prio);

    /* SetThreadPriority on an owner moves its base, not what it inherits */
    t = reset((const int[]){46, 44, 45, 40, 50, 30});
    a = &t[0], b = &t[1];
    lock(b, a, SNX_KMT_M);
    prio_set_base_nl(a, 50);
    CHECK(a->prio == 44 && a->base_prio == 50, "base 50 under a waiter at 44: runs at %d", a->prio);
    svc_arbitrate_unlock(SNX_KMT_M);
    CHECK(a->prio == 50, "at its new base after the handover: %d", a->prio);

    /* a condition variable signalled while another thread holds the mutex: the woken waiter queues on the mutex and
       its owner inherits its priority */
    t = reset((const int[]){46, 44, 45, 40, 50, 30});
    a = &t[0], b = &t[1];
    diag.current = waker_index;
    diag.now = test_clock;
    diag.on = 1;
    diag.rows[0].id = 80;
    b->id = 91;
    w_kernel = &diag;
    u32 mine = handle(b);
    snx_st_le32(g_mem + SNX_KMT_M, mine);
    CHECK(svc_wait_cv(b, SNX_KMT_M, SNX_KMT_CV, handle(b), -1) == 0, "wait on the condition variable");
    u32 held = handle(a);
    snx_st_le32(g_mem + SNX_KMT_M, held);
    svc_signal_cv(SNX_KMT_CV, 1);
    CHECK(b->wait_kind == 2 && b->lock_owner == kt_ix(a) && a->prio == 44, "signalled into a held mutex: owner at %d",
          a->prio);

    WEvent selected = diag.rows[1].pending;
    CHECK(selected.id == 91 && selected.gen && selected.key == SNX_KMT_CV && selected.waker == 80 &&
          selected.signal && selected.group && selected.flags == 2, "winner queues on mutex");
    t = reset(start_prio);
    for (unsigned i = 1; i < 4; ++i) {
        t[i].id = 90 + i;
        snx_st_le32(g_mem + SNX_KMT_M, handle(t+i));
        CHECK(!svc_wait_cv(t+i, SNX_KMT_M, SNX_KMT_CV, handle(t+i), -1), "queue");
    }
    svc_signal_cv(SNX_KMT_CV + 4, 1);
    CHECK(!diag.rows[1].pending.signal, "unrelated key");
    svc_signal_cv(SNX_KMT_CV, 1);
    int winners = 0;
    for (unsigned i = 1; i < 4; ++i) winners += diag.rows[i].pending.signal != 0;
    CHECK(winners == 1, "single wake selects one waiter");
    svc_signal_cv(SNX_KMT_CV, 0);
    uint64_t group = 0;
    unsigned broadcast = 0;
    for (unsigned i = 1; i < 4; ++i) {
        const WEvent e = diag.rows[i].pending;
        CHECK(e.signal && e.gen != selected.gen && e.id == 90+i && e.group != selected.group, "generation");
        if (e.flags & 1) {
            if (!group) group = e.group;
            CHECK(group == e.group, "broadcast group");
            ++broadcast;
        }
    }
    CHECK(broadcast == 2, "broadcast selected remaining waiters");
    w_kernel = NULL;

    /* the condition variable is marked before its mutex changes hands */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    lock(b, a, SNX_KMT_M);
    g_watch = SNX_KMT_CV;
    CHECK(svc_wait_cv(a, SNX_KMT_M, SNX_KMT_CV, handle(a), -1) == 0, "wait on the condition variable");
    CHECK(b->woken && word(SNX_KMT_M) == handle(b) && g_watched == 1,
          "the mutex went to its waiter (word %x) with the condition variable at %u", word(SNX_KMT_M), g_watched);
    g_watch = 0;

    /* a join: the thread dump names the thread waited for */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    b->id = 82;
    g_ends[0] = b;
    u32 joined = handle(b), at = 9;
    snx_st_le32(g_mem + 0x400, joined);
    g_slept = 0;
    CHECK(svc_wait_sync(a, 0x400, 1, -1, &at) == 0 && at == 0 && g_slept == 1, "join: index %u after %u sleeps", at,
          g_slept);
    CHECK(g_joining == 82, "the joining thread names thread %lu, not 82", (unsigned long)g_joining);

    /* a join on several objects names the thread when it is the first of them */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    b->id = 83;
    g_ends[0] = b;
    g_ends[1] = &t[2];
    u32 two[2] = {handle(b), handle(&t[2])};
    snx_st_le32(g_mem + 0x400, two[0]), snx_st_le32(g_mem + 0x404, two[1]);
    g_slept = 0;
    CHECK(svc_wait_sync(a, 0x400, 2, -1, &at) == 0 && at == 0 && g_joining == 83, "join of two: thread %lu",
          (unsigned long)g_joining);
    g_ends[0] = g_ends[1] = NULL;

    /* ArbitrateLock answers as the console: a word that changed meanwhile succeeds without a wait, an owner handle
       that names no thread (the current-thread pseudo-handle, a closed handle) is InvalidHandle, and the address must
       be word-aligned */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    g_slept = 0;
    u32 v = handle(a);
    snx_st_le32(g_mem + SNX_KMT_M, v); /* no waiters bit: it was unlocked and taken again */
    CHECK(svc_arbitrate_lock(b, handle(a), SNX_KMT_M, handle(b)) == 0 && !g_slept && !g_hle.sync.mwait, "word changed");
    v = 0xFFFF8000u | HANDLE_WAIT;
    snx_st_le32(g_mem + SNX_KMT_M, v);
    CHECK(svc_arbitrate_lock(b, 0xFFFF8000u, SNX_KMT_M, handle(b)) == R_BADHANDLE && !g_slept, "pseudo-handle owner");
    v = 0x999u | HANDLE_WAIT;
    snx_st_le32(g_mem + SNX_KMT_M, v);
    CHECK(svc_arbitrate_lock(b, 0x999u, SNX_KMT_M, handle(b)) == R_BADHANDLE && !g_slept, "closed handle owner");
    CHECK(svc_arbitrate_lock(b, handle(a), SNX_KMT_M + 2, handle(b)) == R_BADADDR, "unaligned mutex");

    /* a condition variable waiter signalled into a mutex whose word names no thread is woken with InvalidState */
    t = reset(start_prio);
    a = &t[0], b = &t[1];
    memset(g_hle.sync.cvwait, 0, sizeof g_hle.sync.cvwait);
    mine = handle(b);
    snx_st_le32(g_mem + SNX_KMT_M, mine);
    CHECK(svc_wait_cv(b, SNX_KMT_M, SNX_KMT_CV, handle(b), -1) == 0, "wait on the condition variable");
    v = 0x999u;
    snx_st_le32(g_mem + SNX_KMT_M, v);
    b->woken = 0;
    svc_signal_cv(SNX_KMT_CV, 1);
    CHECK(b->woken && b->wait_result == R_BADSTATE && !g_hle.sync.mwait, "woken with %x", b->wait_result);

    /* SignalToAddress type 2 (SignalAndModifyByWaitingCountIfEqual): the new value as the console computes it, by
       whether this signal leaves waiters behind */
    {
        static const struct {
            int waiters, count;
            u32 now;
        } k[] = {{0, 1, 6}, {2, 1, 5}, {2, 2, 4}, {2, 3, 4}, {2, -1, 3}, {0, -1, 6}};
        enum { SNX_KMT_ARB = 0x500 };
        for (unsigned i = 0; i < sizeof k / sizeof *k; i++) {
            u32 five = 5;
            t = reset(start_prio);
            memset(g_hle.sync.arbwait, 0, sizeof g_hle.sync.arbwait);
            snx_st_le32(g_mem + SNX_KMT_ARB, five);
            for (int w = 0; w < k[i].waiters; w++)
                CHECK(svc_wait_addr(&t[w], SNX_KMT_ARB, 0, 6, -1) == 0, "waiter %d", w);
            for (int w = 0; w < k[i].waiters; w++) t[w].woken = 0;
            CHECK(svc_signal_addr(SNX_KMT_ARB, 2, 5, k[i].count) == 0 && word(SNX_KMT_ARB) == k[i].now,
                  "%d waiters, count %d: word %u, not %u", k[i].waiters, k[i].count, word(SNX_KMT_ARB), k[i].now);
            CHECK(!k[i].waiters || t[1].woken, "the best waiter (44) is woken");
            CHECK(!k[i].waiters || t[0].woken == (k[i].count != 1), "the other one only when the count allows");
        }
        u32 seven = 7;
        t = reset(start_prio);
        memset(g_hle.sync.arbwait, 0, sizeof g_hle.sync.arbwait);
        snx_st_le32(g_mem + SNX_KMT_ARB, seven);
        CHECK(svc_wait_addr(&t[0], SNX_KMT_ARB, 2, 7, -1) == 0, "wait if equal");
        t[0].woken = 0;
        CHECK(svc_signal_addr(SNX_KMT_ARB, 2, 5, 1) == R_BADSTATE && !t[0].woken && word(SNX_KMT_ARB) == 7,
              "another value: InvalidState, nobody woken");
    }

    test_wave17_kernel_spin();
    test_profile_cache();

    printf("%u checks, %u failed\n", checks, failures);
    free(g_mem);
    return failures != 0;
}
