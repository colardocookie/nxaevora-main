/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/capture_batch.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); exit(1); } } while (0)

static void options(void) {
    const char* values[] = {NULL, "", "0", "1", "2", "3", "01", "-1", "true", "1 "};
    const int modes[] = {0, 0, 0, 1, 2, 0, 0, 0, 0, 0};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        int mode = vk_xfb_batch_parse(values[i], &bad);
        CHECK(mode == modes[i] && bad == (i > 4));
        CHECK(vk_xfb_batch_can_keep_open(mode, 0, 0) == (mode != 0));
        CHECK(vk_xfb_batch_can_keep_open(mode, 0, 1) == (mode == 2));
        CHECK(!vk_xfb_batch_can_keep_open(mode, 1, 0));
        CHECK(!vk_xfb_batch_can_keep_open(mode, 1, 1));
    }
    for (unsigned bound = 1; bound < 16; bound++)
        for (unsigned i = 0; i < 4; i++) {
            VkXfbCounter c = vk_xfb_counter(NULL, bound, bound, 0, i);
            CHECK(c.read == (int)(bound >> i & 1) && c.write);
            CHECK(c.from == i * 4 && c.end == i * 4);
        }
}

static void ranges(void) {
    VkXfbBatch b = {0};
    vk_xfb_batch_record(&b, 1, 16, 16);
    CHECK(!vk_xfb_batch_overlaps(&b, 2, 16, 16));
    CHECK(!vk_xfb_batch_overlaps(&b, 1, 0, 16));
    CHECK(!vk_xfb_batch_overlaps(&b, 1, 32, 16));
    CHECK(vk_xfb_batch_overlaps(&b, 1, 0, 17));
    CHECK(vk_xfb_batch_overlaps(&b, 1, 31, 1));
    CHECK(vk_xfb_batch_overlaps(&b, 1, 16, 16));
    CHECK(vk_xfb_batch_overlaps(&b, 1, 17, 1));
    CHECK(!vk_xfb_batch_overlaps(&b, 1, 17, 0));
    CHECK(vk_xfb_batch_overlaps(&b, 2, UINT64_MAX - 8, 16));
    CHECK(!vk_xfb_batch_overlaps(&b, 2, UINT64_MAX - 8, 8));
    vk_xfb_batch_record(&b, 1, UINT64_MAX, 1);
    CHECK(vk_xfb_batch_overlaps(&b, 2, 0, 1));
    vk_xfb_batch_reset(&b);
    CHECK(!b.n);
    for (unsigned i = 0; i < 1023; i++) vk_xfb_batch_record(&b, 1, i, 1);
    VkXfbRange out[4] = {{2, 0, 4}, {1, 0, 4}, {2, 4, 4}};
    CHECK(!vk_xfb_batch_conflict(&b, out, 1));
    CHECK(vk_xfb_batch_conflict(&b, out, 2));
    CHECK(vk_xfb_batch_conflict(&b, out, 5)); /* only one entry left */
    vk_xfb_batch_record(&b, 2, 0, 4);
    CHECK(b.n == 1024 && vk_xfb_batch_overlaps(&b, 3, 0, 1));
    CHECK(!vk_xfb_batch_overlaps(&b, 3, 0, 0));
}

static void burst(void) {
    VkXfbCounterRing ring = {0};
    VkXfbChannel a = {0}, b = {0};
    VkXfbBatch batch = {0};
    VkXfbRange out[4] = {{1, 0, 4}, {1, 0, 4}, {2, 0, 4}};
    int wrap;
    for (unsigned i = 0; i < 268; i++) {
        out[0].off = out[2].off = i * 4;
        CHECK(!vk_xfb_batch_conflict(&batch, out, 5)); /* gap aliases the first draw */
        unsigned s = vk_xfb_draw_slot(&ring, &a, 5, &wrap);
        CHECK(!wrap && s == i && !ring.pin_count[s]);
        vk_xfb_batch_finish(&batch, &ring, &a, out, 5, s);
        CHECK(a.valid == 5 && ring.pin_count[s] == 2 && batch.n == 2 * (i + 1));
        CHECK(!s || !ring.pin_count[s - 1]);
        CHECK(vk_xfb_batch_conflict(&batch, out, 5));
    }
    vk_xfb_batch_reset(&batch);
    unsigned next = vk_xfb_draw_slot(&ring, &a, 1, &wrap);
    CHECK(!wrap && next == 268);
    vk_xfb_batch_finish(&batch, &ring, &a, out, 1, next);
    CHECK(ring.pin_count[267] == 1 && ring.pin_count[268] == 1);
    VkXfbCounter c = vk_xfb_counter(&a, 5, 5, 269, 2);
    CHECK(c.read && c.write && c.from == 267 * 16 + 8 && c.end == 269 * 16 + 8);
    c = vk_xfb_counter(&a, 5, 5, 269, 1);
    CHECK(!c.read && !c.write && !c.from && !c.end);
    c = vk_xfb_counter(&a, 5, 4, 269, 0);
    CHECK(!c.read && !c.from && c.write && c.end == 269 * 16);
    for (unsigned i = 269; i < 512; i++) CHECK(vk_xfb_ring_alloc(&ring, &wrap) == i && !wrap);
    CHECK(vk_xfb_ring_alloc(&ring, &wrap) == 0 && wrap);
    vk_xfb_batch_finish(&batch, &ring, &b, out, 5, 0);
    for (unsigned i = 1; i < 512; i++)
        if (i != 267 && i != 268) CHECK(vk_xfb_ring_alloc(&ring, &wrap) == i && !wrap);
    CHECK(vk_xfb_ring_alloc(&ring, &wrap) == 1 && wrap);
    for (unsigned i = 0; i < 4; i++) {
        vk_xfb_ring_release_buf(&ring, &a.valid, a.slot, i);
        vk_xfb_ring_release_buf(&ring, &b.valid, b.slot, i);
    }
    CHECK(!a.valid && !b.valid && ring.cursor == 2);
    for (unsigned i = 0; i < 512; i++) CHECK(!ring.pin_count[i]);
}

static void exhaustion(void) {
    VkXfbCounterRing ring = {0};
    int wrap;
    for (unsigned i = 0; i < 512; i++) ring.pin_count[i] = 1;
    CHECK(vk_xfb_ring_alloc(&ring, &wrap) == UINT32_MAX && wrap);
    VkXfbChannel ch = {{24, 25, 26, 27}, 15};
    CHECK(vk_xfb_draw_slot(&ring, &ch, 4, &wrap) == 26 && wrap);
    vk_xfb_ring_release_buf(&ring, &ch.valid, ch.slot, 2);
    CHECK(vk_xfb_ring_alloc(&ring, &wrap) == 26 && wrap);
    ring.cursor = 511;
    ring.pin_count[0] = 0;
    CHECK(vk_xfb_ring_alloc(&ring, &wrap) == 0 && wrap);
}

int main(void) {
    options();
    ranges();
    burst();
    exhaustion();
    puts("capture_batch PASS");
    return 0;
}
