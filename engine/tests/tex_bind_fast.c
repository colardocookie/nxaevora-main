// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "nx/gpu/vk/tex_bind_fast.h"

static uint32_t f32_bits(float f) {
    uint32_t b;
    memcpy(&b, &f, sizeof b);
    return b;
}

static void test_parse_and_bits(void) {
    int bad = -1;
    assert(vk_tex_bind_fast_parse(NULL, &bad) == 0u && bad == 0);
    assert(vk_tex_bind_fast_parse("", &bad) == 0u && bad == 0);
    for (int i = 0; i <= 7; i++) {
        char buf[2] = {(char)('0' + i), '\0'};
        assert(vk_tex_bind_fast_parse(buf, &bad) == (uint32_t)i && bad == 0);
    }
    const char* invalids[] = {"8", "9", "-1", "00", "01", "1x", " 1", "0x7", "on"};
    for (size_t i = 0; i < sizeof invalids / sizeof invalids[0]; i++) {
        assert(vk_tex_bind_fast_parse(invalids[i], &bad) == 0u && bad == 1);
    }
    assert(vk_tex_bind_fast_parse("7", NULL) == 7u);
    assert(vk_tex_bind_fast_parse("9", NULL) == 0u);

    assert(!vk_tex_bind_fast_view(0u) && !vk_tex_bind_fast_sampler(0u) && !vk_tex_bind_fast_recheck(0u));
    assert(vk_tex_bind_fast_view(1u) && !vk_tex_bind_fast_sampler(1u) && !vk_tex_bind_fast_recheck(1u));
    assert(!vk_tex_bind_fast_view(2u) && vk_tex_bind_fast_sampler(2u) && !vk_tex_bind_fast_recheck(2u));
    assert(!vk_tex_bind_fast_view(4u) && !vk_tex_bind_fast_sampler(4u) && vk_tex_bind_fast_recheck(4u));
    assert(vk_tex_bind_fast_view(7u) && vk_tex_bind_fast_sampler(7u) && vk_tex_bind_fast_recheck(7u));
}

static void test_view_memo_hit(void) {
    assert(vk_tex_view_memo_hit(1, 1, 1, 1, 0, 0) == 1);
    assert(vk_tex_view_memo_hit(0, 1, 1, 1, 0, 0) == 0);
    assert(vk_tex_view_memo_hit(1, 0, 1, 1, 0, 0) == 0);
    assert(vk_tex_view_memo_hit(1, 1, 1, 2, 0, 0) == 0);
    assert(vk_tex_view_memo_hit(1, 1, 1, 1, 0, 1) == 0);
}

static void test_smp_memo_hit(void) {
    const uint32_t s0 = f32_bits(0.0f);
    const uint32_t s_neg = f32_bits(-0.5f);
    assert(vk_tex_smp_memo_hit(1, 1, 1, 1, 0, 0, 0, 0, 16, 16, s0, s0) == 1);
    assert(vk_tex_smp_memo_hit(0, 1, 1, 1, 0, 0, 0, 0, 16, 16, s0, s0) == 0);
    assert(vk_tex_smp_memo_hit(1, 0, 1, 1, 0, 0, 0, 0, 16, 16, s0, s0) == 0);
    assert(vk_tex_smp_memo_hit(1, 1, 1, 2, 0, 0, 0, 0, 16, 16, s0, s0) == 0);
    assert(vk_tex_smp_memo_hit(1, 1, 1, 1, 0, 1, 0, 0, 16, 16, s0, s0) == 0);
    assert(vk_tex_smp_memo_hit(1, 1, 1, 1, 0, 0, 0, 1, 16, 16, s0, s0) == 0);
    assert(vk_tex_smp_memo_hit(1, 1, 1, 1, 0, 0, 0, 0, 16, 4, s0, s0) == 0);
    assert(vk_tex_smp_memo_hit(1, 1, 1, 1, 0, 0, 0, 0, 16, 16, s0, s_neg) == 0);
}

static void test_recheck_clean(void) {
    assert(vk_tex_recheck_clean(0, 1, 100, 100, 50, 50, 7, 7, 1, 42, 42) == 1);
    /* Flipping any single condition must fail closed to 0. */
    assert(vk_tex_recheck_clean(1, 1, 100, 100, 50, 50, 7, 7, 1, 42, 42) == 0);
    assert(vk_tex_recheck_clean(0, 0, 100, 100, 50, 50, 7, 7, 1, 42, 42) == 0);
    assert(vk_tex_recheck_clean(0, 1, 99, 100, 50, 50, 7, 7, 1, 42, 42) == 0);
    assert(vk_tex_recheck_clean(0, 1, 100, 100, 49, 50, 7, 7, 1, 42, 42) == 0);
    assert(vk_tex_recheck_clean(0, 1, 100, 100, 50, 50, 6, 7, 1, 42, 42) == 0);
    assert(vk_tex_recheck_clean(0, 1, 100, 100, 50, 50, 7, 7, 0, 42, 42) == 0);
    assert(vk_tex_recheck_clean(0, 1, 100, 100, 50, 50, 7, 7, 1, 41, 42) == 0);
}

int main(void) {
    test_parse_and_bits();
    test_view_memo_hit();
    test_smp_memo_hit();
    test_recheck_clean();
    puts("tex_bind_fast: ok");
    return 0;
}
