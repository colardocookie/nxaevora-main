// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#pragma once
#include <stdint.h>

static inline int vk_perf_cpu_fast_parse(const char* raw) {
    if (!raw) return 3;
    return raw[0] >= '1' && raw[0] <= '3' && !raw[1] ? raw[0] - '0' : 0;
}

/* Stage storage survives submit, including retired allocations. Frame recycle ends its lifetime. */
static inline int vk_staged_frame_can_reuse(int mode, int own, int owned_stage, int ww,
                                            uint64_t stage_frame, uint64_t frame) {
    return (mode & 1) && !own && !owned_stage && ww > 0 && stage_frame == frame;
}

static inline int vk_dyn_fast(int mode, int check) { return (mode & 2) && !check; }

static inline int vk_dyn_vpsc_need(int fast, int fresh, int valid, uint32_t dirty, uint32_t count,
                                   uint32_t old_count, uint32_t width, uint32_t height, uint32_t old_width,
                                   uint32_t old_height, int nudge, int old_nudge) {
    return !fast || fresh || !valid || dirty || count != old_count || width != old_width ||
           height != old_height || nudge != old_nudge;
}

static inline int vk_dyn_rast_need(int fast, int fresh, int valid, uint32_t dirty, uint32_t polygon,
                                   uint32_t old_polygon) {
    return !fast || fresh || !valid || dirty || polygon != old_polygon;
}

static inline int vk_dyn_stencil_need(int fast, int fresh, int valid, uint32_t dirty, int stencil, int old_stencil) {
    return !fast || fresh || !valid || dirty || stencil != old_stencil;
}
