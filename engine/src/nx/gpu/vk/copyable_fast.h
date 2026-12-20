/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_copyable_fast_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if (value[0] >= '0' && value[0] <= '3' && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}
static inline int vk_copyable_fast_check(int mode) { return mode & 1; }
static inline int vk_copyable_fast_blit(int mode) { return (mode & 2) != 0; }

/* Covering every pixel avoids reading the old rows. The backing can still contain padding. */
static inline int vk_blit_full_overwrite(int enabled, int bl, uint32_t x0, uint32_t y0, uint32_t nb, uint32_t rows,
                                         uint32_t wb, uint32_t pitch, uint32_t h, uint64_t dlo, uint64_t dhi,
                                         uint64_t span) {
    return enabled && !x0 && !y0 && rows == h &&
           (bl ? nb == wb && !dlo && dhi == span : nb == pitch && (uint64_t)pitch * rows == span);
}
static inline int vk_blit_no_padding(uint32_t wb, uint32_t h, uint32_t bh, uint32_t bd, uint32_t z) {
    return !(wb & 63) && bh < 29 && !(h & ((8u << bh) - 1)) && !bd && !z;
}
/* Only complete block rows are padding-free in a single slice with whole GOBs across. */
static inline uint64_t vk_blit_full_gob_bytes(uint32_t wb, uint32_t h, uint32_t bh, uint32_t bd, uint32_t z,
                                              uint64_t span) {
    if ((wb & 63u) || bh >= 29 || bd || z) return 0;
    uint64_t bytes = (uint64_t)wb * (h & ~((8u << bh) - 1));
    return bytes <= span ? bytes : 0;
}
