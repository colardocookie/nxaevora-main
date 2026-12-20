/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/present_fast.h"
#include <assert.h>
#include <stddef.h>

static void check_parse(void) {
    const char* values[] = {NULL, "", "0", "1", "2", "3", "-1", "10", "02", "1 ", "+2"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        int mode = i == 3 ? 1 : i == 4 ? 2 : 0;
        assert(vk_present_fast_parse(values[i], &bad) == mode);
        assert(bad == (i > 4));
        assert(vk_present_fast_parse(values[i], NULL) == mode);
    }
}

int main(void) {
    check_parse();
    for (unsigned i = 0; i < 128; i++)
        assert(vk_present_full_cover(!(i & 1), i & 2 ? 0 : 1920, i & 4 ? 0 : 1080, i & 8 ? -1 : 0,
                                     i & 16 ? 1 : 0, i & 32 ? 2559 : 2560, i & 64 ? 1439 : 1440, 2560, 1440) ==
               (i == 0));
    for (int mode = 0; mode <= 2; mode++) {
        for (unsigned i = 0; i < 512; i++)
            assert(vk_present_fast_use_merge(mode, !(i & 1), !(i & 2), !(i & 4), i & 8, !(i & 16), !(i & 32),
                                             i & 64, !(i & 128), !(i & 256)) == (mode == 2 && !i));
        for (int cover = 0; cover <= 1; cover++)
            for (int scaled = 0; scaled <= 1; scaled++)
                assert(vk_present_fast_skip_clear(mode, cover, scaled) == (mode && cover && !scaled));
    }
    assert(vk_present_wait_stage_kind(0, 0) == VK_PRESENT_WAIT_CLEAR);
    assert(vk_present_wait_stage_kind(0, 1) == VK_PRESENT_WAIT_BLIT);
    assert(vk_present_wait_stage_kind(1, 0) == VK_PRESENT_WAIT_COLOR);
    assert(vk_present_wait_stage_kind(1, 1) == VK_PRESENT_WAIT_COLOR);
}
