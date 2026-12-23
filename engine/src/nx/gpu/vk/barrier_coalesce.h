// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#pragma once

enum {
    VK_BARRIER_REPEAT = 1,
    VK_BARRIER_DATA_CACHE = 2,
    VK_BARRIER_IDLE = 4,
    VK_BARRIER_FRAGMENT = 8,
    VK_BARRIER_DEFAULT = VK_BARRIER_REPEAT | VK_BARRIER_DATA_CACHE | VK_BARRIER_IDLE,
    VK_BARRIER_ALL = VK_BARRIER_DEFAULT | VK_BARRIER_FRAGMENT
};

static inline int vk_barrier_coalesce_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v) return VK_BARRIER_DEFAULT;
    if (!*v) return 0;
    if (v[0] >= '0' && v[0] <= '9' && !v[1]) return v[0] - '0';
    if (v[0] == '1' && v[1] >= '0' && v[1] <= '5' && !v[2]) return 10 + (v[1] - '0');
    if (bad) *bad = 1;
    return 0;
}

/* Fragment (0), data cache (2) and idle (4) can rely on resource tracking.
   Feedback passes keep every barrier because the trackers only order reads
   after writes of the same pixel within the pass. */
static inline int vk_barrier_should_emit(int mode, int kind, int rp_open, int rp_feedback, int full_barrier_clean) {
    if ((unsigned)mode > VK_BARRIER_ALL || (kind != 0 && kind != 2 && kind != 4)) return 1;
    if (rp_feedback) return 1;
    if ((kind == 0 && (mode & VK_BARRIER_FRAGMENT)) ||
        (kind == 2 && (mode & VK_BARRIER_DATA_CACHE)) ||
        (kind == 4 && (mode & VK_BARRIER_IDLE)))
        return 0;
    return !(mode & VK_BARRIER_REPEAT) || rp_open || !full_barrier_clean;
}
