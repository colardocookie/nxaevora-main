/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

enum { PSM_WAKE = 1, PSM_NOZERO = 2, PSM_NOTICE = 4, PSM_HELD_EXACT = 8 };
extern int g_perf_small;

static inline int vk_perf_small_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (*v >= '0' && *v <= '9' && !v[1]) return *v - '0';
    if (*v == '1' && v[1] >= '0' && v[1] <= '5' && !v[2]) return 10 + v[1] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_perf_small_mode(int mask, int times) {
    return times > 1 ? mask & ~PSM_NOTICE : mask;
}

static inline unsigned held_exact_slot(uint64_t addr) {
    return (unsigned)((addr * 0x9E3779B97F4A7C15ull) >> 53);
}
