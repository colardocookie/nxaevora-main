/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/async_pipelines.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    const char* values[] = {NULL, "0", "1", "", "00", "01", "10", "2", "-1", "+1", " 1", "1 ", "1x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        CHECK(vk_async_pipelines_parse(values[i], &bad) == (i == 2));
        CHECK(bad == (i > 2));
        CHECK(vk_async_pipelines_parse(values[i], NULL) == (i == 2));
    }
    for (int mask = 0; mask < 32; mask++) {
        int enabled = mask & 1, xs = mask & 2, xfb = mask & 4, diff = mask & 8, storage = mask & 16;
        CHECK(vk_async_pipelines_allow_skip(enabled, xs, xfb, diff, storage, 36, 1) == (mask == 1));
        CHECK(vk_async_pipelines_allow_skip(enabled, xs, xfb, diff, storage, 6, 4) == (mask == 1));
    }
    CHECK(!vk_async_pipelines_allow_skip(1, 0, 0, 0, 0, 0, 4));
    CHECK(!vk_async_pipelines_allow_skip(1, 0, 0, 0, 0, 3, 1));
    CHECK(!vk_async_pipelines_allow_skip(1, 0, 0, 0, 0, 6, 1));
    CHECK(vk_async_pipelines_allow_skip(1, 0, 0, 0, 0, 7, 1));
    CHECK(vk_async_pipelines_allow_skip(1, 0, 0, 0, 0, 6, 2));
    return 0;
}
