/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The compute prepare jobs (gpu/vk/cs_prepare.c): states, the key, the oldest queued job, the worker share, the full
   table, the dispatch take and the wait on a MAKING job. The test supplies the condition variable and clock. */
#include "nx/gpu/vk/cs_prepare.h"
#include "nx/runtime/platform/plat.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
void pc_init(PCond* c) { InitializeConditionVariable(&c->c); }
void pc_signal(PCond* c) { WakeConditionVariable(&c->c); }
void pc_broadcast(PCond* c) { WakeAllConditionVariable(&c->c); }
int pc_wait(PCond* c, PMutex* m, i64 timeout_ns) {
    (void)timeout_ns;
    return SleepConditionVariableSRW(&c->c, &m->l, INFINITE, 0) ? 0 : 1;
}
#else
void pc_init(PCond* c) { pthread_cond_init(&c->c, NULL); }
void pc_signal(PCond* c) { pthread_cond_signal(&c->c); }
void pc_broadcast(PCond* c) { pthread_cond_broadcast(&c->c); }
int pc_wait(PCond* c, PMutex* m, i64 timeout_ns) {
    (void)timeout_ns;
    return pthread_cond_wait(&c->c, &m->l);
}
#endif

u64 plat_ns(void) { return 0; }

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define A0 0x1000ull
#define BLOCK_X 32u
#define BLOCK_Y 1u
#define BLOCK_Z 1u

static CsPrepareAdd request(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared,
                            const char* bytes, uint32_t len) {
    uint8_t* code = malloc(len ? len : 1);
    if (!code) {
        CHECK(!"memory for a code copy");
        return CS_PREPARE_ADD_REFUSED;
    }
    if (len) memcpy(code, bytes, len);
    return cs_prepare_request(content, lx, ly, lz, shared, code, len);
}

static void test_shared(void) {
    CHECK(cs_prepare_shared(0) == 0);
    CHECK(cs_prepare_shared(1) == 256);
    CHECK(cs_prepare_shared(256) == 256);
    CHECK(cs_prepare_shared(257) == 512);
}

static void test_worker_share(void) {
    CHECK(cs_prepare_worker_share(10) == 5);
    CHECK(cs_prepare_worker_share(1) == 1);
    CHECK(cs_prepare_worker_share(0) == 1);
    CHECK(cs_prepare_compute_first(10, 4));
    CHECK(!cs_prepare_compute_first(10, 5));
    CHECK(cs_prepare_compute_first(1, 0));
    CHECK(!cs_prepare_compute_first(1, 1));
    CHECK(cs_prepare_compute_first(0, 0));
    CHECK(!cs_prepare_compute_first(0, 1));
}

static int g_wake_calls;
static CsPrepareState g_wake_state;
static void wake_count(void) {
    g_wake_calls++;
    g_wake_state = cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0);
}

static void test_wake(void) {
    uint32_t i;
    cs_prepare_clear(NULL);
    g_wake_calls = 0;
    g_wake_state = CS_PREPARE_FREE;
    cs_prepare_set_wake(wake_count);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(g_wake_calls == 1);
    CHECK(g_wake_state == CS_PREPARE_QUEUED); /* the wake ran with no cs_prepare lock held */
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "ZZZZ", 4) == CS_PREPARE_ADD_SAME);
    CHECK(g_wake_calls == 1);
    CHECK(request(A0 + 1, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "BBBB", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(g_wake_calls == 2);
    cs_prepare_set_wake(NULL);
    cs_prepare_clear(NULL);
    for (i = 0; i < CS_PREPARE_MAX; i++)
        CHECK(request(A0 + i, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "X", 1) == CS_PREPARE_ADD_QUEUED);
    cs_prepare_set_wake(wake_count);
    g_wake_calls = 0;
    CHECK(request(A0 + CS_PREPARE_MAX, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "Z", 1) == CS_PREPARE_ADD_REFUSED);
    CHECK(g_wake_calls == 0);
    cs_prepare_set_wake(NULL);
    cs_prepare_clear(NULL);
}

static void test_request_refused(void) {
    uint8_t* code;
    cs_prepare_clear(NULL);
    CHECK(cs_prepare_request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, NULL, 4) == CS_PREPARE_ADD_REFUSED);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);
    code = malloc(4);
    CHECK(code != NULL);
    if (code) {
        memcpy(code, "AAAA", 4);
        CHECK(cs_prepare_request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, code, 0) == CS_PREPARE_ADD_REFUSED);
    }
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);
    cs_prepare_clear(NULL);
}

