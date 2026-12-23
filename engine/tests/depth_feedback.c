/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/depth_feedback.h"
#include <assert.h>
#include <stddef.h>

static void check_parse(void) {
    const char* values[] = {NULL, "", "0", "1", "2", "3", "-1", "10", "02", "1 ", "+2"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        int mode = i == 3 ? 1 : i == 4 ? 2 : 0;
        assert(vk_depth_fb_parse(values[i], &bad) == mode);
        assert(bad == (i > 4));
        assert(vk_depth_fb_parse(values[i], NULL) == mode);
    }
}

static void check_stencil(void) {
    const uint32_t ops[] = {1, 0x1e00, 0, 2, 3, 0x1e01, 4, 5, 6, 7, 8, 0x150a, 0x8507, 0x8508, UINT32_MAX};
    const uint32_t masks[] = {0, 0xff, 0x100, 0x80};
    for (unsigned i = 0; i < sizeof ops / sizeof *ops; i++) {
        assert(vk_stencil_op_is_keep(ops[i]) == (i < 2));
        for (unsigned j = 0; j < 4; j++) {
            uint32_t m = masks[j];
            int writes = (j == 1 || j == 3) && i >= 2;
            assert(vk_stencil_face_writes(m, ops[i], 1, 1) == writes);
            assert(vk_stencil_face_writes(m, 1, ops[i], 1) == writes);
            assert(vk_stencil_face_writes(m, 1, 1, ops[i]) == writes);
        }
    }
    for (int mode = 0; mode <= 2; mode++) {
        for (unsigned i = 0; i < 256; i++) {
            int has = i & 1, enabled = i & 2, two = i & 4;
            uint32_t front = i & 8 ? 0xff : 0x100, back = i & 16 ? 0x80 : 0;
            int fw = i & 32, bw = i & 64;
            uint32_t op = i & 128 ? 0x1e00 : 1;
            int expect = has && enabled && (((i & 8) && (!mode || fw)) || (two && (i & 16) && (!mode || bw)));
            assert(vk_depth_stencil_writes(mode, has, enabled, two, front, op, fw ? 2 : op, op,
                                           back, bw ? 3 : op, op, op) == expect);
            assert(vk_depth_stencil_writes(mode, has, enabled, two, front, fw ? 3 : op, op, op,
                                           back, op, bw ? 5 : op, op) == expect);
            assert(vk_depth_stencil_writes(mode, has, enabled, two, front, op, op, fw ? 6 : op,
                                           back, op, op, bw ? 7 : op) == expect);
        }
    }
}

int main(void) {
    check_parse();
    check_stencil();
    for (int mode = 0; mode <= 2; mode++)
        for (unsigned i = 0; i < 128; i++)
            assert(vk_depth_fb_can_loop(mode, i & 1, i & 2, i & 4, i & 8, i & 16, i & 32, i & 64) ==
                   (mode == 2 && i == 0x37));
    assert(VK_FB_DEPTH_BIT == 256 && VK_FB_COLOR_MASK == 255);
    for (uint32_t fb = 0; fb < 1024; fb++) {
        uint32_t color = (fb & 255) != 0, depth = (fb & 256) != 0;
        assert(vk_depth_fb_pipe_key(fb, 1) == 0);
        assert(vk_depth_fb_pipe_key(fb, 0) == color + 2 * depth);
        assert(vk_depth_fb_aspects(fb, 0) == color + 2 * depth);
        assert(vk_depth_fb_aspects(fb, 1) == color + 6 * depth);
        assert(vk_depth_fb_ordered(fb) == 255 * color + 256 * depth);
    }
}
