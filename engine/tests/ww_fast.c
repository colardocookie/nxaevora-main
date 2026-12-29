/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/ww_fast.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    int bad = 1;
    assert(!vk_ww_fast_parse(NULL, &bad) && !bad);
    assert(!vk_ww_fast_parse("", &bad) && !bad);
    const char* invalid[] = {"16", "-1", "+1", "01", "00", "1x", " 1", "1 ", "99", "4294967296"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        assert(!vk_ww_fast_parse(invalid[i], &bad) && bad);
        assert(!vk_ww_fast_parse(invalid[i], NULL));
    }
    assert(VK_WW_FAST_MASK == 15 && VK_WW_FAST_SUBLEAF == 1 && VK_WW_FAST_ADVANCE == 2);
    for (int mode = 0; mode <= 15; ++mode) {
        char v[4];
        snprintf(v, sizeof v, "%d", mode);
        assert(vk_ww_fast_parse(v, &bad) == mode && !bad);
        assert(vk_ww_fast_parse(v, NULL) == mode);
        assert(vk_ww_scanner_run_max(mode) == (mode & 4 ? 64u : 8u));
        assert(vk_ww_used_window(mode) == (mode & 4 ? 64u : 4u));
        assert(vk_ww_coalesce_limit(mode) == (mode & 8 ? 16u : 0u));
    }
    return 0;
}
