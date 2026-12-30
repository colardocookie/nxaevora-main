/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <string.h>

extern int g_perf_dynamic_vi;

static inline int vk_dynamic_vi_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !v[0] || !strcmp(v, "0")) return 0;
    if (!strcmp(v, "1")) return 1;
    if (bad) *bad = 1;
    return 0;
}
