/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* The handle table, events and svcWaitSynchronization (kernel.c and sync.c) as the console answers them: zero handles
   is a sleep, more than 64 is OutOfRange, a handle that names nothing waitable (a closed one, a pseudo-handle, the
   writable end of an event) fails the whole wait, the lowest signaled index wins, then a timeout of 0, then a pending
   cancel, and every object keeps a reference only for the wait. The host side is stubbed: a wait runs what the test
   scripts for "another thread" and then moves a fake clock past its deadline */
#include "nx/hle/kernel/kernel.c"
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
static int g_real_sync;
static u64 g_real_pc_wait_calls, g_real_pc_broadcast_calls;
static void (*g_core_leave_hook)(KThread* t);
#ifdef _WIN32
static CRITICAL_SECTION g_real_klock;
static CONDITION_VARIABLE g_real_cvs[KTHREAD_MAX];
#else
static pthread_mutex_t g_real_klock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_real_cvs[KTHREAD_MAX];
#endif
static void test_sleep_ms(unsigned ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts = {(time_t)(ms / 1000u), (long)((ms % 1000u) * 1000000u)};
    nanosleep(&ts, NULL);
#endif
}
static u64 real_mono_ns(void) {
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
void pm_lock(PMutex* m) {
    (void)m;
    if (!g_real_sync) return;
#ifdef _WIN32
    EnterCriticalSection(&g_real_klock);
#else
    pthread_mutex_lock(&g_real_klock);
#endif
}
static _Thread_local unsigned unlocks;
static _Thread_local int signal_on_spin;
static unsigned sleep_spin_attempts;
void pm_unlock(PMutex* m) {
    unlocks++;
    if (signal_on_spin && m == &g_host.kernel.klock) {
        signal_on_spin = 0;
        svc_signal_cv(0x404, 1);
    }
    (void)m;
    if (!g_real_sync) return;
#ifdef _WIN32
    LeaveCriticalSection(&g_real_klock);
#else
    pthread_mutex_unlock(&g_real_klock);
#endif
}
void logf_(int lvl, const char* fmt, ...) {
    (void)lvl;
    (void)fmt;
}
void fatal(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    va_end(a);
    abort();
}
/* the waiting thread is in the thread pool, where a signal looks for its waiters */
#define g_self (g_hle.thread.threads[0])
KThread* kthread_cur(void) { return &g_self; }
void core_leave(KThread* t) {
    void (*hook)(KThread*) = __atomic_load_n(&g_core_leave_hook, __ATOMIC_ACQUIRE);
    if (hook) hook(t);
}
void core_set_prio(KThread* t, int prio) { t->prio = prio; }
static u64 g_now;
u64 plat_ns(void) { return g_real_sync ? real_mono_ns() : g_now; }
u64 guest_ns(void) { return g_real_sync ? real_mono_ns() : g_now; } /* the waits' deadlines: no pause here */
/* a save state's load, which nothing here does */
const SnxArmModule* g_arm_mod;
void kthread_retire_check(PMutex* held) { (void)held; }
void pc_broadcast(PCond* c) {
    if (!g_real_sync) {
        (void)c;
        return;
    }
    const size_t idx = (size_t)(c - g_host.thread.cv);
    __atomic_fetch_add(&g_real_pc_broadcast_calls, 1u, __ATOMIC_RELAXED);
    if (idx < KTHREAD_MAX) {
#ifdef _WIN32
        WakeAllConditionVariable(&g_real_cvs[idx]);
#else
        pthread_cond_broadcast(&g_real_cvs[idx]);
#endif
    }
}
/* what another thread does while the caller waits, and what the caller's wait looked like then */
static void (*g_during)(KThread* t);
static char g_seen_name[24];
static u64 g_seen_tid;
static int g_waits;
int pc_wait(PCond* c, PMutex* m, i64 timeout_ns) {
    (void)m;
    if (g_real_sync) {
        const size_t idx = (size_t)(c - g_host.thread.cv);
        __atomic_fetch_add(&g_real_pc_wait_calls, 1u, __ATOMIC_RELAXED);
        if (idx >= KTHREAD_MAX) return 0;
#ifdef _WIN32
        DWORD ms = timeout_ns < 0 ? INFINITE : (DWORD)((timeout_ns + 999999) / 1000000);
        return SleepConditionVariableCS(&g_real_cvs[idx], &g_real_klock, ms) ? 0 : 1;
#else
        if (timeout_ns < 0) {
            pthread_cond_wait(&g_real_cvs[idx], &g_real_klock);
            return 0;
        }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        const u64 nsec = (u64)ts.tv_nsec + (u64)timeout_ns;
        ts.tv_sec += (time_t)(nsec / 1000000000ull);
        ts.tv_nsec = (long)(nsec % 1000000000ull);
        return pthread_cond_timedwait(&g_real_cvs[idx], &g_real_klock, &ts) == 0 ? 0 : 1;
#endif
    }
    (void)c;
    g_waits++;
    memcpy(g_seen_name, g_self.wait_name, sizeof g_seen_name);
    g_seen_tid = g_self.wait_tid;
    if (g_during) {
        void (*f)(KThread*) = g_during;
        g_during = NULL;
        f(&g_self);
    } else if (timeout_ns >= 0)
        g_now += (u64)timeout_ns;
    else
        fatal("kernel_wait.c: a wait with no deadline and nothing to end it\n");
    return 0;
}

static unsigned checks, failures;
#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        __atomic_fetch_add(&checks, 1u, __ATOMIC_RELAXED);                                                             \
        if (!(expr)) {                                                                                                 \
            __atomic_fetch_add(&failures, 1u, __ATOMIC_RELAXED);                                                       \
            fprintf(stderr, "kernel_wait.c:%d: %s\n", __LINE__, #expr);                                                \
        }                                                                                                              \
    } while (0)

#define HANDLES 0x100ull /* where the guest's handle array is */
/* little-endian, as the guest writes them */
static void put_handles(const u32* h, int n) {
    int i;
    for (i = 0; i < n; i++) snx_st_le32(g_mem + HANDLES + 4 * (u64)i, h[i]);
}
static u32 kernel_timeouted_wait(u32 n, i64 timeout, u32* idx) {
    *idx = 77;
    return svc_wait_sync(&g_self, HANDLES, n, timeout, idx);
}

static KEvent* g_ev[2];
static void signal_second(KThread* t) {
    (void)t;
    kevent_signal(g_ev[1]);
}
static void cancel_it(KThread* t) {
    if (t->wait_kind == 1 && !t->woken) wake(t, R_CANCELLED); /* svc.c's CancelSynchronization */
}
/* the writable end of an svcCreateEvent pair: it can't be waited on */
static KObj g_wevent = {KO_WEVENT, 1, 0, "writable event"};

void pm_init(PMutex* m) { (void)m; }
/* the destroys of the types kernel.c doesn't make: none of them is made here */
void kthread_destroy(KObj* o) { (void)o; }
void ksession_destroy(KObj* o) { (void)o; }
void kwevent_destroy(KObj* o) { (void)o; }
void kshmem_destroy(KObj* o) { (void)o; }
void kcodemem_destroy(KObj* o) { (void)o; }
void tmem_destroy(KObj* o) { (void)o; }

static int g_w19_entered;
static void w19_note_core_leave(KThread* t) {
    (void)t;
    __atomic_store_n(&g_w19_entered, 1, __ATOMIC_RELEASE);
}

typedef struct {
    KThread* t;
    u32 handle;
    u64 maddr, key;
    i64 timeout;
    int rounds;
    int* ready;
    u32 result;
} W19WaitCtx;

#ifdef _WIN32
static DWORD WINAPI w19_wait_thread(LPVOID p) {
#else
static void* w19_wait_thread(void* p) {
#endif
    W19WaitCtx* ctx = (W19WaitCtx*)p;
    for (int r = 1; r <= ctx->rounds; r++) {
        while (__atomic_load_n(ctx->ready, __ATOMIC_ACQUIRE) < r * 2 - 1) kernel_cpu_pause();
        unlocks = 0;
        ctx->result = svc_wait_cv(ctx->t, ctx->maddr, ctx->key, ctx->handle, ctx->timeout);
        sleep_spin_attempts += unlocks - 1;
        CHECK(ctx->result == 0);
        __atomic_store_n(ctx->ready, r * 2, __ATOMIC_RELEASE);
    }
    return 0;
}

typedef struct {
    KThread* t;
    u32 handle;
    int id;
    u64 maddr, key;
    int rounds;
    int* turn;
} W19StressCtx;

static void w19_mutex_lock(KThread* t, u32 h, u64 maddr) {
    u32* wp = (u32*)(g_mem + maddr);
    for (;;) {
        u32 cur = 0;
        if (__atomic_compare_exchange_n(wp, &cur, h, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        if ((cur & ~HANDLE_WAIT) == h) return;
        if (!(cur & HANDLE_WAIT)) {
            if (!__atomic_compare_exchange_n(wp, &cur, cur | HANDLE_WAIT, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
                continue;
            cur |= HANDLE_WAIT;
        }
        (void)svc_arbitrate_lock(t, cur & ~HANDLE_WAIT, maddr, h);
    }
}

static void w19_mutex_unlock(u32 h, u64 maddr) {
    u32* wp = (u32*)(g_mem + maddr);
    u32 cur = h;
    if (__atomic_compare_exchange_n(wp, &cur, 0u, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) return;
    (void)svc_arbitrate_unlock(maddr);
}

#ifdef _WIN32
static DWORD WINAPI w19_stress_thread(LPVOID p) {
#else
static void* w19_stress_thread(void* p) {
#endif
    W19StressCtx* ctx = (W19StressCtx*)p;
    for (;;) {
        w19_mutex_lock(ctx->t, ctx->handle, ctx->maddr);
        while (*ctx->turn < ctx->rounds && (*ctx->turn % 4) != ctx->id) {
            CHECK(svc_wait_cv(ctx->t, ctx->maddr, ctx->key, ctx->handle, -1) == 0);
        }
        if (*ctx->turn >= ctx->rounds) {
            CHECK(svc_signal_cv(ctx->key, -1) == 0);
            w19_mutex_unlock(ctx->handle, ctx->maddr);
            break;
        }
        (*ctx->turn)++;
        CHECK(svc_signal_cv(ctx->key, -1) == 0);
        w19_mutex_unlock(ctx->handle, ctx->maddr);
    }
    return 0;
}

static void test_wave19_sleep_spin(void) {
    enum { W19_M = 0x400, W19_CV = 0x404, W19_SM = 0x410, W19_SCV = 0x414 };
#ifdef _WIN32
    InitializeCriticalSection(&g_real_klock);
    for (int i = 0; i < 4; i++) InitializeConditionVariable(&g_real_cvs[i]);
#else
    for (int i = 0; i < 4; i++) pthread_cond_init(&g_real_cvs[i], NULL);
#endif
    g_real_sync = 1;
    KThread* th[4];
    u32 hs[4];
    for (int i = 0; i < 4; i++) {
        th[i] = &g_hle.thread.threads[i];
        th[i]->o.type = KO_THREAD;
        th[i]->id = 0x100u + (u64)i;
        th[i]->prio = th[i]->base_prio = 44;
        th[i]->state = 1;
        __atomic_store_n(&th[i]->on_core, i, __ATOMIC_RELEASE);
        hs[i] = h_new(&th[i]->o);
        __atomic_store_n(&g_host.thread.self_handle[i], hs[i], __ATOMIC_RELEASE);
        __atomic_store_n(&g_host.thread.core_owner_handle[i], hs[i], __ATOMIC_RELEASE);
        __atomic_store_n(&g_host.thread.sleeping[i], 0u, __ATOMIC_RELEASE);
    }
    strcpy(th[0]->name, "MainThread");
    kernel_sync_profile_set(1);
    u64 prof[18] = {0};

    /* T1(a) (kills M1): g_kernel_spin=1 short CV wait wakes via spin with sleeping==0 (zero pc_broadcast!). */
    __atomic_store_n(&g_kernel_spin, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g_core_leave_hook, w19_note_core_leave, __ATOMIC_RELEASE);
    __atomic_store_n(&g_real_pc_wait_calls, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_real_pc_broadcast_calls, 0u, __ATOMIC_RELAXED);
    kernel_sync_profile_take(prof);
    int ready = 0;
    W19WaitCtx wctx = {th[0], hs[0], W19_M, W19_CV, -1, 64, &ready, 99u};
#ifdef _WIN32
    HANDLE wt = CreateThread(NULL, 0, w19_wait_thread, &wctx, 0, NULL);
    CHECK(wt != NULL);
#else
    pthread_t wt;
    CHECK(!pthread_create(&wt, NULL, w19_wait_thread, &wctx));
#endif
    for (int r = 1; r <= wctx.rounds; r++) {
        __atomic_store_n(&g_w19_entered, 0, __ATOMIC_RELEASE);
        snx_st_le32(g_mem + W19_M, hs[0]);
        __atomic_store_n(&ready, r * 2 - 1, __ATOMIC_RELEASE);
        while (!__atomic_load_n(&g_w19_entered, __ATOMIC_ACQUIRE)) kernel_cpu_pause();
        CHECK(svc_signal_cv(W19_CV, 1) == 0);
        while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) < r * 2) kernel_cpu_pause();
    }
#ifdef _WIN32
    WaitForSingleObject(wt, INFINITE);
    CloseHandle(wt);
#else
    pthread_join(wt, NULL);
#endif
    kernel_sync_profile_take(prof);
    ThreadProfile times;
    kernel_profile_take(&times);
    CHECK(times.threads[PROF_MAIN].cv_n == 64 && times.threads[PROF_MAIN].cv_ns);
    CHECK(g_host.thread.signal_ns[0] && g_host.thread.resume_ns[0] >= g_host.thread.signal_ns[0]);
    const u64 bcasts_a = __atomic_load_n(&g_real_pc_broadcast_calls, __ATOMIC_RELAXED);
    if (!(prof[5] == 64 && prof[6] == 64 && prof[8] >= 1 && prof[9] == 64 && bcasts_a < 64))
        fprintf(stderr, "T1(a) detail: cv_w=%llu cv_s=%llu sspin=%llu main_w=%llu bcasts=%llu\n",
                (unsigned long long)prof[5], (unsigned long long)prof[6], (unsigned long long)prof[8],
                (unsigned long long)prof[9], (unsigned long long)bcasts_a);
    CHECK(prof[5] == 64 && prof[6] == 64 && prof[8] >= 1 && prof[9] == 64 && bcasts_a < 64);

    /* T1(b) (kills M2): g_kernel_spin=1 long wait exhausts spin, sets sleeping=1, enters pc_wait, wakes on signal. */
    __atomic_store_n(&g_real_pc_wait_calls, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_real_pc_broadcast_calls, 0u, __ATOMIC_RELAXED);
    ready = 0;
    wctx = (W19WaitCtx){th[0], hs[0], W19_M, W19_CV, 250000000ll, 1, &ready, 99u};
#ifdef _WIN32
    wt = CreateThread(NULL, 0, w19_wait_thread, &wctx, 0, NULL);
    CHECK(wt != NULL);
#else
    CHECK(!pthread_create(&wt, NULL, w19_wait_thread, &wctx));
#endif
    __atomic_store_n(&g_w19_entered, 0, __ATOMIC_RELEASE);
    snx_st_le32(g_mem + W19_M, hs[0]);
    __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&g_w19_entered, __ATOMIC_ACQUIRE)) kernel_cpu_pause();
    test_sleep_ms(10);
    const u8 saw_sleeping = __atomic_load_n(&g_host.thread.sleeping[0], __ATOMIC_ACQUIRE);
    CHECK(svc_signal_cv(W19_CV, 1) == 0);
#ifdef _WIN32
    WaitForSingleObject(wt, INFINITE);
    CloseHandle(wt);
#else
    pthread_join(wt, NULL);
#endif
    CHECK(saw_sleeping == 1u && __atomic_load_n(&g_real_pc_wait_calls, __ATOMIC_RELAXED) >= 1u &&
          __atomic_load_n(&g_real_pc_broadcast_calls, __ATOMIC_RELAXED) >= 1u &&
          __atomic_load_n(&g_host.thread.sleeping[0], __ATOMIC_ACQUIRE) == 0u);

    /* T1(c) and GW4. Only the spin releases klock before the final unlock. */
    for (int mask = 0; mask <= 31; mask += mask ? 2 : 1) {
        sleep_spin_attempts = 0;
        __atomic_store_n(&g_kernel_spin, mask, __ATOMIC_RELEASE);
        __atomic_store_n(&g_real_pc_wait_calls, 0u, __ATOMIC_RELAXED);
        kernel_sync_profile_take(prof);
        ready = 0;
        wctx = (W19WaitCtx){th[0], hs[0], W19_M, W19_CV, -1, 8, &ready, 99u};
#ifdef _WIN32
        wt = CreateThread(NULL, 0, w19_wait_thread, &wctx, 0, NULL);
        CHECK(wt != NULL);
#else
        CHECK(!pthread_create(&wt, NULL, w19_wait_thread, &wctx));
#endif
        for (int r = 1; r <= wctx.rounds; r++) {
            __atomic_store_n(&g_w19_entered, 0, __ATOMIC_RELEASE);
            snx_st_le32(g_mem + W19_M, hs[0]);
            __atomic_store_n(&ready, r * 2 - 1, __ATOMIC_RELEASE);
            while (!__atomic_load_n(&g_w19_entered, __ATOMIC_ACQUIRE)) kernel_cpu_pause();
            CHECK(svc_signal_cv(W19_CV, 1) == 0);
            while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) < r * 2) kernel_cpu_pause();
        }
#ifdef _WIN32
        WaitForSingleObject(wt, INFINITE);
        CloseHandle(wt);
#else
        pthread_join(wt, NULL);
#endif
        kernel_sync_profile_take(prof);
        CHECK(sleep_spin_attempts == (mask && !(mask & 4) ? 8u : 0u));
        if (!sleep_spin_attempts)
            CHECK(prof[8] == 0u && __atomic_load_n(&g_real_pc_wait_calls, __ATOMIC_RELAXED) >= 1u);
    }

    /* T1(d): Game pause safety during spin (hold=1 exits spin, sets stopped=1, stays parked until hold=0). */
    __atomic_store_n(&g_kernel_spin, 1, __ATOMIC_RELEASE);
    ready = 0;
    wctx = (W19WaitCtx){th[0], hs[0], W19_M, W19_CV, -1, 1, &ready, 99u};
#ifdef _WIN32
    wt = CreateThread(NULL, 0, w19_wait_thread, &wctx, 0, NULL);
    CHECK(wt != NULL);
#else
    CHECK(!pthread_create(&wt, NULL, w19_wait_thread, &wctx));
#endif
    __atomic_store_n(&g_w19_entered, 0, __ATOMIC_RELEASE);
    snx_st_le32(g_mem + W19_M, hs[0]);
    __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&g_w19_entered, __ATOMIC_ACQUIRE)) kernel_cpu_pause();
    pm_lock(&g_host.kernel.klock);
    __atomic_store_n(&g_hle.thread.hold, 1, __ATOMIC_SEQ_CST);
    pm_unlock(&g_host.kernel.klock);
    while (__atomic_load_n(&th[0]->stopped, __ATOMIC_SEQ_CST) != 1) kernel_cpu_pause();
    CHECK(svc_signal_cv(W19_CV, 1) == 0);
    test_sleep_ms(3);
    CHECK(__atomic_load_n(&th[0]->stopped, __ATOMIC_SEQ_CST) == 1 && __atomic_load_n(&ready, __ATOMIC_ACQUIRE) == 1);
    pm_lock(&g_host.kernel.klock);
    __atomic_store_n(&g_hle.thread.hold, 0, __ATOMIC_SEQ_CST);
    pc_broadcast(kt_cv(th[0]));
    pm_unlock(&g_host.kernel.klock);
#ifdef _WIN32
    WaitForSingleObject(wt, INFINITE);
    CloseHandle(wt);
#else
    pthread_join(wt, NULL);
#endif
    CHECK(__atomic_load_n(&th[0]->stopped, __ATOMIC_SEQ_CST) == 0 && __atomic_load_n(&ready, __ATOMIC_ACQUIRE) == 2);

    /* T1(e): 4-thread CV ping-pong stress (500 rounds, g_kernel_spin=1) under TSan. */
    __atomic_store_n(&g_core_leave_hook, NULL, __ATOMIC_RELEASE);
    snx_st_le32(g_mem + W19_SM, 0u);
    snx_st_le32(g_mem + W19_SCV, 0u);
    int turn = 0;
    W19StressCtx sctx[4];
    for (int i = 0; i < 4; i++) sctx[i] = (W19StressCtx){th[i], hs[i], i, W19_SM, W19_SCV, 500, &turn};
#ifdef _WIN32
    HANDLE sth[4];
    for (int i = 0; i < 4; i++) {
        sth[i] = CreateThread(NULL, 0, w19_stress_thread, &sctx[i], 0, NULL);
        CHECK(sth[i] != NULL);
    }
    for (int i = 0; i < 4; i++) {
        WaitForSingleObject(sth[i], INFINITE);
        CloseHandle(sth[i]);
    }
#else
    pthread_t sth[4];
    for (int i = 0; i < 4; i++) CHECK(!pthread_create(&sth[i], NULL, w19_stress_thread, &sctx[i]));
    for (int i = 0; i < 4; i++) pthread_join(sth[i], NULL);
#endif
    CHECK(turn == 500 && snx_ld_le32(g_mem + W19_SM) == 0u);
    for (int i = 0; i < 4; i++) CHECK(__atomic_load_n(&g_host.thread.sleeping[i], __ATOMIC_ACQUIRE) == 0u);

    __atomic_store_n(&g_kernel_spin, 0, __ATOMIC_RELEASE);
    kernel_sync_profile_set(0);
    g_real_sync = 0;
#ifdef _WIN32
    DeleteCriticalSection(&g_real_klock);
#else
    for (int i = 0; i < 4; i++) pthread_cond_destroy(&g_real_cvs[i]);
#endif
}

