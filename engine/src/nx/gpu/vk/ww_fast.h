/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

#define VK_WW_FAST_SUBLEAF    (1u << 0) /* skip clean 64 KiB blocks (#302) */
#define VK_WW_FAST_ADVANCE    (1u << 1) /* advance a contiguous buffer's clean baseline (#302) */
#define VK_WW_FAST_SCAN_WIDE  (1u << 2) /* widen ww_scanner runs (64) and epoch window (64) */
#define VK_WW_FAST_COALESCE   (1u << 3) /* non-blocking 16-leaf read-ahead on GPU-thread misses */
#define VK_WW_FAST_MASK       15u

#define VK_WW_USED_MAX        64u
#define VK_WW_COALESCE_LEAVES 16u

static inline int vk_ww_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    unsigned n = 0;
    if (v[0] == '0' && v[1]) { /* reject leading zeros such as "01" */
        if (bad) *bad = 1;
        return 0;
    }
    for (const char* p = v; *p; p++) {
        if (*p < '0' || *p > '9') {
            if (bad) *bad = 1;
            return 0;
        }
        n = n * 10u + (unsigned)(*p - '0');
        if (n > VK_WW_FAST_MASK) {
            if (bad) *bad = 1;
            return 0;
        }
    }
    return (int)n;
}

static inline uint32_t vk_ww_scanner_run_max(int mode) {
    return ((unsigned)mode & VK_WW_FAST_SCAN_WIDE) ? 64u : 8u;
}

static inline uint32_t vk_ww_used_window(int mode) {
    return ((unsigned)mode & VK_WW_FAST_SCAN_WIDE) ? VK_WW_USED_MAX : 4u;
}

static inline uint64_t vk_ww_coalesce_limit(int mode) {
    return ((unsigned)mode & VK_WW_FAST_COALESCE) ? VK_WW_COALESCE_LEAVES : 0u;
}
