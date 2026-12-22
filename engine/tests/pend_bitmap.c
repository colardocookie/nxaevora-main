/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/pend_bitmap.h"
#include <assert.h>
#include <stddef.h>

int main(void) {
    int bad = 1;
    assert(!vk_pend_bitmap_parse(NULL, &bad) && !bad);
    assert(!vk_pend_bitmap_parse("", &bad) && !bad);
    assert(!vk_pend_bitmap_parse("0", &bad) && !bad);
    assert(vk_pend_bitmap_parse("1", &bad) == 1 && !bad);
    const char* invalid[] = {"2", "-1", "+1", "00", "01", "10", "1 ", " 1", "on"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        bad = 0;
        assert(!vk_pend_bitmap_parse(invalid[i], &bad) && bad);
        assert(!vk_pend_bitmap_parse(invalid[i], NULL));
    }
    for (uint32_t lo = 0; lo < 64; lo++) {
        uint64_t expected = 0;
        for (uint32_t hi = lo; hi < 64; hi++) {
            expected |= UINT64_C(1) << hi;
            assert(vk_pend_group_mask(lo, hi) == expected);
        }
    }
    return 0;
}
