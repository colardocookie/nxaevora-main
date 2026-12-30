/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <string.h>

extern int g_perf_dynamic_vi;
extern int g_perf_desc_recycle;

static inline int vk_perf_toggle(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !v[0] || !strcmp(v, "0")) return 0;
    if (!strcmp(v, "1")) return 1;
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_dynamic_vi_parse(const char* v, int* bad) { return vk_perf_toggle(v, bad); }
static inline int vk_desc_recycle_parse(const char* v, int* bad) { return vk_perf_toggle(v, bad); }
