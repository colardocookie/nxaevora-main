/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The parts of a depth target's pixels (src/nx/gpu/vk/zt_parts.h): the limit, the byte order of the file, the full
   rows of each part and the error of a row larger than the limit. The expected values are from those rules. */
#include "nx/gpu/vk/zt_parts.h"
#include <assert.h>
#include <stddef.h>

#define MIB (1024ull * 1024ull)

/* 5461 x 5461, 2 layers, 4 bytes, no stencil, 64 MiB: 3072 rows fit a part (3072 * 21844 = 67104768), each layer
   has 3072 rows and 2389 rows (2389 * 21844 = 52185316), and the four parts sum to 238580168 bytes. */
static void test_5461_parts(void) {
    const uint32_t ys[4] = {0, 3072, 0, 3072};
    const uint32_t rows[4] = {3072, 2389, 3072, 2389};
    const uint32_t layers[4] = {0, 0, 1, 1};
    const uint64_t bytes[4] = {67104768ull, 52185316ull, 67104768ull, 52185316ull};
    const uint64_t limit = 64 * MIB;
    ZtParts it;
    ZtPart p;
    uint64_t sum = 0;
    int i = 0, r;
    assert(5461ull * 4 == 21844ull);
    assert(3072ull * 21844ull == 67104768ull && 3072ull * 21844ull <= limit);
    assert(2389ull * 21844ull == 52185316ull && 2389ull * 21844ull <= limit);
    assert(zt_parts_init(&it, 5461, 5461, 2, 4, 0, limit) == 0);
    while ((r = zt_parts_next(&it, &p)) == 1) {
        assert(i < 4);
        assert(p.aspect == ZT_PART_ASPECT_DEPTH);
        assert(p.layer == layers[i] && p.y == ys[i]);
        assert(p.rows == rows[i] && p.bytes == bytes[i]);
        assert(p.bytes <= limit);
        sum += p.bytes;
        i++;
    }
    assert(r == 0 && i == 4);
    assert(sum == 238580168ull);
    assert(ys[0] + rows[0] == ys[1] && ys[1] + rows[1] == 5461);
    assert(ys[2] + rows[2] == ys[3] && ys[3] + rows[3] == 5461);
}

/* 8192 x 8192, 2 layers, 4 bytes, stencil, 64 MiB: each depth layer has 4 parts of 2048 rows (67108864 bytes),
   depth first; each stencil layer is one part of 8192 rows (67108864 bytes). The sum is 671088640 bytes. */
static void test_8192_stencil_order(void) {
    const uint64_t limit = 64 * MIB;
    ZtParts it;
    ZtPart p;
    uint64_t sum = 0, depth = 0, stencil = 0;
    int i = 0, r;
    assert(2048ull * 8192ull * 4ull == 67108864ull);
    assert(8192ull * 8192ull == 67108864ull);
    assert(zt_parts_init(&it, 8192, 8192, 2, 4, 1, limit) == 0);
    while ((r = zt_parts_next(&it, &p)) == 1) {
        assert(p.bytes == 67108864ull && p.bytes <= limit);
        if (p.aspect == ZT_PART_ASPECT_DEPTH) {
            assert(stencil == 0);
            assert(i < 8);
            assert(p.layer == (uint32_t)(i / 4));
            assert(p.y == (uint32_t)(i % 4) * 2048);
            assert(p.rows == 2048);
            depth += p.bytes;
        } else {
            assert(p.aspect == ZT_PART_ASPECT_STENCIL);
            assert(i >= 8 && i < 10);
            assert(p.layer == (uint32_t)(i - 8));
            assert(p.y == 0 && p.rows == 8192);
            stencil += p.bytes;
        }
        sum += p.bytes;
        i++;
    }
    assert(r == 0 && i == 10);
    assert(depth == 536870912ull && stencil == 134217728ull);
    assert(sum == 671088640ull);
}

/* 1365 x 1365, 2 layers, 4 bytes, no stencil: one part for each layer, 7452900 bytes each. */
static void test_1365_one_part_a_layer(void) {
    ZtParts it;
    ZtPart p;
    int i = 0, r;
    assert(1365ull * 1365ull * 4ull == 7452900ull);
    assert(zt_parts_init(&it, 1365, 1365, 2, 4, 0, 64 * MIB) == 0);
    while ((r = zt_parts_next(&it, &p)) == 1) {
        assert(i < 2);
        assert(p.aspect == ZT_PART_ASPECT_DEPTH);
        assert(p.layer == (uint32_t)i);
        assert(p.y == 0 && p.rows == 1365);
        assert(p.bytes == 7452900ull);
        i++;
    }
    assert(r == 0 && i == 2);
}

/* 3 x 5, one layer, 4 bytes: a row is 12 bytes and the limit 30 bytes is not a multiple of it, so the parts have
   2, 2 and 1 full rows (24, 24 and 12 bytes). */
