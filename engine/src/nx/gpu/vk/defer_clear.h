/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_defer_clear_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if ((value[0] == '0' || value[0] == '1') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_defer_clear_color_ok(int enabled, int pred, int scissored, uint32_t layer, uint32_t layers,
                                          uint32_t mask, int bound, int srgb) {
    return enabled && !pred && !scissored && !layer && layers == 1 && mask == 15 && !bound && !srgb;
}

static inline int vk_defer_clear_depth_ok(int enabled, int pred, int scissored, uint32_t layer, uint32_t layers,
                                          uint32_t v, int stencil, int bound) {
    return enabled && !pred && !scissored && !layer && layers == 1 && !bound &&
           (stencil ? (v & 3) == 3 : (v & 1) != 0);
}
