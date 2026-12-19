/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The compute pipeline jobs that ProgramSetShaders queues for the pipeline workers: a fixed table of
   CS_PREPARE_MAX jobs with its own mutex and condition variable. It holds code copies, keys and result pointers; it
   calls no Vulkan function and no guest function. */
#include "nx/gpu/vk/cs_prepare.h"
#include <stdlib.h>
#include <string.h>
#include "nx/runtime/platform/plat.h"

#define CS_SHARED_ALIGN_BITS 8u
#define CS_SHARED_ALIGN      (1u << CS_SHARED_ALIGN_BITS)
#define CS_SHARED_ROUND      (CS_SHARED_ALIGN - 1u)
#define CS_SHARED_MASK       0x3FFu /* the QMD shared allocation field */

struct CsPrepareJob {
    CsPrepareState state;
    uint64_t content;
    uint32_t lx, ly, lz, shared, len;
    uint64_t order;
    uint64_t ready_key;
    uint64_t request_ns;
    uint8_t* code;
    void* result;
};

static CsPrepareJob g_jobs[CS_PREPARE_MAX];
static PMutex g_lock = PMUTEX_INIT;
static PCond g_change;
static uint64_t g_order;
static int g_inited;
static void (*g_wake)(void);

uint32_t cs_prepare_shared(uint32_t shared_bytes) {
    return (((shared_bytes + CS_SHARED_ROUND) >> CS_SHARED_ALIGN_BITS) & CS_SHARED_MASK) << CS_SHARED_ALIGN_BITS;
}

int cs_prepare_worker_share(int threads) {
    const int half = threads / 2;
    return half > 0 ? half : 1;
}

int cs_prepare_compute_first(int threads, int active) { return active < cs_prepare_worker_share(threads); }

static void cs_init_locked(void) {
    if (g_inited) return;
    pc_init(&g_change);
    g_inited = 1;
}

/* the job of this key, in any state but FREE */
static CsPrepareJob* cs_find_key_locked(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared) {
    uint32_t i;
    for (i = 0; i < CS_PREPARE_MAX; i++) {
        CsPrepareJob* j = &g_jobs[i];
        if (j->state == CS_PREPARE_FREE) continue;
        if (j->content == content && j->lx == lx && j->ly == ly && j->lz == lz && j->shared == shared) return j;
    }
    return NULL;
}

/* a FREE slot */
static CsPrepareJob* cs_slot_locked(void) {
    uint32_t i;
    for (i = 0; i < CS_PREPARE_MAX; i++)
        if (g_jobs[i].state == CS_PREPARE_FREE) return &g_jobs[i];
    return NULL;
}

static void cs_wake(void) {
    void (*wake)(void) = __atomic_load_n(&g_wake, __ATOMIC_ACQUIRE);
    if (wake) wake();
}

CsPrepareAdd cs_prepare_request(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared, uint8_t* code,
                                uint32_t len) {
    CsPrepareJob* j;
    if (!code || !len) {
        free(code);
        return CS_PREPARE_ADD_REFUSED;
    }
    shared = cs_prepare_shared(shared);
    pm_lock(&g_lock);
    cs_init_locked();
    if (cs_find_key_locked(content, lx, ly, lz, shared)) {
        pm_unlock(&g_lock);
        free(code);
        return CS_PREPARE_ADD_SAME;
    }
    j = cs_slot_locked();
    if (!j) {
        pm_unlock(&g_lock);
        free(code);
        return CS_PREPARE_ADD_REFUSED;
    }
    free(j->code);
    memset(j, 0, sizeof *j);
    j->content = content;
    j->lx = lx;
    j->ly = ly;
    j->lz = lz;
    j->shared = shared;
    j->len = len;
    j->order = ++g_order;
    j->request_ns = plat_ns();
    j->code = code;
    j->state = CS_PREPARE_QUEUED;
    pm_unlock(&g_lock);
    cs_wake();
    return CS_PREPARE_ADD_QUEUED;
}

int cs_prepare_take_queued(CsPrepareWork* work, CsPrepareJob** job) {
    CsPrepareJob* best = NULL;
    uint32_t i;
    if (!work || !job) return 0;
    *job = NULL;
    pm_lock(&g_lock);
    cs_init_locked();
    for (i = 0; i < CS_PREPARE_MAX; i++) {
        CsPrepareJob* j = &g_jobs[i];
        if (j->state != CS_PREPARE_QUEUED) continue;
        if (!best || j->order < best->order) best = j;
    }
    if (!best) {
        pm_unlock(&g_lock);
        return 0;
    }
    best->state = CS_PREPARE_MAKING;
    work->content = best->content;
    work->lx = best->lx;
    work->ly = best->ly;
    work->lz = best->lz;
    work->shared = best->shared;
    work->len = best->len;
    work->code = best->code;
    work->request_ns = best->request_ns;
    work->take_ns = plat_ns();
    *job = best;
    pm_unlock(&g_lock);
    return 1;
}