static void test_states(void) {
    CsPrepareWork work;
    CsPrepareJob* job = NULL;
    void* result = NULL;
    CsPrepareJob* waiting = NULL;

    cs_prepare_clear(NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_QUEUED);
    /* same key in QUEUED: SAME, no new job, the first code copy stays */
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "ZZZZ", 4) == CS_PREPARE_ADD_SAME);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_QUEUED);
    /* another content, block or shared size gives a new job */
    CHECK(request(A0 + 1, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "BBBB", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_query(A0 + 1, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_QUEUED);
    CHECK(request(A0, BLOCK_X * 2, BLOCK_Y, BLOCK_Z, 0, "CCCC", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_query(A0, BLOCK_X * 2, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_QUEUED);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 256, "DDDD", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 256) == CS_PREPARE_QUEUED);

    /* MAKING: same key gives SAME, job stays MAKING, code stays valid */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(work.content == A0 && work.len == 4 && work.code[0] == 'A');
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_MAKING);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "ZZZZ", 4) == CS_PREPARE_ADD_SAME);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_MAKING);
    CHECK(work.code[0] == 'A');

    /* READY: same key gives SAME, no new job, the result stays for the dispatch take */
    CHECK(cs_prepare_ready(job, 0x55, (void*)0x1234));
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_READY);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "ZZZZ", 4) == CS_PREPARE_ADD_SAME);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_READY);
    CHECK(!cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, 0x55, &result, &waiting) == CS_PREPARE_TAKE_READY);
    CHECK(result == (void*)0x1234 && waiting == NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);

    /* TAKEN: same key gives SAME, no new job */
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "ZZZZ", 4) == CS_PREPARE_ADD_SAME);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);
    CHECK(!cs_prepare_take_queued(&work, &job));

    /* FAILED: same key gives SAME, no new job */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_failed(job));
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FAILED);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "ZZZZ", 4) == CS_PREPARE_ADD_SAME);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FAILED);
    CHECK(!cs_prepare_take_queued(&work, &job));

    /* QUEUED taken by the dispatch: TAKEN, same key gives SAME, no new job */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    result = NULL;
    waiting = NULL;
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, 0x55, &result, &waiting) == CS_PREPARE_TAKE_QUEUED);
    CHECK(result == NULL && waiting == NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "ZZZZ", 4) == CS_PREPARE_ADD_SAME);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);
    CHECK(!cs_prepare_take_queued(&work, &job));
    cs_prepare_clear(NULL);
}

static void test_full_table(void) {
    uint32_t i;
    void* result = NULL;
    CsPrepareJob* waiting = NULL;
    cs_prepare_clear(NULL);
    CHECK(CS_PREPARE_MAX == 1024u);
    for (i = 0; i < CS_PREPARE_MAX; i++)
        CHECK(request(A0 + i, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "X", 1) == CS_PREPARE_ADD_QUEUED);
    CHECK(request(A0 + CS_PREPARE_MAX, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "Z", 1) == CS_PREPARE_ADD_REFUSED);
    CHECK(cs_prepare_query(A0 + CS_PREPARE_MAX, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "Y", 1) == CS_PREPARE_ADD_SAME);

    /* TAKEN jobs keep their slots */
    for (i = 0; i < CS_PREPARE_MAX; i++)
        CHECK(cs_prepare_take(A0 + i, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, 0x77, &result, &waiting) ==
              CS_PREPARE_TAKE_QUEUED);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "Y", 1) == CS_PREPARE_ADD_SAME);
    CHECK(request(A0 + CS_PREPARE_MAX, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "Z", 1) == CS_PREPARE_ADD_REFUSED);
    cs_prepare_clear(NULL);
}

