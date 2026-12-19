// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#pragma once
#include <stdint.h>
#include <string.h>

enum { VK_DYN_UBO_MAX_PER_STAGE = 3, VK_POOL_TYPES_MAX = 6 };

static inline int vk_dyn_ubo_parse(const char* v, int* bad) {
    *bad = 0;
    if (!v) return 3;
    if (!*v) return 0;
    if (v[0] >= '0' && v[0] <= '3' && !v[1]) return v[0] - '0';
    *bad = 1;
    return 0;
}

static inline uint32_t vk_dyn_ubo_mask(int mode) {
    switch (mode) {
    case 1: return 1u << 6;
    case 2: return (1u << 5) | (1u << 6);
    case 3: return 1u | (1u << 5) | (1u << 6);
    default: return 0;
    }
}

static inline uint32_t vk_dyn_ubo_count(int mode) {
    return (uint32_t)__builtin_popcount(vk_dyn_ubo_mask(mode));
}

/* Vulkan consumes one offset for every dynamic binding in set and binding order, even if the shader skips it. */
static inline int vk_dyn_ubo_index(int mode, uint32_t slot) {
    const uint32_t mask = vk_dyn_ubo_mask(mode);
    if (slot > 6 || !(mask & (1u << slot))) return -1;
    return __builtin_popcount(mask & ((1u << slot) - 1u));
}

static inline int vk_dyn_ubo_fits_limit(int mode, uint32_t stage_sets, uint32_t limit) {
    return (uint64_t)vk_dyn_ubo_count(mode) * stage_sets <= limit;
}

static inline uint32_t vk_dyn_ubo_pool_types(int mode) {
    return vk_dyn_ubo_count(mode) ? VK_POOL_TYPES_MAX : VK_POOL_TYPES_MAX - 1;
}

/* The staging offset is already aligned. The 4 GiB boundary preserves the alignment of both parts. */
static inline void vk_dyn_ubo_split_offset(uint64_t off, uint64_t* base, uint32_t* dynamic) {
    *base = off & ~UINT64_C(0xffffffff);
    *dynamic = (uint32_t)(off - *base);
}

static inline int vk_dyn_ubo_offset(int mode, uint32_t slot, uint64_t* off, uint32_t* offsets) {
    const int i = vk_dyn_ubo_index(mode, slot);
    if (i < 0) return 0;
    vk_dyn_ubo_split_offset(*off, off, &offsets[i]);
    return 1;
}

static inline int vk_dyn_ubo_changed(const uint32_t* bound, const uint32_t* next, uint32_t count) {
    return count && memcmp(bound, next, count * sizeof *next) != 0;
}