#include "nx/w25.h"
static WDiag trace;
static unsigned p2_signals;
static void check_signal(unsigned edge, uint64_t stamp, uint64_t key, uint64_t group, unsigned selected) {
    CHECK(edge == P2_SIGNAL && stamp && key == 0x404 && !group && !selected);
    ++p2_signals;
}
static uint64_t ticks;
static unsigned actor;
static uint64_t trace_clock(void) { return ++ticks; }
static unsigned trace_actor(void) { return actor; }
static u32 test_owner;
static void trace_handoff(KThread* t) {
    actor = 1;
    snx_st_le32(g_mem + 0x400, test_owner);
    CHECK(!svc_signal_cv(0x404, 1));
    CHECK(t->wait_kind == 2 && !t->woken && !trace.rows[0].pending.eligible);
    actor = 2;
    CHECK(!svc_arbitrate_unlock(0x400));
    CHECK(t->woken);
    actor = 1;
    wake(t, R_CANCELLED); /* a duplicate must not change the actual releaser */
}
static void trace_direct(KThread* t) {
    (void)t;
    actor = W_HOST;
    CHECK(!svc_signal_cv(0x404, 0));
}
static void test_cv_trace(void) {
    CHECK(!w_cv_mode(NULL, 1, 0, 0) && !w_cv_mode("0", 1, 0, 0));
    CHECK(w_cv_mode("1", 1, 0, 0) == W_CV_ONLY);
    CHECK(w_cv_mode("1", 0, 0, 0) < 0 && w_cv_mode("1", 1, 1, 0) < 0 &&
          w_cv_mode("1", 1, 0, 1) < 0 && w_cv_mode("1x", 1, 0, 0) < 0 && w_cv_mode("2", 1, 0, 0) < 0);
    CHECK(!w_cv_frame(127) && w_cv_frame(128) && w_cv_frame(129) && !w_cv_frame(130) &&
          !w_cv_frame(640) && w_cv_frame(641) && w_cv_frame(642) && !w_cv_frame(643));
    trace.now = trace_clock;
    trace.current = trace_actor;
    trace.frame = 128;
    w_kernel = &trace;
    WRow* row = &trace.rows[0];
    CHECK(svc_wait_cv(&g_self, 0x400, 0x404, 1, 10) == R_TIMEOUT && !ticks);
    trace.on = W_CV_ONLY;
    CHECK(!w_full(&trace) && !w_gates(&trace) && !w_start(&trace));
    KThread* owner = &g_hle.thread.threads[2];
    owner->o.type = KO_THREAD;
    owner->prio = owner->base_prio = 40;
    test_owner = h_new(&owner->o);
    trace.rows[1].id = 91;
    trace.rows[2].id = 82;
    trace.rows[1].last_cv = 10;
    trace.rows[2].last_cv = 15;
    trace.generation = 20;
    g_during = trace_handoff;
    CHECK(!svc_wait_cv(&g_self, 0x400, 0x405, 1, -1));
    WEvent e = row->landing;
    CHECK(!row->pending.gen && e.id == g_self.id && e.key == 0x404 && e.mutex == 0x400 && e.frame == 128);
    CHECK(e.gen == 21 && e.group == 22 && e.waker == 91 && e.prior == 10 && e.releaser == 82 &&
          e.release_prior == 15 && e.flags == (2 | 8) && !e.result && row->last_cv == e.gen);
    CHECK(e.start && e.start < e.signal && e.signal < e.eligible && e.eligible < e.resume);
    row->landing = (WEvent){0};
    trace.frame = 129;
    g_during = trace_direct;
    CHECK(!svc_wait_cv(&g_self, 0x400, 0x404, 1, -1));
    e = row->landing;
    CHECK(e.gen == 23 && e.group == 24 && e.flags == (1 | 8) && !e.waker && !e.releaser &&
          e.signal < e.eligible && e.eligible < e.resume);
    row->landing = (WEvent){0};
    CHECK(svc_wait_cv(&g_self, 0x400, 0x404, 1, 10) == R_TIMEOUT);
    e = row->landing;
    CHECK(e.gen == 25 && e.result == R_TIMEOUT && !e.signal && !e.eligible && !e.group && e.resume > e.start);
    row->landing = (WEvent){0};
    trace.frame = 130;
    const uint64_t before = ticks;
    g_during = trace_direct;
    CHECK(!svc_wait_cv(&g_self, 0x400, 0x404, 1, -1));
    CHECK(ticks == before && !row->last_cv && !row->landing.gen && trace.cv_started == 3 && !trace.incomplete);
    /* Deliver on the spin unlock, before the sleeper can park. */
    trace.frame = 641;
    actor = 1;
    signal_on_spin = 1;
    __atomic_store_n(&g_kernel_spin, 1, __ATOMIC_RELEASE);
    CHECK(!svc_wait_cv(&g_self, 0x400, 0x404, 1, -1));
    __atomic_store_n(&g_kernel_spin, 0, __ATOMIC_RELEASE);
    e = row->landing;
    CHECK(!signal_on_spin && e.flags == 4 && e.waker == 91 && e.releaser == 91 && e.frame == 641);
    CHECK(e.start < e.signal && e.signal < e.eligible && e.eligible < e.resume);
    static P2 p;
    trace.p2 = &p;
    trace.edge = check_signal;
    CHECK(!svc_signal_cv(0x405, 1) && p2_signals == 1);
    actor = 1;
    w_reset(&trace, actor, 1234);
    for (unsigned kind=P2_PRESENT; kind<=P2_OTHER_POST; ++kind) {
        const uint64_t stamp = UINT64_C(0x100000001) + kind;
        WEvent post = p2_marker(&trace, 641, stamp, kind);
        CHECK(post.id == 1234 && post.gen == 1 && post.flags == kind && post.size == stamp && post.frame == 641);
    }
    w_reset(&trace, actor, 4567);
    CHECK(p2_marker(&trace, 642, 2, P2_PRESENT).gen == 2);
    actor = W_HOST;
    CHECK(!p2_marker(&trace, 642, 2, P2_PRESENT).id);
    trace.p2 = NULL;
    CHECK(!p2_marker(&trace, 642, 2, P2_PRESENT).size);
    w_kernel = NULL;
    CHECK(!h_close(test_owner));
}