static void test_queued_order(void) {
    CsPrepareWork work;
    CsPrepareJob* job = NULL;
    cs_prepare_clear(NULL);
    CHECK(!cs_prepare_take_queued(&work, &job) && job == NULL);
    CHECK(request(A0 + 1, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "A", 1) == CS_PREPARE_ADD_QUEUED);
    CHECK(request(A0 + 2, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "B", 1) == CS_PREPARE_ADD_QUEUED);
    CHECK(request(A0 + 3, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "C", 1) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job) && work.content == A0 + 1);
    CHECK(cs_prepare_take_queued(&work, &job) && work.content == A0 + 2);
    CHECK(cs_prepare_take_queued(&work, &job) && work.content == A0 + 3);
    CHECK(!cs_prepare_take_queued(&work, &job) && job == NULL);
    cs_prepare_clear(NULL);
}

static void test_take_states(void) {
    CsPrepareWork work;
    CsPrepareJob* job = NULL;
    CsPrepareJob* waiting = NULL;
    void* result = (void*)0x77;
    const uint64_t key = 0x0102030405060708ull;

    cs_prepare_clear(NULL);
    /* no job */
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_NONE);
    CHECK(result == NULL && waiting == NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);

    /* QUEUED: set to TAKEN, caller makes the pipeline */
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    result = (void*)0x77;
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_QUEUED);
    CHECK(result == NULL && waiting == NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);
    /* TAKEN: no job now */
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_NONE);
    CHECK(result == NULL && waiting == NULL);

    /* READY with the key: the result moves out, TAKEN */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_ready(job, key, (void*)0xabc));
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_READY);
    CHECK(result == (void*)0xabc && waiting == NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);

    /* READY with another key: no take, stays READY for the matching key */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_ready(job, key, (void*)0xdef));
    result = (void*)0x77;
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key + 1, &result, &waiting) ==
          CS_PREPARE_TAKE_OTHER_KEY);
    CHECK(result == NULL && waiting == NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_READY);
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_READY);
    CHECK(result == (void*)0xdef);

    /* FAILED: caller makes the pipeline, stays FAILED */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_failed(job));
    result = (void*)0x77;
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_FAILED);
    CHECK(result == NULL && waiting == NULL);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FAILED);

    /* MAKING: naming the job for the wait, stays MAKING */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    result = (void*)0x77;
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_MAKING);
    CHECK(result == NULL && waiting == job);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_MAKING);

    /* another block or shared size gives no job */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take(A0, BLOCK_X * 2, BLOCK_Y, BLOCK_Z, 0, key, &result, &waiting) == CS_PREPARE_TAKE_NONE);
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 256, key, &result, &waiting) == CS_PREPARE_TAKE_NONE);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_QUEUED);
    /* the shared size rounds to 256 bytes in the key */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 1, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 256) == CS_PREPARE_QUEUED);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 257) == CS_PREPARE_FREE);
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 256, key, &result, &waiting) == CS_PREPARE_TAKE_QUEUED);
    cs_prepare_clear(NULL);
}

typedef struct {
    CsPrepareJob* job;
    CsPrepareState state;
    int started;
    int done;
} WaitArg;

static void* wait_thread(void* p) {
    WaitArg* a = p;
    __atomic_store_n(&a->started, 1, __ATOMIC_RELEASE);
    a->state = cs_prepare_wait(a->job);
    __atomic_store_n(&a->done, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void run_wait(CsPrepareState finish) {
    CsPrepareWork work;
    CsPrepareJob* job = NULL;
    pthread_t thread;
    WaitArg arg;
    memset(&arg, 0, sizeof arg);
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    arg.job = job;
    CHECK(!pthread_create(&thread, NULL, wait_thread, &arg));
    while (!__atomic_load_n(&arg.started, __ATOMIC_ACQUIRE)) {
    }
    CHECK(!__atomic_load_n(&arg.done, __ATOMIC_ACQUIRE));
    if (finish == CS_PREPARE_READY)
        CHECK(cs_prepare_ready(job, 0x21, (void*)0x99));
    else
        CHECK(cs_prepare_failed(job));
    CHECK(!pthread_join(thread, NULL));
    CHECK(arg.state == finish);
    CHECK(__atomic_load_n(&arg.done, __ATOMIC_ACQUIRE));
}

static void test_wait(void) {
    run_wait(CS_PREPARE_READY);
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CsPrepareWork work;
    CsPrepareJob* job = NULL;
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_ready(job, 0x21, (void*)0x99));
    void* result = NULL;
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, 0x21, &result, NULL) == CS_PREPARE_TAKE_READY);
    CHECK(result == (void*)0x99);
    run_wait(CS_PREPARE_FAILED);
    cs_prepare_clear(NULL);
}

