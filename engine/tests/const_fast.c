// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "nx/gpu/maxwell/const_fast.h"
#include "nx/gpu/nvn/nvn_cmdlist.h"
#include "nx/gpu/nvn/nvn_params.h"

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;

static void test_parse_and_bits(void) {
    int bad = -1;
    assert(gpu_const_fast_parse(NULL, &bad) == 5u && bad == 0);
    assert(gpu_const_fast_parse("", &bad) == 0u && bad == 0);
    for (int i = 0; i <= 5; i++) {
        char buf[2] = {(char)('0' + i), '\0'};
        assert(gpu_const_fast_parse(buf, &bad) == (u32)i && bad == 0);
    }
    const char* invalids[] = {"6", "7", "8", "9", "-1", "00", "01", "1x", " 1", "0x7", "on"};
    for (size_t i = 0; i < sizeof invalids / sizeof invalids[0]; i++) {
        assert(gpu_const_fast_parse(invalids[i], &bad) == 0u && bad == 1);
    }
    assert(gpu_const_fast_parse("5", NULL) == 5u);
    assert(gpu_const_fast_parse("6", NULL) == 0u);

    assert(!gpu_const_fast_nochange(0u) && !gpu_const_fast_tex_runs(0u));
    assert(gpu_const_fast_nochange(1u) && !gpu_const_fast_tex_runs(1u));
    assert(!gpu_const_fast_nochange(2u) && !gpu_const_fast_tex_runs(2u));
    assert(!gpu_const_fast_nochange(4u) && gpu_const_fast_tex_runs(4u));
    assert(gpu_const_fast_nochange(5u) && gpu_const_fast_tex_runs(5u));
}

static void test_tex_run_packet(void) {
    u64 handles[4] = {0x1111222233334444ull, 0x5555666677778888ull,
                      0x9999AAAABBBBCCCCull, 0xDDDDEEEEFFFF0001ull};
    u32 out[NVN_BIND_TEXTURES_WORDS_MAX];
    u32 n = nvn_bind_textures_words(0, 3, 4, handles, 1, out);
    assert(n > 0 && n <= NVN_BIND_TEXTURES_WORDS_MAX);
    for (u32 i = 0; i < 4; i++) {
        assert(out[n - 8 + 2 * i] == (u32)handles[i]);
        assert(out[n - 7 + 2 * i] == (u32)(handles[i] >> 32));
    }
    u64 full[NVN_BIND_SLOT_MAX] = {0};
    full[NVN_BIND_SLOT_MAX - 1] = handles[3];
    u32 total = nvn_bind_textures_words(0, 0, NVN_BIND_SLOT_MAX, full, 1, out);
    assert(total == NVN_BIND_TEXTURES_WORDS_MAX);
    assert(out[total - 2] == (u32)handles[3] && out[total - 1] == (u32)(handles[3] >> 32));
    /* Verify out-of-range count fails closed. */
    assert(nvn_bind_textures_words(0, NVN_BIND_SLOT_MAX - 2, 4, handles, 1, out) == 0);
    /* Verify 1-slot vs 4-slot header carries 2*count + 1 payload words. */
    u32 one[NVN_BIND_TEXTURES_WORDS_MAX];
    u32 n1 = nvn_bind_textures_words(0, 3, 1, handles, 1, one);
    assert(n1 > 0 && n == n1 + 6u);
}

int main(void) {
    test_parse_and_bits();
    test_tex_run_packet();
    puts("const_fast: ok");
    return 0;
}
