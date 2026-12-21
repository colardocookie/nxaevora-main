// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#ifndef NX_GPU_VK_HOLD_WALK_H
#define NX_GPU_VK_HOLD_WALK_H

#include <stdint.h>

/* SNX_ARCEUS_PERF_HOLD_WALK (default 7, bits 0..2): reduce held-result walk
   overhead in buffer.c with XFB_HOLD enabled. Set 0 for the original walk. */
#define VK_HOLD_WALK_INLINE_SET    (1u << 0)
#define VK_HOLD_WALK_SKIP_DISJOINT (1u << 1)
#define VK_HOLD_WALK_SHARED_MAP    (1u << 2)
#define VK_HOLD_WALK_MASK          7u
#define VK_HOLD_WALK_INLINE_CAP    16u

static inline uint32_t vk_hold_walk_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v) return 7u;
    if (!*v) return 0u;
    if (v[0] >= '0' && v[0] <= '7' && !v[1]) return (uint32_t)(v[0] - '0');
    if (bad) *bad = 1;
    return 0u;
}

static inline int vk_hold_walk_inline_set(uint32_t mask) {
    return (mask & VK_HOLD_WALK_INLINE_SET) != 0u;
}

static inline int vk_hold_walk_skip_disjoint(uint32_t mask) {
    return (mask & VK_HOLD_WALK_SKIP_DISJOINT) != 0u;
}

static inline int vk_hold_walk_shared_map(uint32_t mask) {
    return (mask & VK_HOLD_WALK_SHARED_MAP) != 0u;
}

/* Fail closed whenever unmapped pages may exist on a side. */
static inline int vk_hold_walk_need_side(int pend_hit, int has_unmapped) {
    return pend_hit != 0 || has_unmapped != 0;
}

#endif