static int g_release_calls;
static void* g_release_result;
static void release_result(void* result) {
    g_release_calls++;
    g_release_result = result;
}

static void test_clear_release(void) {
    CsPrepareWork work;
    CsPrepareJob* job = NULL;
    void* result = NULL;
    cs_prepare_clear(NULL);
    /* a READY result that is not taken */
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_ready(job, 0x31, (void*)0x111));
    /* a READY result that the dispatch takes */
    CHECK(request(A0 + 1, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "BBBB", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_ready(job, 0x32, (void*)0x222));
    CHECK(cs_prepare_take(A0 + 1, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, 0x32, &result, NULL) == CS_PREPARE_TAKE_READY);
    CHECK(result == (void*)0x222);
    /* a failed job and a queued job have no result */
    CHECK(request(A0 + 2, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "CCCC", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_failed(job));
    CHECK(request(A0 + 3, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "DDDD", 4) == CS_PREPARE_ADD_QUEUED);
    g_release_calls = 0;
    g_release_result = NULL;
    cs_prepare_clear(release_result);
    CHECK(g_release_calls == 1);
    CHECK(g_release_result == (void*)0x111);
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);
    CHECK(cs_prepare_query(A0 + 1, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);
    cs_prepare_clear(NULL);
}

static void test_non_making(void) {
    CsPrepareWork work;
    CsPrepareJob* job = NULL;
    void* result = NULL;
    const uint64_t key = 0x33;
    cs_prepare_clear(NULL);
    CHECK(!cs_prepare_ready(NULL, key, (void*)0x1));
    CHECK(!cs_prepare_failed(NULL));

    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_ready(job, key, (void*)0x444));
    /* READY refuses */
    CHECK(!cs_prepare_ready(job, key + 1, (void*)0x555));
    CHECK(!cs_prepare_failed(job));
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_READY);
    CHECK(cs_prepare_take(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, key, &result, NULL) == CS_PREPARE_TAKE_READY);
    CHECK(result == (void*)0x444);
    /* TAKEN refuses */
    CHECK(!cs_prepare_ready(job, key, (void*)0x666));
    CHECK(!cs_prepare_failed(job));
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_TAKEN);

    /* FAILED refuses */
    cs_prepare_clear(NULL);
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(cs_prepare_failed(job));
    CHECK(!cs_prepare_failed(job));
    CHECK(!cs_prepare_ready(job, key, (void*)0x777));
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FAILED);

    /* FREE refuses */
    cs_prepare_clear(NULL);
    CHECK(!cs_prepare_ready(job, key, (void*)0x888));
    CHECK(!cs_prepare_failed(job));
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_FREE);

    /* QUEUED refuses: the clear left job at g_jobs[0], which the new request uses */
    CHECK(request(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0, "AAAA", 4) == CS_PREPARE_ADD_QUEUED);
    CHECK(!cs_prepare_ready(job, key, (void*)0x999));
    CHECK(!cs_prepare_failed(job));
    CHECK(cs_prepare_query(A0, BLOCK_X, BLOCK_Y, BLOCK_Z, 0) == CS_PREPARE_QUEUED);
    CHECK(cs_prepare_take_queued(&work, &job));
    CHECK(work.content == A0);
    cs_prepare_clear(NULL);
}

int main(void) {
    test_shared();
    test_worker_share();
    test_wake();
    test_request_refused();
    test_states();
    test_full_table();
    test_queued_order();
    test_take_states();
    test_clear_release();
    test_non_making();
    test_wait();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("cs_prepare: ok\n");
    return 0;
}