int main(void) {
    hle_init();
    u32 idx, h[3], hw, ht;
    int refs;
    g_mem = calloc(1, 0x1000);
    if (!g_mem) return 1;
    g_self.o.type = KO_THREAD;
    g_self.id = 0x60;
    g_ev[0] = kevent_new("first");
    g_ev[1] = kevent_new("second");
    h[0] = h_new(&g_ev[0]->o);
    h[1] = h_new(&g_ev[1]->o);
    CHECK(h[0] && h[1] && h[0] != h[1] && g_ev[0]->o.refs == 1);

    /* no handles: a sleep that never reads the array (the address is junk), named "no handles" in the dump */
    CHECK(svc_wait_sync(&g_self, 0xFFFFFFFFFFFFull, 0, 0, &idx) == R_TIMEOUT);
    g_waits = 0;
    CHECK(svc_wait_sync(&g_self, 0xFFFFFFFFFFFFull, 0, 1000, &idx) == R_TIMEOUT && g_waits == 1);
    CHECK(!strcmp(g_seen_name, "no handles") && g_self.wait_kind == 0);
    g_during = cancel_it;
    CHECK(svc_wait_sync(&g_self, 0, 0, -1, &idx) == R_CANCELLED && !g_self.cancel);

    /* more than 64 handles, and handles that name nothing to wait on: the whole wait fails, no reference kept */
    CHECK(kernel_timeouted_wait(65, 0, &idx) == R_OUTOFRANGE);
    hw = h_new(&g_wevent);
    ht = h_new(&g_self.o);
    {
        u32 bad[4] = {0x12345, H_CUR_THREAD, 0, 0};
        int i;
        bad[2] = hw;
        bad[3] = ht + (1u << 15); /* the thread's slot, an older linear id */
        for (i = 0; i < 4; i++) {
            u32 two[2];
            two[0] = h[0];
            two[1] = bad[i];
            put_handles(two, 2);
            refs = g_ev[0]->o.refs;
            CHECK(kernel_timeouted_wait(2, 0, &idx) == R_BADHANDLE && g_ev[0]->o.refs == refs);
        }
    }

    /* the lowest signaled index wins; with none, a timeout of 0 times out ahead of a pending cancel */
    put_handles(h, 2);
    kevent_signal(g_ev[1]);
    CHECK(kernel_timeouted_wait(2, -1, &idx) == 0 && idx == 1);
    kevent_signal(g_ev[0]);
    CHECK(kernel_timeouted_wait(2, -1, &idx) == 0 && idx == 0);
    kevent_clear(g_ev[0]);
    kevent_clear(g_ev[1]);
    g_self.cancel = 1;
    CHECK(kernel_timeouted_wait(2, 0, &idx) == R_TIMEOUT && g_self.cancel == 1);
    CHECK(kernel_timeouted_wait(2, 1000, &idx) == R_CANCELLED && g_self.cancel == 0);

    /* signaled while waiting: the index of the object that ended the wait; references only for the wait */
    refs = g_ev[1]->o.refs;
    g_during = signal_second;
    CHECK(kernel_timeouted_wait(2, -1, &idx) == 0 && idx == 1 && g_ev[1]->o.refs == refs && !g_ev[1]->o.nwait && !g_ev[0]->o.nwait);
    kevent_clear(g_ev[1]);
    g_during = cancel_it;
    CHECK(kernel_timeouted_wait(2, -1, &idx) == R_CANCELLED && idx == ~0u && !g_self.cancel);
    CHECK(kernel_timeouted_wait(2, 500, &idx) == R_TIMEOUT && idx == ~0u);

    /* a join: the thread first among the handles is named in the dump */
    {
        u32 two[2];
        two[0] = ht;
        two[1] = h[0];
        put_handles(two, 2);
        CHECK(kernel_timeouted_wait(2, 1000, &idx) == R_TIMEOUT && g_seen_tid == 0x60 && !g_self.wait_tid);
        g_self.state = 2; /* it has exited */
        CHECK(kernel_timeouted_wait(2, 1000, &idx) == 0 && idx == 0);
        g_self.state = 0;
    }

    /* the pseudo-handles: the process resolves to its permanent object, neither can be closed */
    {
        KObj* p = h_get_ref(H_CUR_PROC, KO_PROCESS);
        CHECK(p && p->type == KO_PROCESS && h_get_ref(H_CUR_THREAD, KO_THREAD) == &g_self.o);
        kobj_unref(p);
        kobj_unref(&g_self.o);
        CHECK(h_close(H_CUR_PROC) == R_BADHANDLE && h_close(H_CUR_THREAD) == R_BADHANDLE);
        CHECK(h_get_ref(H_CUR_PROC, 0) == p && p->refs == 2);
        kobj_unref(p);
    }

    /* a closed handle is stale, and the object goes with its last reference */
    kobj_ref(&g_ev[0]->o);
    CHECK(h_close(h[0]) == 0 && g_ev[0]->o.refs == 1 && h_close(h[0]) == R_BADHANDLE);
    put_handles(h, 1);
    CHECK(kernel_timeouted_wait(1, 0, &idx) == R_BADHANDLE);
    kobj_unref(&g_ev[0]->o);

    test_cv_trace();
    test_wave19_sleep_spin();

    printf("kernel_wait: %u checks, %u failed\n", checks, failures);
    free(g_mem);
    return failures != 0;
}
