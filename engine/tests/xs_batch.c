/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/xs_batch.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    const char* values[] = {NULL, "0", "1", "", "00", "01", "10", "2", "-1", "+1", " 1", "1 ", "1x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        int enabled = vk_xs_batch_parse(values[i], &bad);
        CHECK(enabled == (i == 2));
        CHECK(bad == (i > 2));
        CHECK(vk_xs_batch_parse(values[i], NULL) == enabled);
        for (int xs = 0; xs <= 1; xs++)
            for (int copy = 0; copy <= 1; copy++)
                CHECK(vk_xs_batch_keep_open(enabled, xs, copy) == (i == 2 && xs && !copy));
    }
    return 0;
}
