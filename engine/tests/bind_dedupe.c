// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include "nx/gpu/nvn/bind_dedupe.h"
#include "nx/gpu/nvn/nvn_params.h"
#include <assert.h>
#include <stddef.h>
#include <string.h>

static void modes(void) {
    int bad = -1;
    assert(nvn_bind_dedupe_parse(NULL, &bad) == 0 && !bad);
    assert(!nvn_bind_dedupe_parse("", &bad) && !bad);
    for (uint32_t i = 0; i <= 7; ++i) {
        char s[] = {(char)('0' + i), 0};
        uint32_t m = nvn_bind_dedupe_parse(s, &bad);
        assert(m == i && !bad);
        assert(nvn_bind_dedupe_tex_storage(m) == !!(i & 1));
        assert(nvn_bind_dedupe_uniform_vertex(m) == !!(i & 2));
        assert(nvn_bind_dedupe_state(m) == !!(i & 4));
    }
    const char* invalid[] = {"8", "9", "00", "01", "7 ", "-1", " 1", "0x7", "1x"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        assert(!nvn_bind_dedupe_parse(invalid[i], &bad) && bad);
    assert(!nvn_bind_dedupe_parse("?", NULL) && nvn_bind_dedupe_parse("7", NULL) == 7);
}

static void same(void) {
    const uint64_t hi = UINT64_C(1) << 32;
    assert(nvn_bind_tex_same(1, 0, 1, hi, hi, 0, 0, 4, 4));
    assert(!nvn_bind_tex_same(0, 0, 1, hi, hi, 0, 0, 4, 4));
    assert(!nvn_bind_tex_same(1, 1, 1, hi, hi, 0, 0, 4, 4));
    assert(!nvn_bind_tex_same(1, 0, 0, hi, hi, 0, 0, 4, 4));
    assert(!nvn_bind_tex_same(1, 0, 1, hi, 0, 0, 0, 4, 4));
    assert(!nvn_bind_tex_same(1, 0, 1, hi, hi, 1, 0, 4, 4));
    assert(!nvn_bind_tex_same(1, 0, 1, hi, hi, 0, 0, 0, 0));
    assert(!nvn_bind_tex_same(1, 0, 1, hi, hi, 0, 0, 4, 8));
    assert(nvn_bind_buf_same(1, 0, hi, hi, hi, hi, 1, 1, 0, 0));
    assert(!nvn_bind_buf_same(0, 0, hi, hi, hi, hi, 1, 1, 0, 0));
    assert(!nvn_bind_buf_same(1, 1, hi, hi, hi, hi, 1, 1, 0, 0));
    assert(!nvn_bind_buf_same(1, 0, hi, 0, hi, hi, 1, 1, 0, 0));
    assert(!nvn_bind_buf_same(1, 0, hi, hi, hi, 0, 1, 1, 0, 0));
    assert(!nvn_bind_buf_same(1, 0, hi, hi, hi, hi, 1, 0, 0, 0));
    assert(!nvn_bind_buf_same(1, 0, hi, hi, hi, hi, 1, 1, 0, 1));

    uint32_t old[] = {42, 0, 0}, w[] = {42, 7};
    assert(nvn_bind_state_same(1, 0, 1, old, w, 1, 3));
    assert(!nvn_bind_state_same(0, 0, 1, old, w, 1, 3));
    assert(!nvn_bind_state_same(1, 1, 1, old, w, 1, 3));
    assert(!nvn_bind_state_same(1, 0, 0, old, w, 1, 3));
    assert(!nvn_bind_state_same(1, 0, 1, old, w, 2, 3));
    assert(!nvn_bind_state_same(1, 0, 1, old, w, 2, 1));
    old[2] = 1;
    assert(!nvn_bind_state_same(1, 0, 1, old, w, 1, 3));
}

static void packets(void) {
    uint64_t ranges[256] = {0};
    uint32_t one[NVN_BIND_STORAGE_BUFFERS_WORDS_MAX], out[NVN_BIND_STORAGE_BUFFERS_WORDS_MAX];
    for (unsigned i = 0; i < 128; ++i) {
        ranges[2 * i] = UINT64_C(0x100000000) + 256 * i;
        ranges[2 * i + 1] = i ? 128 : 0;
    }
    assert(nvn_bind_storage_buffers_words(0, 0, 4, ranges, out) == 18);
    assert(out[0] == 0x80440E20 && out[1] == 0x601008E4);
    for (unsigned i = 0; i < 4; ++i) {
        assert(nvn_bind_storage_buffers_words(0, i, 1, ranges + 2 * i, one) == 6);
        assert(!memcmp(one + 2, out + 2 + 4 * i, 4 * sizeof *out));
    }
    assert(nvn_bind_storage_buffers_words(0, 0, 128, ranges, out) == 514);
    assert(!nvn_bind_storage_buffers_words(0, 125, 4, ranges, out));
    assert(!nvn_bind_storage_buffers_words(0, 128, 1, ranges, out));
}

int main(void) {
    modes();
    same();
    packets();
    return 0;
}
