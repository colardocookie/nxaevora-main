/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/maxwell/write_subpage.h"
#include <assert.h>
#include <stddef.h>

static void bounds(uint64_t a, uint64_t size, uint64_t page, int wrapped, unsigned first, unsigned last, int whole) {
    uint32_t k0, k1;
    int full;
    write_subpage_line_bounds(a, size, page, wrapped, &k0, &k1, &full);
    assert(k0 == first && k1 == last && full == whole);
}

int main(void) {
    const char* values[] = {NULL, "", "0", "1", "2", "3", "02", "-1", "1 ", " 2", "true"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        int want = i == 3 ? 1 : i == 4 ? 2 : 0;
        assert(write_subpage_parse(values[i], &bad) == want && bad == (i > 4));
        assert(write_subpage_parse(values[i], NULL) == want);
    }
    bounds(63, 1, 0, 0, 0, 0, 0);
    bounds(64, 1, 0, 0, 1, 1, 0);
    bounds(63, 2, 0, 0, 0, 1, 0);
    bounds(1, 4094, 0, 0, 0, 63, 0);
    bounds(4095, 4098, 0, 0, 63, 63, 0);
    bounds(4095, 4098, 1, 0, 0, 63, 1);
    bounds(4095, 4098, 2, 0, 0, 0, 0);
    bounds(UINT64_MAX - 8, 10, UINT64_MAX >> 12, 1, 63, 63, 0);
    for (int mode = 0; mode <= 2; mode++)
        for (int i = 0; i < 32; i++)
            assert(vk_buf_can_reuse_shash(mode, i & 1, i & 2, i & 4, i & 8, i & 16) == (mode == 2 && i == 9));
}
