// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#ifndef NX_GPU_MAXWELL_CONST_FAST_H
#define NX_GPU_MAXWELL_CONST_FAST_H

#include <stdint.h>

/* SNX_ARCEUS_PERF_CONST_FAST (default 7, bits 0..2): reduce r3d_const_flush()
   stamps and per-slot NVN texture bind packets with 0 restoring the original path. */
#define GPU_CONST_FAST_NOCHANGE (1u << 0)
#define GPU_CONST_FAST_BATCH    (1u << 1)
#define GPU_CONST_FAST_TEX_RUNS (1u << 2)
#define GPU_CONST_FAST_MASK     7u
#define GPU_CONST_BATCH_MAX     32u

static inline uint32_t gpu_const_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v) return GPU_CONST_FAST_MASK;
    if (!*v) return 0u;
    if (v[0] >= '0' && v[0] <= '7' && !v[1]) return (uint32_t)(v[0] - '0');
    if (bad) *bad = 1;
    return 0u;
}

static inline int gpu_const_fast_nochange(uint32_t mask) {
    return (mask & GPU_CONST_FAST_NOCHANGE) != 0u;
}

static inline int gpu_const_fast_batch(uint32_t mask) {
    return (mask & GPU_CONST_FAST_BATCH) != 0u;
}

static inline int gpu_const_fast_tex_runs(uint32_t mask) {
    return (mask & GPU_CONST_FAST_TEX_RUNS) != 0u;
}

/* Merge [gva, gva + size) into [*prev_gva, *prev_gva + *prev_size) when both
   lie completely within the same 4 KiB GPU page. Returns 1 if merged. */
static inline int gpu_const_batch_try_merge(uint64_t* prev_gva, uint64_t* prev_size, uint64_t gva, uint64_t size) {
    if (!size || !*prev_size) return 0;
    const uint64_t p_lo = *prev_gva, p_hi = p_lo + *prev_size;
    const uint64_t n_lo = gva, n_hi = n_lo + size;
    if (p_hi < p_lo || n_hi < n_lo) return 0;
    const uint64_t p_page = p_lo >> 12;
    if (((p_hi - 1u) >> 12) != p_page) return 0;
    if ((n_lo >> 12) != p_page || ((n_hi - 1u) >> 12) != p_page) return 0;
    const uint64_t lo = p_lo < n_lo ? p_lo : n_lo;
    const uint64_t hi = p_hi > n_hi ? p_hi : n_hi;
    *prev_gva = lo;
    *prev_size = hi - lo;
    return 1;
}

#endif
