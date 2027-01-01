/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
#ifndef SNX_THREAD_PROFILE_H
#define SNX_THREAD_PROFILE_H
#include <stdint.h>

enum { PROF_MAIN, PROF_JOB1, PROF_JOB2, PROF_RW0, PROF_RW1, PROF_RW2, PROF_RW_OVERFLOW,
       PROF_OTHER, PROF_UNKNOWN, PROF_THREADS, PROF_WORKERS = PROF_RW_OVERFLOW - PROF_RW0 };
typedef struct {
    uint64_t svc_n, svc_ns, core_n, core_ns, cv_n, cv_ns;
    uint64_t pad[2]; /* one cache line per writer */
} ThreadTimes;
typedef struct {
    ThreadTimes threads[PROF_THREADS];
    uint64_t worker_id[PROF_WORKERS], lookups, negative;
    uint64_t pre_n, pre_ns, wake_n, signal_ns, resume_ns;
} ThreadProfile;
#endif
