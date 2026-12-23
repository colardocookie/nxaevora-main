/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_pipe_overlap_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if ((value[0] == '0' || value[0] == '1') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_pipe_overlap_can_fire(int enabled, int is_present, uint32_t id, uint32_t sync_n,
                                           uint32_t queued_incrs, uint64_t prev_gate) {
    return enabled && is_present && id < sync_n && !queued_incrs && prev_gate;
}
