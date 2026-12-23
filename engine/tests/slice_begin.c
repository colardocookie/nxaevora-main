/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/slice_begin.h"
#include <assert.h>
#include <stddef.h>

int main(void) {
    int bad = 1;
    assert(!vk_slice_begin_parse(NULL, &bad) && !bad);
    assert(!vk_slice_begin_parse("", &bad) && !bad);
    assert(!vk_slice_begin_parse("0", &bad) && !bad);
    assert(vk_slice_begin_parse("1", &bad) == 1 && !bad);
    const char* invalid[] = {"2", "-1", "+1", "00", "01", "10", "1 ", " 1", "on"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        bad = 0;
        assert(!vk_slice_begin_parse(invalid[i], &bad) && bad);
        assert(!vk_slice_begin_parse(invalid[i], NULL));
    }
    assert(vk_slice_elapsed_ns(17, 5) == 12);
    assert(vk_slice_elapsed_ns(5, 5) == 0);
    assert(vk_slice_elapsed_ns(4, 5) == 0);
    assert(vk_slice_elapsed_ns(0, UINT64_MAX) == 0);
    assert(vk_slice_elapsed_ns(UINT64_MAX, UINT64_MAX) == 0);
    assert(vk_slice_elapsed_ns(UINT64_MAX, UINT64_MAX - 1) == 1);
    assert(vk_slice_elapsed_ns(UINT64_MAX, 0) == UINT64_MAX);
    return 0;
}
