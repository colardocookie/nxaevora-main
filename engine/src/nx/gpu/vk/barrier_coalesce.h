// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#pragma once

enum {
    VK_BARRIER_REPEAT = 1,
    VK_BARRIER_DATA_CACHE = 2,
    VK_BARRIER_IDLE = 4,
    VK_BARRIER_ALL = VK_BARRIER_REPEAT | VK_BARRIER_DATA_CACHE | VK_BARRIER_IDLE
};

static inline int vk_barrier_coalesce_parse(const char* v, int* bad) {
    *bad = v && *v && (*v < '0' || *v > '7' || v[1]);
    if (!v) return VK_BARRIER_ALL;
    return !*v || *bad ? 0 : *v - '0';
}

/* Only texture feedback (0), data cache (2) and idle waits (4) reach the full barrier path.
   Bits 1 and 2 independently rely on the resource trackers, even inside a rendering pass. A pass whose draws sample
   its own targets keeps every barrier: in it, the trackers order a read only after writes of the same pixel. */
static inline int vk_barrier_should_emit(int mode, int kind, int rp_open, int rp_feedback, int full_barrier_clean) {
    if ((unsigned)mode > VK_BARRIER_ALL || (kind != 0 && kind != 2 && kind != 4)) return 1;
    if (rp_feedback) return 1;
    if ((kind == 2 && (mode & VK_BARRIER_DATA_CACHE)) || (kind == 4 && (mode & VK_BARRIER_IDLE))) return 0;
    return !(mode & VK_BARRIER_REPEAT) || rp_open || !full_barrier_clean;
}
