/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/defer_clear.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>

int main(void) {
    const char* values[] = {NULL, "0", "1", "2", "", "3", "-1", "01", "1x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        assert(vk_defer_clear_parse(values[i], &bad) == (i && i < 4 ? (int)i - 1 : 0));
        assert(bad == (i >= 4));
    }
    const float rgb[] = {0, 1, 0.5f, -0.5f, 1.5f, NAN};
    for (int r = 0; r < 6; r++)
        for (int g = 0; g < 6; g++)
            for (int b = 0; b < 6; b++)
                assert(vk_defer_clear_srgb_rgb_ok(rgb[r], rgb[g], rgb[b]) == (r < 2 && g < 2 && b < 2));

    for (int i = 0; i < 256; i++) {
        int pred = i & 1, partial = i & 2, layer = i & 4, layers = i & 8 ? 2 : 1;
        int bound = i & 16, fmt = i & 32, ok = i & 64, mask = i & 128 ? 7 : 15;
        for (int mode = 0; mode <= 2; mode++) {
            int color = mode == 2 ? !(i & 15) && mask == 15 && (!fmt || ok)
                                  : vk_defer_clear_color_ok(mode, pred, partial, layer, layers, mask, bound, fmt);
            assert(vk_defer_clear_color_ok_v2(mode, pred, partial, layer, layers, mask, bound, fmt, ok) == color);
            for (int v = 0; v <= 3; v++) {
                int depth = mode == 2 ? !(i & 15) && (fmt ? v == 3 || (v && ok) : v & 1)
                                      : vk_defer_clear_depth_ok(mode, pred, partial, layer, layers, v, fmt, bound);
                assert(vk_defer_clear_depth_ok_v2(mode, pred, partial, layer, layers, v, fmt, bound, ok) == depth);
            }
        }
    }
}