int cs_prepare_ready(CsPrepareJob* job, uint64_t key, void* result) {
    int ok = 0;
    pm_lock(&g_lock);
    cs_init_locked();
    if (job && job->state == CS_PREPARE_MAKING) {
        job->result = result;
        job->ready_key = key;
        free(job->code);
        job->code = NULL;
        job->state = CS_PREPARE_READY;
        pc_broadcast(&g_change);
        ok = 1;
    }
    pm_unlock(&g_lock);
    return ok;
}

int cs_prepare_failed(CsPrepareJob* job) {
    int ok = 0;
    pm_lock(&g_lock);
    cs_init_locked();
    if (job && job->state == CS_PREPARE_MAKING) {
        job->result = NULL;
        job->ready_key = 0;
        free(job->code);
        job->code = NULL;
        job->state = CS_PREPARE_FAILED;
        pc_broadcast(&g_change);
        ok = 1;
    }
    pm_unlock(&g_lock);
    return ok;
}

CsPrepareTake cs_prepare_take(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared, uint64_t key,
                              void** result, CsPrepareJob** waiting) {
    CsPrepareJob* j;
    CsPrepareTake take = CS_PREPARE_TAKE_NONE;
    if (result) *result = NULL;
    if (waiting) *waiting = NULL;
    shared = cs_prepare_shared(shared);
    pm_lock(&g_lock);
    cs_init_locked();
    j = cs_find_key_locked(content, lx, ly, lz, shared);
    if (j) {
        switch (j->state) {
        case CS_PREPARE_READY:
            if (j->ready_key != key) {
                take = CS_PREPARE_TAKE_OTHER_KEY;
            } else if (result) {
                *result = j->result;
                j->result = NULL;
                j->state = CS_PREPARE_TAKEN;
                take = CS_PREPARE_TAKE_READY;
            }
            break;
        case CS_PREPARE_QUEUED:
            free(j->code);
            j->code = NULL;
            j->state = CS_PREPARE_TAKEN;
            take = CS_PREPARE_TAKE_QUEUED;
            break;
        case CS_PREPARE_FAILED:
            take = CS_PREPARE_TAKE_FAILED;
            break;
        case CS_PREPARE_MAKING:
            if (waiting) *waiting = j;
            take = CS_PREPARE_TAKE_MAKING;
            break;
        default:
            break;
        }
    }
    pm_unlock(&g_lock);
    return take;
}

CsPrepareState cs_prepare_wait(CsPrepareJob* job) {
    CsPrepareState state;
    if (!job) return CS_PREPARE_FREE;
    pm_lock(&g_lock);
    cs_init_locked();
    while (job->state == CS_PREPARE_MAKING) pc_wait(&g_change, &g_lock, -1);
    state = job->state;
    pm_unlock(&g_lock);
    return state;
}

CsPrepareState cs_prepare_query(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared) {
    CsPrepareJob* j;
    CsPrepareState state = CS_PREPARE_FREE;
    shared = cs_prepare_shared(shared);
    pm_lock(&g_lock);
    cs_init_locked();
    j = cs_find_key_locked(content, lx, ly, lz, shared);
    if (j) state = j->state;
    pm_unlock(&g_lock);
    return state;
}

void cs_prepare_set_wake(void (*wake)(void)) { __atomic_store_n(&g_wake, wake, __ATOMIC_RELEASE); }

void cs_prepare_clear(void (*release)(void*)) {
    void* results[CS_PREPARE_MAX];
    uint32_t n = 0, i;
    pm_lock(&g_lock);
    cs_init_locked();
    for (i = 0; i < CS_PREPARE_MAX; i++) {
        CsPrepareJob* j = &g_jobs[i];
        if (j->state == CS_PREPARE_FREE) continue;
        if (j->state == CS_PREPARE_READY && j->result && n < CS_PREPARE_MAX) results[n++] = j->result;
        free(j->code);
        memset(j, 0, sizeof *j);
    }
    g_order = 0;
    pm_unlock(&g_lock);
    if (release)
        for (i = 0; i < n; i++) release(results[i]);
}
