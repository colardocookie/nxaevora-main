// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#ifndef NX_GPU_MAXWELL_CONST_FAST_H
#define NX_GPU_MAXWELL_CONST_FAST_H

#include <stdint.h>

/* SNX_ARCEUS_PERF_CONST_FAST (default 5, bits 0 and 2): reduce r3d_const_flush()
   stamps and per-slot NVN texture bind packets with 0 restoring the original path. */
#define GPU_CONST_FAST_NOCHANGE (1u << 0)
#define GPU_CONST_FAST_TEX_RUNS (1u << 2)
#define GPU_CONST_FAST_MASK     5u

static inline uint32_t gpu_const_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v) return 5u;
    if (!*v) return 0u;
    if (v[0] >= '0' && v[0] <= '5' && !v[1]) return (uint32_t)(v[0] - '0');
    if (bad) *bad = 1;
    return 0u;
}

static inline int gpu_const_fast_nochange(uint32_t mask) {
    return (mask & GPU_CONST_FAST_NOCHANGE) != 0u;
}

static inline int gpu_const_fast_tex_runs(uint32_t mask) {
    return (mask & GPU_CONST_FAST_TEX_RUNS) != 0u;
}

#endif
