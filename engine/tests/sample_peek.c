/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/sample_peek.h"
#include <assert.h>

static uint32_t random_word(void) {
    static uint32_t state = 1234567;
    state = state * 1664525u + 1013904223u;
    return state;
}

/* Build the old slice stream independently, including the duplicate at offset zero. */
static void check(const uint8_t* base, uint64_t len) {
    uint8_t got[2176], expected[2176];
    memset(got, 0xAB, sizeof got);
    memset(expected, 0xAB, sizeof expected);
    uint32_t n = 0;
    if (len <= sizeof expected) {
        memcpy(expected, base, len);
        n = (uint32_t)len;
    } else {
        memcpy(expected, base, 64);
        memcpy(expected + 64, base + len - 64, 64);
        n = 128;
        uint64_t step = (len - 32) / 62;
        for (unsigned i = 0; i < 62; i++, n += 32) memcpy(expected + n, base + i * step, 32);
    }
    assert(vk_sample_peek_copy(base, len, got) == n);
    assert(!memcmp(got, expected, sizeof got));
}

int main(void) {
    int bad = 1;
    assert(!vk_sample_peek_parse(NULL, &bad) && !bad);
    assert(!vk_sample_peek_parse("", &bad) && !bad);
    assert(!vk_sample_peek_parse("0", &bad) && !bad);
    assert(vk_sample_peek_parse("1", &bad) == 1 && !bad);
    const char* invalid[] = {"2", "-1", "+1", "00", "01", "10", "1 ", " 1", "on"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        bad = 0;
        assert(!vk_sample_peek_parse(invalid[i], &bad) && bad);
        assert(!vk_sample_peek_parse(invalid[i], NULL));
    }
    static uint8_t data[(1u << 20) + 64];
    for (size_t i = 0; i < sizeof data; i++) data[i] = (uint8_t)(random_word() >> 24);
    const uint32_t lengths[] = {0, 1, 31, 32, 64, 2175, 2176, 2177, 4096, 4097, 65536, 1u << 20};
    for (size_t i = 0; i < sizeof lengths / sizeof *lengths; i++)
        for (unsigned off = 0; off < 64; off++) check(data + off, lengths[i]);
    for (unsigned i = 0; i < 10000; i++) {
        uint32_t off = random_word() % 64;
        check(data + off, random_word() % (1u << 20));
    }
    return 0;
}
