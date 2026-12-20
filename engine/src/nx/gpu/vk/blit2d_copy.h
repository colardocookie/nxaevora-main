/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_blit2d_copy_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value || !*value || (value[0] == '0' && !value[1])) return 0;
    if (value[0] == '1' && !value[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_blit2d_rect_unscaled(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                          int32_t dx, int32_t dy, int32_t X1, int32_t Y1) {
    if (x0 < 0 || y0 < 0 || dx < 0 || dy < 0) return 0;
    if (x1 <= x0 || y1 <= y0 || X1 <= dx || Y1 <= dy) return 0;
    return (x1 - x0) == (X1 - dx) && (y1 - y0) == (Y1 - dy);
}

static inline int vk_blit2d_use_depth_copy(int enabled, int unscaled, int xfer_ok) {
    return enabled && unscaled && xfer_ok;
}

static inline int vk_blit2d_use_color_copy(int enabled, int unscaled, int same_or_raw_bytes, int xfer_ok) {
    return enabled && unscaled && same_or_raw_bytes && xfer_ok;
}
