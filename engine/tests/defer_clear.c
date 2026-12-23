/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/defer_clear.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>

int main(void) {
    const char* values[] = {NULL, "0", "1", "2", "3", "", "4", "-1", "01", "1x", "03", "3x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        assert(vk_defer_clear_parse(values[i], &bad) == (i && i < 5 ? (int)i - 1 : 0));
        assert(bad == (i >= 5));
    }
    const VkDcRect full = {0, 0, 64, 33}, sub = {1, 2, 60, 30}, wide = {1, 0, UINT32_MAX, 1};
    assert(vk_dc_rect_is_full(full, 64, 33) && !vk_dc_rect_is_full(sub, 60, 30));
    assert(vk_dc_rect_fits(sub, 61, 32) && !vk_dc_rect_fits(sub, 60, 32) && !vk_dc_rect_fits(sub, 61, 31));
    assert(!vk_dc_rect_fits(wide, UINT32_MAX, 1) && !vk_dc_rect_fits((VkDcRect){-1, 0, 1, 1}, 2, 2));
    assert(!vk_dc_rect_fits((VkDcRect){0, 0, 0, 1}, 1, 1));
    assert(!vk_dc_rect_covers(full, wide) && vk_dc_rect_covers(full, sub));
    assert(vk_defer_clear_rect_compat(0, full, VK_PC_COLOR, sub));
    assert(!vk_defer_clear_rect_compat(VK_PC_COLOR, full, VK_PC_COLOR, sub));
    assert(vk_defer_clear_rect_compat(VK_PC_COLOR, sub, VK_PC_COLOR, full));
    assert(!vk_defer_clear_rect_compat(VK_PC_DEPTH, sub, VK_PC_STENCIL, full));
    assert(vk_defer_clear_rect_compat(VK_PC_DEPTH, sub, VK_PC_STENCIL, sub));
    assert(vk_defer_clear_rect_compat(VK_PC_DEPTH, sub, VK_PC_DEPTH | VK_PC_STENCIL, full));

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
            assert(vk_defer_clear_color_ok_v3(mode, pred, partial, 1, layer, layers, mask, bound, fmt, ok, 1) == color);
            assert(!vk_defer_clear_color_ok_v3(mode, pred, partial, 0, layer, layers, mask, bound, fmt, ok, 1));
            for (int v = 0; v <= 3; v++) {
                int depth = mode == 2 ? !(i & 15) && (fmt ? v == 3 || (v && ok) : v & 1)
                                      : vk_defer_clear_depth_ok(mode, pred, partial, layer, layers, v, fmt, bound);
                assert(vk_defer_clear_depth_ok_v2(mode, pred, partial, layer, layers, v, fmt, bound, ok) == depth);
                assert(vk_defer_clear_depth_ok_v3(mode, pred, partial, 1, layer, layers, v, fmt, bound, ok) == depth);
                assert(!vk_defer_clear_depth_ok_v3(mode, pred, partial, 0, layer, layers, v, fmt, bound, ok));
            }
        }
        for (int all = 0; all <= 1; all++) {
            int valid = !pred && !layer && layers == 1;
            int color = valid && mask == 15 && (!fmt || ok) && (all || ok);
            assert(vk_defer_clear_color_ok_v3(3, pred, partial, all, layer, layers, mask, bound, fmt, ok, ok) == color);
            for (int v = 0; v <= 3; v++) {
                int depth = valid && (fmt ? v && (ok || (all && v == 3)) : (v & 1) && (ok || all));
                assert(vk_defer_clear_depth_ok_v3(3, pred, partial, all, layer, layers, v, fmt, bound, ok) == depth);
            }
        }
    }
}
