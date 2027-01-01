/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
#ifndef SNX_THREAD_PROFILE_H
#define SNX_THREAD_PROFILE_H
#include <stdint.h>

enum { PROF_MAIN, PROF_JOB1, PROF_JOB2, PROF_THREADS };
typedef struct {
    uint64_t svc_n, svc_ns, core_n, core_ns, cv_n, cv_ns;
} ThreadTimes;
typedef struct {
    ThreadTimes threads[PROF_THREADS];
    uint64_t pre_n, pre_ns, wake_n, signal_ns, resume_ns;
} ThreadProfile;
#endif
