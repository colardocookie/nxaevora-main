// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include "nx/gpu/vk/barrier_coalesce.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    const char* values[] = {NULL, "", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "00", "01",
                            "10", "-1", "0x7", " 1", "2 ", "1x", "/", "on"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        assert(vk_barrier_coalesce_parse(values[i], &bad) == (!i ? 7 : i >= 2 && i < 10 ? (int)i - 2 : 0));
        assert(bad == (i >= 10));
    }
    for (int mode = -1; mode <= 9; mode++)
        for (int kind = -1; kind <= 6; kind++)
            for (int pass = 0; pass <= 2; pass++) /* none, open, open with feedback */
                for (int clean = 0; clean <= 1; clean++) {
                    const int open = pass > 0, feedback = pass == 2;
                    int skip = 0;
                    if (mode >= 1 && mode <= 7 && !feedback) {
                        if (kind == 2) skip = mode == 2 || mode == 3 || mode == 6 || mode == 7;
                        if (kind == 4) skip = mode >= 4;
                        if ((kind == 0 || kind == 2 || kind == 4) && mode % 2 && clean && !open) skip = 1;
                    }
                    assert(vk_barrier_should_emit(mode, kind, open, feedback, clean) == !skip);
                }
    puts("barrier_coalesce PASS");
    return 0;
}
