/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once

#define VK_WW_FAST_SUBLEAF (1u << 0) /* skip clean 64 KiB blocks */
#define VK_WW_FAST_ADVANCE (1u << 1) /* advance a contiguous buffer's clean baseline */
#define VK_WW_FAST_MASK    3u

static inline int vk_ww_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] >= '0' && v[0] <= '3' && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}
