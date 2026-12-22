/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_pend_bitmap_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if ((v[0] == '0' || v[0] == '1') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Bitmask of bits [lo..hi] inclusive within a 64-bit group word. Precondition: lo <= hi <= 63. */
static inline uint64_t vk_pend_group_mask(uint32_t lo, uint32_t hi) {
    return (~0ull >> (63u - (hi - lo))) << lo;
}
