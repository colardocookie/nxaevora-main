/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_pipe_overlap_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if (value[0] >= '0' && value[0] <= '7' && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_pipe_overlap_can_fire(int mode, int is_present, uint32_t id, uint32_t sync_n,
                                           uint32_t queued_incrs, uint64_t prev_gate, int idle) {
    return (mode & 1) && is_present && id < sync_n && !queued_incrs && prev_gate && idle;
}

static inline int vk_pipe_overlap_supersede(int mode) { return (mode & 2) != 0; }

static inline int vk_pipe_overlap_slice_now(int mode, int open, uint64_t elapsed, uint64_t target) {
    /* The submit interval is capped at 100 ms. */
    return elapsed >= target && (!(mode & 4) || !open || elapsed >= 8 * target);
}
