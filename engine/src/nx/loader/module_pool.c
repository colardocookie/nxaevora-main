/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
#include "nx/loader/module_pool.h"
#include "nx/loader/module.h"
#include "common/cpu/recompiler/workers.h"
#include "common/utilities/common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const SnxUnitPool* pool;
    size_t next, done;
    int failed;
    char error[1024];
    SnxWorkLock lock;
} Queue;

static void worker(void* arg) {
    Queue* q = (Queue*)arg;
    const SnxUnitPool* pool = q->pool;
    char error[1024], name[32], *label;
    double start, seconds;
    for (;;) {
        size_t i;
        int rc;
        snx_work_lock(&q->lock);
        if (pool->abortable && snx_abort_requested() && !q->failed) {
            q->failed = 1;
            snprintf(q->error, sizeof(q->error), "aborted by the player, %zu of %zu code units compiled", q->done,
                     pool->count);
        }
        if (q->failed || q->next == pool->count) {
            snx_work_unlock(&q->lock);
            return;
        }
        i = q->next++;
        snx_work_unlock(&q->lock);
        error[0] = 0;
        start = snx_seconds();
        rc = pool->compile(pool->context, i, error, sizeof(error));
        seconds = snx_seconds() - start;
        label = (rc || !pool->label) ? NULL : pool->label(pool->context, i);
        snx_work_lock(&q->lock);
        ++q->done;
        if (rc && !q->failed) {
            q->failed = 1;
            snprintf(q->error, sizeof(q->error), "%s", error);
        }
        if (label) {
            /* every unit: a line every few seconds or minutes, whichever the machine manages; + 1, the descriptor */
            sprintf(name, "code_%03lu", (unsigned long)i);
            snx_report_unit(q->done, pool->count + 1, name, label, pool->units[i].reused, seconds);
        }
        snx_work_unlock(&q->lock);
        free(label);
    }
}

int snx_unit_pool_run(const SnxUnitPool* pool, char* error, size_t error_size) {
    Queue q;
    unsigned jobs = pool->jobs;
    memset(&q, 0, sizeof(q));
    q.pool = pool;
    if (snx_work_lock_init(&q.lock)) {
        snprintf(error, error_size, "cannot initialise worker mutex");
        return -1;
    }
    if (jobs > pool->count) jobs = (unsigned)pool->count;
    if (jobs < 1) jobs = 1;
    snx_run_workers(jobs, worker, &q);
    snx_work_lock_destroy(&q.lock);
    if (q.failed) snprintf(error, error_size, "%s", q.error);
    return q.failed;
}

const char* snx_module_base_name(const char* path) {
    const char *name = path, *s;
    for (s = path; *s; ++s)
        if (*s == '/' || *s == '\\') name = s + 1;
    return name;
}
