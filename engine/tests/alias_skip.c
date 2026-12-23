/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/maxwell/alias_skip.h"
#include <assert.h>
#include <stddef.h>

int main(void) {
    int bad = 1;
    assert(!gpu_alias_skip_parse(NULL, &bad) && !bad);
    assert(!gpu_alias_skip_parse("", &bad) && !bad);
    assert(!gpu_alias_skip_parse("0", &bad) && !bad);
    assert(gpu_alias_skip_parse("1", &bad) == 1 && !bad);
    const char* invalid[] = {"2", "-1", "+1", "00", "01", "10", "1 ", " 1", "on"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        bad = 0;
        assert(!gpu_alias_skip_parse(invalid[i], &bad) && bad);
        assert(!gpu_alias_skip_parse(invalid[i], NULL));
    }
    const uint64_t top = UINT64_C(1) << 40;
    assert(!gpu_alias_skip_range_ok(0, 0));
    assert(gpu_alias_skip_range_ok(0, top));
    assert(gpu_alias_skip_range_ok(0x1800, 0x1000));
    assert(gpu_alias_skip_range_ok(top - 1, 1));
    assert(!gpu_alias_skip_range_ok(top - 4, 8));
    assert(!gpu_alias_skip_range_ok(top, 1));
    assert(!gpu_alias_skip_range_ok(UINT64_MAX - 4, 8));
    return 0;
}
