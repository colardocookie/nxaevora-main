/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */
#ifndef SNX_W26_MODE_H
#define SNX_W26_MODE_H
#include <stdlib.h>

static inline int w26_flag(const char* s) {
    if (!s) return 0;
    return (*s == '0' || *s == '1') && !s[1] ? *s - '0' : -1;
}

/* Configuration eligibility alone never authorizes an instrumentation site. */
static inline int w26_requested(void) {
    int mode = w26_flag(getenv("SNX_ARCEUS_W26_JOIN"));
    if (mode != 1) return mode;
    if (w26_flag(getenv("SNX_ARCEUS_PERF_TIMES")) != 1 ||
        w26_flag(getenv("SNX_ARCEUS_ASAGIRI_PROFILE")) != 1) return -1;
    const char* conflicts[] = {
        "ASAGIRI_W26_STAGE_DIAG", "SNX_ARCEUS_ASAGIRI_W26_STAGE_DIAG",
        "ASAGIRI_W26_PIN_VIEW", "SNX_ARCEUS_ASAGIRI_W26_PIN_VIEW",
        "ASAGIRI_W26_STAGE_FAST", "SNX_ARCEUS_ASAGIRI_W26_STAGE_FAST",
        "SNX_ARCEUS_PROFILE", "SNX_ARCEUS_W23_DIAG", "SNX_ARCEUS_W23_GATES_ONLY",
        "SNX_ARCEUS_W24_CV", "SNX_ARCEUS_ASAGIRI_W24_DIAG", "ASAGIRI_W24_DIAG",
        "SNX_ARCEUS_W25_CV", "SNX_ARCEUS_W25_JOIN", "SNX_ARCEUS_W25_COUNT", "SNX_ARCEUS_W25_SPARSE"
    };
    for (unsigned i = 0; i < sizeof conflicts / sizeof *conflicts; ++i)
        if (w26_flag(getenv(conflicts[i]))) return -1;
    return 1;
}

#endif
