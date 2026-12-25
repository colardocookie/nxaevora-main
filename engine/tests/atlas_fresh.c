/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/atlas_fresh.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    const char* values[] = {NULL, "0", "1", "", "00", "01", "2", "-1", "1 ", " 1"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        CHECK(vk_atlas_fresh_parse(values[i], &bad) == (i == 2));
        CHECK(bad == (i > 2));
        CHECK(vk_atlas_fresh_parse(values[i], NULL) == (i == 2));
    }
    const uint64_t limit = 4u << 20;
    const uint32_t r = VK_FORMAT_R8_UNORM, rg = VK_FORMAT_R8G8_UNORM, view = VK_IMAGE_VIEW_TYPE_2D;
    CHECK(vk_atlas_fresh_check(1, 0, r, 1, 1, view, limit));
    CHECK(vk_atlas_fresh_check(1, 0, rg, 1, 1, view, 65536));
    CHECK(!vk_atlas_fresh_check(1, 0, r, 1, 1, view, limit + 1));
    CHECK(!vk_atlas_fresh_check(1, 0, r, 2, 1, view, limit));
    CHECK(!vk_atlas_fresh_check(1, 0, r, 1, 2, view, limit));
    CHECK(!vk_atlas_fresh_check(1, 0, r, 1, 1, VK_IMAGE_VIEW_TYPE_2D_ARRAY, limit));
    CHECK(!vk_atlas_fresh_check(1, 0, VK_FORMAT_BC4_UNORM_BLOCK, 1, 1, view, limit));
    CHECK(!vk_atlas_fresh_check(1, 0, VK_FORMAT_R8G8B8A8_UNORM, 1, 1, view, limit));
    CHECK(vk_atlas_fresh_check(1, 1, VK_FORMAT_R8G8B8A8_UNORM, 2, 2, VK_IMAGE_VIEW_TYPE_2D_ARRAY, limit + 1));
    CHECK(!vk_atlas_fresh_check(0, 1, rg, 1, 1, view, limit));
    CHECK(!vk_atlas_fresh_check(0, 0, r, 1, 1, view, limit));
    return 0;
}
