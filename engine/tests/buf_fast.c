/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/buf_fast.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define XXH_INLINE_ALL
#include "xxhash.h"

static void parse(void) {
    int bad = 1;
    assert(!vk_buf_fast_parse(NULL, &bad) && !bad);
    assert(!vk_buf_fast_parse("", &bad) && !bad);
    for (int i = 0; i < 8; i++) {
        char value[] = {(char)('0' + i), 0};
        assert(vk_buf_fast_parse(value, &bad) == i && !bad);
        assert(vk_buf_fast_parse(value, NULL) == i);
    }
    const char* invalid[] = {"8", "-1", "01", "1x", " 1", "1 "};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; i++)
        assert(!vk_buf_fast_parse(invalid[i], &bad) && bad && !vk_buf_fast_parse(invalid[i], NULL));
}
static void partition(uint64_t start, uint64_t len, unsigned pages) {
    assert(vk_own_pagehash_count(start, len) == pages);
    uint64_t end = 0;
    for (unsigned p = 0; p < pages; p++) {
        uint64_t off, n;
        vk_own_pagehash_slice(start, len, p, &off, &n);
        assert(n && off == end && ((start + off) >> 12) == (start >> 12) + p);
        end += n;
        assert(((start + end - 1) >> 12) == (start >> 12) + p);
    }
    assert(end == len);
}
int main(void) {
    parse();
    partition(0x1800, 0x3200, 4);
    partition(0x2000, 0x2000, 2);
    partition(0xfff, 262143, 65);
    partition(0, 0, 0);
    assert(!vk_own_pagehash_count(UINT64_MAX, 2));
    for (unsigned flags = 0; flags < 32; flags++)
        assert(vk_own_pagehash_eligible(flags & 7, flags & 8, 0, 0xfff, 2, 8192, flags & 16) ==
               ((flags & 28) == 28));
    assert(!vk_own_pagehash_eligible(4, 1, 1, 0, 8192, 16384, 1));
    assert(!vk_own_pagehash_eligible(4, 1, 0, 0, 8192, 8192, 1));
    assert(!vk_own_pagehash_eligible(4, 1, 0, 0x1100, 0x400, 8192, 1));

    uint8_t original[0x3200] = {0}, data[sizeof original];
    srand(47);
    for (unsigned trial = 0; trial < 2000; trial++) {
        memcpy(data, original, sizeof data);
        unsigned i = rand() % sizeof data, page = (i + 0x800) >> 12;
        unsigned dirty = trial % 3 ? 1u << page : 15;
        if (trial & 1) data[i] ^= 1;
        int same = 1;
        for (unsigned p = 0; p < 4; p++) {
            uint64_t off, n;
            if (!(dirty & (1u << p))) continue;
            vk_own_pagehash_slice(0x1800, sizeof data, p, &off, &n);
            if (XXH3_64bits(original + off, n) != XXH3_64bits(data + off, n)) same = 0;
        }
        assert(same == (XXH3_64bits(data, sizeof data) == XXH3_64bits(original, sizeof original)));
        if (!same) original[i] = data[i];
    }
}
