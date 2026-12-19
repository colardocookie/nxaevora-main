// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include <assert.h>
#include <stdio.h>

#include "nx/gpu/vk/upscaler_fast.h"

static void test_parse(void) {
    int bad = -1;
    assert(vk_upscaler_fast_parse(NULL, &bad) == 1 && bad == 0);
    assert(vk_upscaler_fast_parse("", &bad) == 0 && bad == 0);
    assert(vk_upscaler_fast_parse("0", &bad) == 0 && bad == 0);
    assert(vk_upscaler_fast_parse("1", &bad) == 1 && bad == 0);
    assert(vk_upscaler_fast_parse("1", NULL) == 1);

    const char* invalid[] = {"2", "-1", "01", "10", "true", " 1", "1a"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        bad = 0;
        assert(vk_upscaler_fast_parse(invalid[i], &bad) == 0 && bad == 1);
    }
}

static void test_fmt_cache(void) {
    VkUpscalerFmtCache c = {0};
    assert(vk_upscaler_fmt_cache_fits(&c, 1920, 1080, 16384, 16384) == 0);
    VkUpscalerFmtCache unchecked = {.checked = 0, .ok = 1, .max_w = 4096, .max_h = 2160};
    assert(vk_upscaler_fmt_cache_fits(&unchecked, 1920, 1080, 16384, 16384) == 0);
    VkUpscalerFmtCache failed = {.checked = 1, .ok = 0, .max_w = 4096, .max_h = 2160};
    assert(vk_upscaler_fmt_cache_fits(&failed, 1920, 1080, 16384, 16384) == 0);

    vk_upscaler_fmt_cache_store(&c, 0, 8192, 8192);
    assert(c.checked == 1 && c.ok == 0 && c.max_w == 0 && c.max_h == 0);
    assert(vk_upscaler_fmt_cache_fits(&c, 1280, 720, 16384, 16384) == 0);

    vk_upscaler_fmt_cache_store(&c, 1, 4096, 2160);
    assert(vk_upscaler_fmt_cache_fits(&c, 3840, 2160, 4096, 4096) == 1);
    assert(vk_upscaler_fmt_cache_fits(&c, 4096, 2160, 4096, 2160) == 1);
    assert(vk_upscaler_fmt_cache_fits(&c, 4097, 2160, 8192, 8192) == 0);
    assert(vk_upscaler_fmt_cache_fits(&c, 3840, 2161, 8192, 8192) == 0);
    assert(vk_upscaler_fmt_cache_fits(&c, 3840, 2160, 3839, 8192) == 0);
    assert(vk_upscaler_fmt_cache_fits(&c, 3840, 2160, 8192, 2159) == 0);
}

static void test_motion_barrier_skip(void) {
    assert(vk_upscaler_skip_before_motion_barrier(0, 0) == 0);
    assert(vk_upscaler_skip_before_motion_barrier(0, 1) == 0);
    assert(vk_upscaler_skip_before_motion_barrier(1, 0) == 0);
    assert(vk_upscaler_skip_before_motion_barrier(1, 1) == 1);
}

int main(void) {
    test_parse();
    test_fmt_cache();
    test_motion_barrier_skip();
    printf("upscaler_fast: all tests passed\n");
    return 0;
}
