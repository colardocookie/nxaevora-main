// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include "nx/gpu/vk/barrier_coalesce.h"
#include <assert.h>
#include <stdio.h>

static void check_parse(const char* value, int expected, int invalid) {
    int bad = -1;
    assert(vk_barrier_coalesce_parse(value, &bad) == expected && bad == invalid);
    assert(vk_barrier_coalesce_parse(value, NULL) == expected);
}

int main(void) {
    check_parse(NULL, 7, 0);
    check_parse("", 0, 0);
    for (int mode = 0; mode <= 15; mode++) {
        char value[3];
        snprintf(value, sizeof value, "%d", mode);
        check_parse(value, mode, 0);
    }
    const char* invalid[] = {"16", "19", "20", "00", "01", "07", "08", "-1", "0x7", " 1",
                             "15 ", "2 ", "1x", "/", "on", "100", "+1", "1\n", "1/"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; i++) check_parse(invalid[i], 0, 1);
    for (int mode = -1; mode <= 17; mode++)
        for (int kind = -1; kind <= 6; kind++)
            for (int pass = 0; pass <= 2; pass++) /* none, open, open with feedback */
                for (int clean = 0; clean <= 1; clean++) {
                    const int open = pass > 0, feedback = pass == 2;
                    int skip = 0;
                    if (mode >= 1 && mode <= 15 && !feedback) {
                        const int prior = mode % 8;
                        if (kind == 0) skip = mode >= 8;
                        if (kind == 2) skip = prior == 2 || prior == 3 || prior == 6 || prior == 7;
                        if (kind == 4) skip = prior >= 4;
                        if ((kind == 0 || kind == 2 || kind == 4) && mode % 2 && clean && !open) skip = 1;
                    }
                    assert(vk_barrier_should_emit(mode, kind, open, feedback, clean) == !skip);
                }
    puts("barrier_coalesce PASS");
    return 0;
}
