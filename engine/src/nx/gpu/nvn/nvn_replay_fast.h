/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

#define NVN_REPLAY_FAST_LIST_REDUND 1u
#define NVN_REPLAY_FAST_VKLOCK_SPAN 2u
#define NVN_REPLAY_FAST_MACRO_INST 4u
#define NVN_REPLAY_FAST_MASK 7u

static inline int nvn_replay_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (*v >= '0' && *v <= '7' && !v[1]) return *v - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline unsigned nvn_list_slot(uint64_t handle) {
    return (unsigned)((handle * 0x9E3779B97F4A7C15ull) >> 58);
}
