/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_defer_clear_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if ((value[0] >= '0' && value[0] <= '2') && !value[1]) return value[0] - '0';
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

enum { VK_PC_COLOR = 1u, VK_PC_DEPTH = 2u, VK_PC_STENCIL = 4u };
enum {
    DC_REJ_PRED, DC_REJ_PARTIAL, DC_REJ_LAYER, DC_REJ_MASK, DC_REJ_BOUND, DC_REJ_SRGB,
    DC_REJ_EXTENT, DC_REJ_GROUP, DC_REJ_DS_PARTIAL, DC_REJ_DS_UNDEF, DC_REJ_COUNT
};

/* Only the endpoints survive both linear and sRGB attachment interpretations. */
static inline int vk_defer_clear_srgb_rgb_ok(float r, float g, float b) {
    return (r == 0.0f || r == 1.0f) && (g == 0.0f || g == 1.0f) && (b == 0.0f || b == 1.0f);
}

static inline int vk_defer_clear_color_ok_v2(int mode, int pred, int partial, uint32_t layer, uint32_t layers,
                                             uint32_t mask, int bound, int srgb, int srgb_rgb_ok) {
    if (mode == 1) return vk_defer_clear_color_ok(1, pred, partial, layer, layers, mask, bound, srgb);
    return mode >= 2 && !pred && !partial && !layer && layers == 1 && mask == 15 && (!srgb || srgb_rgb_ok);
}

static inline int vk_defer_clear_depth_ok_v2(int mode, int pred, int partial, uint32_t layer, uint32_t layers,
                                             uint32_t v, int stencil, int bound, int defined) {
    if (mode == 1) return vk_defer_clear_depth_ok(1, pred, partial, layer, layers, v, stencil, bound);
    return mode >= 2 && !pred && !partial && !layer && layers == 1 && ((v & 1) || (stencil && (v & 2))) &&
           (!stencil || (v & 3) == 3 || defined);
}