static void test_limit_not_row_multiple(void) {
    const uint32_t rows[3] = {2, 2, 1};
    const uint32_t ys[3] = {0, 2, 4};
    const uint64_t bytes[3] = {24, 24, 12};
    ZtParts it;
    ZtPart p;
    int i = 0, r;
    assert(30 % 12 != 0);
    assert(zt_parts_init(&it, 3, 5, 1, 4, 0, 30) == 0);
    while ((r = zt_parts_next(&it, &p)) == 1) {
        assert(i < 3);
        assert(p.aspect == ZT_PART_ASPECT_DEPTH && p.layer == 0);
        assert(p.y == ys[i] && p.rows == rows[i] && p.bytes == bytes[i]);
        assert(p.bytes == (uint64_t)p.rows * 12ull && p.bytes <= 30);
        i++;
    }
    assert(r == 0 && i == 3);
}

/* 5 x 3, 2 layers, 4 bytes, limit equal to one row (20 bytes): one row for each part. */
static void test_row_equal_limit(void) {
    ZtParts it;
    ZtPart p;
    int i = 0, r;
    assert(zt_parts_init(&it, 5, 3, 2, 4, 0, 20) == 0);
    while ((r = zt_parts_next(&it, &p)) == 1) {
        assert(i < 6);
        assert(p.aspect == ZT_PART_ASPECT_DEPTH);
        assert(p.layer == (uint32_t)(i / 3) && p.y == (uint32_t)(i % 3));
        assert(p.rows == 1 && p.bytes == 20);
        i++;
    }
    assert(r == 0 && i == 6);
}

/* A row larger than the limit (5 * 4 = 20 bytes over 19) is an error. */
static void test_row_larger_than_limit(void) {
    ZtParts it;
    ZtPart p;
    assert(zt_parts_init(&it, 5, 3, 1, 4, 0, 19) == 0);
    assert(zt_parts_next(&it, &p) == -1);
}

/* 3 x 2, 2 layers, 2 bytes a depth texel and stencil: depth rows are 6 bytes and stencil rows 3, with no rounding
   to 4; each depth layer is 12 bytes and each stencil layer 6. */
static void test_two_byte_odd_width(void) {
    ZtParts it;
    ZtPart p;
    int i = 0, r;
    assert(3u * 2u * 2u == 12u && 3u * 2u == 6u);
    assert(zt_parts_init(&it, 3, 2, 2, 2, 1, 100) == 0);
    while ((r = zt_parts_next(&it, &p)) == 1) {
        if (p.aspect == ZT_PART_ASPECT_DEPTH) {
            assert(i < 2);
            assert(p.layer == (uint32_t)i);
            assert(p.y == 0 && p.rows == 2 && p.bytes == 12);
        } else {
            assert(p.aspect == ZT_PART_ASPECT_STENCIL);
            assert(i >= 2 && i < 4);
            assert(p.layer == (uint32_t)(i - 2));
            assert(p.y == 0 && p.rows == 2 && p.bytes == 6);
        }
        i++;
    }
    assert(r == 0 && i == 4);
}

/* 2 x 3, one layer, 2 bytes a depth texel and stencil, limit 4: depth rows are 4 bytes so each depth row is a part;
   stencil rows are 2 bytes so the stencil layer is 2 parts of 2 rows (4 bytes) and 1 row (2 bytes). The sum is 18
   bytes. */
static void test_stencil_layer_many_parts(void) {
    const int aspects[5] = {ZT_PART_ASPECT_DEPTH, ZT_PART_ASPECT_DEPTH, ZT_PART_ASPECT_DEPTH,
                            ZT_PART_ASPECT_STENCIL, ZT_PART_ASPECT_STENCIL};
    const uint32_t ys[5] = {0, 1, 2, 0, 2};
    const uint32_t rows[5] = {1, 1, 1, 2, 1};
    const uint64_t bytes[5] = {4, 4, 4, 4, 2};
    ZtParts it;
    ZtPart p;
    uint64_t sum = 0;
    int i = 0, r;
    assert(2ull * 3ull * 2ull == 12ull && 2ull * 3ull == 6ull);
    assert(zt_parts_init(&it, 2, 3, 1, 2, 1, 4) == 0);
    while ((r = zt_parts_next(&it, &p)) == 1) {
        assert(i < 5);
        assert(p.aspect == aspects[i] && p.layer == 0 && p.y == ys[i]);
        assert(p.rows == rows[i] && p.bytes == bytes[i]);
        assert(p.bytes <= 4);
        sum += p.bytes;
        i++;
    }
    assert(r == 0 && i == 5);
    assert(sum == 18);
}

/* The rule of zt_parts_init: -1 for a NULL iterator and for each of sw, sh, layers, depth bytes and limit at 0. */
static void test_init_invalid(void) {
    ZtParts it;
    assert(zt_parts_init(NULL, 4, 4, 1, 4, 0, 64) == -1);
    assert(zt_parts_init(&it, 0, 4, 1, 4, 0, 64) == -1);
    assert(zt_parts_init(&it, 4, 0, 1, 4, 0, 64) == -1);
    assert(zt_parts_init(&it, 4, 4, 0, 4, 0, 64) == -1);
    assert(zt_parts_init(&it, 4, 4, 1, 0, 0, 64) == -1);
    assert(zt_parts_init(&it, 4, 4, 1, 4, 0, 0) == -1);
}

int main(void) {
    test_5461_parts();
    test_8192_stencil_order();
    test_1365_one_part_a_layer();
    test_limit_not_row_multiple();
    test_row_equal_limit();
    test_row_larger_than_limit();
    test_two_byte_odd_width();
    test_stencil_layer_many_parts();
    test_init_invalid();
    return 0;
}
