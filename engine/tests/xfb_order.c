/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* SNX_ARCEUS_XFB_ORDER's pure frame analysis (gpu/vk/xfb_order.c): written event lists for the counters, exact byte
   ranges and the first eight non-movable draws. No Vulkan and no global state of the analysis. */
#include "nx/gpu/vk/xfb_order.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the recorder's log sink is linked here; the recorder tests below drive its hooks */
void logf_(int lvl, const char* fmt, ...) {
    (void)lvl;
    (void)fmt;
}

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static uint64_t test_prog(uint32_t draw) { return 0x1111000000000000ull + draw; }

static XfbOrderEvent cap_event(uint8_t kind, uint32_t draw, uint64_t gva, uint64_t len, uint8_t src) {
    XfbOrderEvent e;
    memset(&e, 0, sizeof e);
    e.kind = kind;
    e.src = src;
    e.gva = gva;
    e.len = len;
    e.draw = draw;
    e.target = 0x1000;
    e.prog = test_prog(draw);
    return e;
}
static XfbOrderEvent cap_in(uint32_t draw, uint64_t gva, uint64_t len, uint8_t src) {
    return cap_event(XFB_ORDER_CAPTURE_IN, draw, gva, len, src);
}
static XfbOrderEvent cap_out(uint32_t draw, uint64_t gva, uint64_t len) {
    return cap_event(XFB_ORDER_CAPTURE_OUT, draw, gva, len, XFB_ORDER_SRC_COPY);
}
static XfbOrderEvent read_ev(uint32_t draw, uint64_t gva, uint64_t len) {
    return cap_event(XFB_ORDER_READ, draw, gva, len, XFB_ORDER_SRC_VERTEX);
}
static XfbOrderEvent write_ev(uint32_t draw, uint64_t gva, uint64_t len, uint8_t src) {
    return cap_event(XFB_ORDER_GPU_WRITE, draw, gva, len, src);
}
static XfbOrderEvent other_ev(uint32_t draw, uint64_t target) {
    XfbOrderEvent e = cap_event(XFB_ORDER_OTHER_PASS, draw, 0, 0, XFB_ORDER_SRC_VERTEX);
    e.target = target;
    return e;
}

static XfbOrderResult run(const XfbOrderEvent* ev, uint32_t n, uint32_t lost) {
    XfbOrderResult r;
    memset(&r, 0x5A, sizeof r);
    xfb_order_analyze(ev, n, lost, &r);
    CHECK(r.incomplete == (lost ? 1u : 0u));
    CHECK(r.lost == lost);
    return r;
}

static void test_empty(void) {
    XfbOrderResult r = run(NULL, 0, 0);
    CHECK(r.skinned == 0 && r.before_other == 0 && r.runs == 0);
    CHECK(r.in_written == 0 && r.in_captured == 0 && r.out_read == 0 && r.out_written == 0);
    CHECK(r.unknown == 0 && r.unknown_writes == 0 && r.movable == 0 && r.with_target == 0 && r.ndetail == 0);
}

static void test_three_captures(void) {
    XfbOrderEvent ev[6];
    uint32_t n = 0;
    for (uint32_t i = 0; i < 3; i++) {
        ev[n++] = cap_in(i, 0x200000u + i * 0x1000u, 64, XFB_ORDER_SRC_VERTEX);
        ev[n++] = cap_out(i, 0x300000u + i * 0x2000u, 3500);
    }
    XfbOrderResult r = run(ev, n, 0);
    CHECK(r.skinned == 3 && r.before_other == 3 && r.runs == 1);
    CHECK(r.in_written == 0 && r.in_captured == 0 && r.out_read == 0 && r.out_written == 0 && r.unknown == 0);
    CHECK(r.movable == 3 && r.with_target == 3 && r.ndetail == 0);
}

static void test_after_other_pass(void) {
    XfbOrderEvent ev[4] = {other_ev(0, 0x2000), cap_in(1, 0x400000, 64, XFB_ORDER_SRC_VERTEX),
                           cap_out(1, 0x410000, 3500), other_ev(2, 0x2000)};
    XfbOrderResult r = run(ev, 3, 0);
    CHECK(r.skinned == 1 && r.before_other == 0 && r.runs == 1);
    CHECK(r.movable == 1 && r.with_target == 1 && r.ndetail == 0);

    /* the same target as the capture's own is the capture's pass, so it is still before_other */
    ev[0] = other_ev(0, 0x1000);
    r = run(ev, 3, 0);
    CHECK(r.before_other == 1 && r.movable == 1);
}

static void test_inline_update(void) {
    XfbOrderEvent before[3] = {write_ev(0, 0x500000, 64, XFB_ORDER_SRC_INLINE),
                               cap_in(1, 0x500000, 64, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x510000, 3500)};
    XfbOrderResult r = run(before, 3, 0);
    CHECK(r.skinned == 1 && r.in_written == 1 && r.movable == 0 && r.runs == 1 && r.before_other == 1);
    CHECK(r.in_written_src[XFB_ORDER_SRC_VERTEX] == 1);
    CHECK(r.in_written_writer[XFB_ORDER_SRC_INLINE] == 1);
    CHECK(r.ndetail == 1);
    CHECK(r.detail[0].reason == XFB_ORDER_REASON_IN_WRITTEN && r.detail[0].earlier_draw == 0);
    CHECK(r.detail[0].gva == 0x500000 && r.detail[0].len == 64 && r.detail[0].prog == test_prog(1));

    /* the same update after the capture does not touch it */
    XfbOrderEvent after[3] = {cap_in(0, 0x500000, 64, XFB_ORDER_SRC_VERTEX), cap_out(0, 0x510000, 3500),
                              write_ev(1, 0x500000, 64, XFB_ORDER_SRC_INLINE)};
    r = run(after, 3, 0);
    CHECK(r.skinned == 1 && r.in_written == 0 && r.movable == 1 && r.ndetail == 0);

    /* an inline update between two captures does not end their run */
    XfbOrderEvent between[3] = {cap_out(0, 0x600000, 100), write_ev(1, 0x610000, 64, XFB_ORDER_SRC_INLINE),
                                cap_out(2, 0x620000, 100)};
    r = run(between, 3, 0);
    CHECK(r.skinned == 2 && r.runs == 1 && r.movable == 2 && r.in_written == 0);
}

static void test_output_read(void) {
    XfbOrderEvent earlier[3] = {read_ev(0, 0x700000, 128), cap_in(1, 0x710000, 64, XFB_ORDER_SRC_VERTEX),
                                cap_out(1, 0x700000, 3500)};
    XfbOrderResult r = run(earlier, 3, 0);
    CHECK(r.skinned == 1 && r.out_read == 1 && r.movable == 0 && r.before_other == 1 && r.ndetail == 1);
    CHECK(r.detail[0].reason == XFB_ORDER_REASON_OUT_READ && r.detail[0].earlier_draw == 0);
    CHECK(r.detail[0].gva == 0x700000 && r.detail[0].len == 3500 && r.detail[0].prog == test_prog(1));

    XfbOrderEvent later[2] = {cap_out(0, 0x700000, 3500), read_ev(1, 0x700000, 128)};
    r = run(later, 2, 0);
    CHECK(r.skinned == 1 && r.out_read == 0 && r.movable == 1 && r.ndetail == 0);
}

static void test_output_neighbours(void) {
    /* two 3.5 KB outputs sharing a page boundary: byte ranges touch and do not overlap */
    XfbOrderEvent ev[2] = {cap_out(0, 0x800000, 3584), cap_out(0, 0x800000 + 3584, 3584)};
    XfbOrderResult r = run(ev, 2, 0);
    CHECK(r.skinned == 1 && r.out_written == 0 && r.out_read == 0 && r.movable == 1 && r.ndetail == 0);
}

static void test_touch_and_one_byte(void) {
    /* an input that starts where an earlier write ends does not overlap it */
    XfbOrderEvent touch[3] = {write_ev(0, 0x900000, 100, XFB_ORDER_SRC_COPY),
                              cap_in(1, 0x900000 + 100, 100, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x910000, 100)};
    XfbOrderResult r = run(touch, 3, 0);
    CHECK(r.in_written == 0 && r.movable == 1 && r.ndetail == 0);

    /* nor does an input that ends where an earlier write starts */
    XfbOrderEvent before[3] = {write_ev(0, 0x900000, 100, XFB_ORDER_SRC_COPY),
                               cap_in(1, 0x900000 - 100, 100, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x910000, 100)};
    r = run(before, 3, 0);
    CHECK(r.in_written == 0 && r.movable == 1 && r.ndetail == 0);

    /* one byte of overlap is a hit */
    XfbOrderEvent overlap[3] = {write_ev(0, 0x900000, 100, XFB_ORDER_SRC_COPY),
                                cap_in(1, 0x900000 + 99, 100, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x910000, 100)};
    r = run(overlap, 3, 0);
    CHECK(r.in_written == 1 && r.movable == 0 && r.ndetail == 1);
    CHECK(r.detail[0].gva == 0x900000 + 99 && r.detail[0].len == 100 && r.detail[0].earlier_draw == 0);
    CHECK(r.in_written_src[XFB_ORDER_SRC_VERTEX] == 1 && r.in_written_writer[XFB_ORDER_SRC_COPY] == 1);
}

static void test_input_captured(void) {
    XfbOrderEvent ev[3] = {cap_out(0, 0xA00000, 3584), cap_in(1, 0xA00000 + 512, 64, XFB_ORDER_SRC_VERTEX),
                           cap_out(1, 0xA10000, 100)};
    XfbOrderResult r = run(ev, 3, 0);
    CHECK(r.skinned == 2 && r.before_other == 2 && r.runs == 1);
    CHECK(r.in_captured == 1 && r.movable == 1 && r.in_written == 0 && r.out_read == 0 && r.out_written == 0);
    CHECK(r.ndetail == 1 && r.detail[0].reason == XFB_ORDER_REASON_IN_CAPTURED);
    CHECK(r.detail[0].draw == 1 && r.detail[0].earlier_draw == 0 && r.detail[0].gva == 0xA00000 + 512);
    CHECK(r.detail[0].len == 64 && r.detail[0].prog == test_prog(1));
    CHECK(r.with_target == 2);
}

static void test_unknown_input(void) {
    XfbOrderEvent ev[2] = {cap_in(0, 0, 0, XFB_ORDER_SRC_TEXTURE), cap_out(0, 0xB00000, 100)};
    XfbOrderResult r = run(ev, 2, 0);
    CHECK(r.skinned == 1 && r.unknown == 1 && r.movable == 0 && r.ndetail == 1);
    CHECK(r.detail[0].reason == XFB_ORDER_REASON_UNKNOWN && r.detail[0].earlier_draw == UINT32_MAX);
    CHECK(r.detail[0].len == 0 && r.detail[0].draw == 0 && r.detail[0].prog == test_prog(0));

    /* a capture with no render target has with_target 0 */
    XfbOrderEvent none[2] = {cap_in(0, 0xC00000, 64, XFB_ORDER_SRC_VERTEX), cap_out(0, 0xC10000, 100)};
    none[0].target = 0;
    none[1].target = 0;
    r = run(none, 2, 0);
    CHECK(r.skinned == 1 && r.with_target == 0 && r.before_other == 1 && r.movable == 1);
}

static void test_two_runs(void) {
    XfbOrderEvent ev[3] = {cap_out(0, 0xD00000, 100), write_ev(1, 0xE00000, 64, XFB_ORDER_SRC_DISPATCH),
                           cap_out(2, 0xD10000, 100)};
    XfbOrderResult r = run(ev, 3, 0);
    CHECK(r.skinned == 2 && r.before_other == 2 && r.runs == 2 && r.movable == 2);
    CHECK(r.in_written == 0 && r.ndetail == 0);
}

static void test_out_written(void) {
    XfbOrderEvent capture_overlap[3] = {cap_out(0, 0x100000, 3500), cap_in(1, 0x110000, 64, XFB_ORDER_SRC_VERTEX),
                                        cap_out(1, 0x100100, 100)};
    XfbOrderResult r = run(capture_overlap, 3, 0);
    CHECK(r.skinned == 2 && r.runs == 1 && r.out_written == 1 && r.movable == 1 && r.in_captured == 0);
    CHECK(r.ndetail == 1 && r.detail[0].reason == XFB_ORDER_REASON_OUT_WRITTEN);
    CHECK(r.detail[0].draw == 1 && r.detail[0].earlier_draw == 0 && r.detail[0].gva == 0x100100);

    XfbOrderEvent write_overlap[3] = {write_ev(0, 0x120000, 64, XFB_ORDER_SRC_COPY),
                                      cap_in(1, 0x130000, 64, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x120010, 100)};
    r = run(write_overlap, 3, 0);
    CHECK(r.out_written == 1 && r.in_written == 0 && r.movable == 0 && r.ndetail == 1);
    CHECK(r.detail[0].earlier_kind == XFB_ORDER_GPU_WRITE && r.detail[0].earlier_src == XFB_ORDER_SRC_COPY);
}

static void test_draw_write_input(void) {
    /* a draw's GPU write on a later skinning draw's input conflicts after the first other draw */
    XfbOrderEvent ev[4] = {other_ev(0, 0x2000), write_ev(1, 0x500000, 64, XFB_ORDER_SRC_DRAW),
                           cap_in(2, 0x500000, 64, XFB_ORDER_SRC_VERTEX), cap_out(2, 0x510000, 3500)};
    XfbOrderResult r = run(ev, 4, 0);
    CHECK(r.skinned == 1 && r.in_written == 1 && r.movable == 0 && r.movable_front == 0);
    CHECK(r.in_written_src[XFB_ORDER_SRC_VERTEX] == 1 && r.in_written_writer[XFB_ORDER_SRC_DRAW] == 1);
    CHECK(r.ndetail == 1 && r.detail[0].reason == XFB_ORDER_REASON_IN_WRITTEN);
    CHECK(r.detail[0].earlier_kind == XFB_ORDER_GPU_WRITE && r.detail[0].earlier_src == XFB_ORDER_SRC_DRAW);
}

static void test_same_draw_write(void) {
    /* a draw's GPU write on its own input and output is no conflict */
    XfbOrderEvent same[4] = {write_ev(0, 0x500000, 64, XFB_ORDER_SRC_DRAW),
                             cap_in(0, 0x500000, 64, XFB_ORDER_SRC_VERTEX),
                             write_ev(0, 0x510000, 64, XFB_ORDER_SRC_DRAW), cap_out(0, 0x510000, 100)};
    XfbOrderResult r = run(same, 4, 0);
    CHECK(r.skinned == 1 && r.in_written == 0 && r.out_written == 0 && r.movable == 1 && r.movable_front == 1);
    CHECK(r.ndetail == 0);

    /* a copy directly before the draw has the next draw's number but its own source: it conflicts */
    XfbOrderEvent copy[5] = {write_ev(0, 0x500000, 64, XFB_ORDER_SRC_COPY),
                             write_ev(0, 0x500000, 64, XFB_ORDER_SRC_DRAW),
                             cap_in(0, 0x500000, 64, XFB_ORDER_SRC_VERTEX),
                             write_ev(0, 0x510000, 64, XFB_ORDER_SRC_DRAW), cap_out(0, 0x510000, 100)};
    r = run(copy, 5, 0);
    CHECK(r.skinned == 1 && r.in_written == 1 && r.movable == 0 && r.movable_front == 1);
    CHECK(r.in_written_writer[XFB_ORDER_SRC_COPY] == 1 && r.in_written_writer[XFB_ORDER_SRC_DRAW] == 0);
    CHECK(r.ndetail == 1 && r.detail[0].earlier_src == XFB_ORDER_SRC_COPY);
}

static void test_own_write_keeps_run(void) {
    /* the target write of a skinning draw follows its outputs and does not end its run */
    XfbOrderEvent own[4] = {cap_out(0, 0x600000, 100), write_ev(0, 0x700000, 64, XFB_ORDER_SRC_DRAW),
                            cap_out(1, 0x620000, 100), write_ev(1, 0x700000, 64, XFB_ORDER_SRC_DRAW)};
    XfbOrderResult r = run(own, 4, 0);
    CHECK(r.skinned == 2 && r.runs == 1 && r.movable == 2);

    /* a copy at the same place has the next draw's number and ends the run */
    XfbOrderEvent copy[3] = {cap_out(0, 0x600000, 100), write_ev(1, 0x700000, 64, XFB_ORDER_SRC_COPY),
                             cap_out(1, 0x620000, 100)};
    r = run(copy, 3, 0);
    CHECK(r.skinned == 2 && r.runs == 2 && r.movable == 2);
}

static void test_outputs_overlap(void) {
    /* two overlapping outputs of one draw are no conflict; those of two draws conflict */
    XfbOrderEvent one[3] = {cap_in(0, 0x900000, 64, XFB_ORDER_SRC_VERTEX), cap_out(0, 0x800000, 3500),
                            cap_out(0, 0x800100, 3500)};
    XfbOrderResult r = run(one, 3, 0);
    CHECK(r.skinned == 1 && r.out_written == 0 && r.movable == 1 && r.movable_front == 1 && r.ndetail == 0);

    XfbOrderEvent two[2] = {cap_out(0, 0x800000, 3500), cap_out(1, 0x800100, 3500)};
    r = run(two, 2, 0);
    CHECK(r.skinned == 2 && r.out_written == 1 && r.ndetail == 1);
    CHECK(r.detail[0].reason == XFB_ORDER_REASON_OUT_WRITTEN && r.detail[0].earlier_draw == 0);
}

static void test_unknown_write(void) {
    /* a GPU write without a size counts in unknown_writes and does not change movable or runs */
    XfbOrderEvent ev[3] = {write_ev(0, 0x900000, 0, XFB_ORDER_SRC_DRAW), cap_in(1, 0x900000, 64, XFB_ORDER_SRC_VERTEX),
                           cap_out(1, 0x910000, 100)};
    XfbOrderResult r = run(ev, 3, 0);
    CHECK(r.unknown_writes == 1 && r.in_written == 0 && r.movable == 1 && r.movable_front == 1);
    CHECK(r.runs == 1 && r.ndetail == 0);
}

static void test_incomplete(void) {
    XfbOrderEvent ev[1] = {cap_out(0, 0xE10000, 100)};
    XfbOrderResult r = run(ev, 1, 1);
    CHECK(r.incomplete == 1 && r.lost == 1 && r.skinned == 1 && r.movable == 1);
}

static void test_movable_front(void) {
    /* an inline update before the first other draw still lets the capture stand in front of it */
    XfbOrderEvent before[4] = {write_ev(0, 0x500000, 64, XFB_ORDER_SRC_INLINE), other_ev(1, 0x2000),
                               cap_in(2, 0x500000, 64, XFB_ORDER_SRC_VERTEX), cap_out(2, 0x510000, 3500)};
    XfbOrderResult r = run(before, 4, 0);
    CHECK(r.skinned == 1 && r.in_written == 1 && r.movable == 0 && r.movable_front == 1);

    /* the same update after the first other draw keeps it behind that draw */
    XfbOrderEvent after[4] = {other_ev(0, 0x2000), write_ev(1, 0x500000, 64, XFB_ORDER_SRC_INLINE),
                              cap_in(2, 0x500000, 64, XFB_ORDER_SRC_VERTEX), cap_out(2, 0x510000, 3500)};
    r = run(after, 4, 0);
    CHECK(r.in_written == 1 && r.movable == 0 && r.movable_front == 0);

    /* an output read by an earlier other draw keeps it behind that draw */
    XfbOrderEvent read[4] = {other_ev(0, 0x2000), read_ev(1, 0x700000, 128),
                             cap_in(2, 0x710000, 64, XFB_ORDER_SRC_VERTEX), cap_out(2, 0x700000, 3500)};
    r = run(read, 4, 0);
    CHECK(r.out_read == 1 && r.movable == 0 && r.movable_front == 0);

    /* with no other draw in the frame every draw without unknown counts */
    XfbOrderEvent no_other[3] = {write_ev(0, 0x500000, 64, XFB_ORDER_SRC_INLINE),
                                 cap_in(1, 0x500000, 64, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x510000, 3500)};
    r = run(no_other, 3, 0);
    CHECK(r.in_written == 1 && r.movable == 0 && r.movable_front == 1);

    /* an unknown input never counts */
    XfbOrderEvent unknown[2] = {cap_in(0, 0, 0, XFB_ORDER_SRC_TEXTURE), cap_out(0, 0xB00000, 100)};
    r = run(unknown, 2, 0);
    CHECK(r.unknown == 1 && r.movable == 0 && r.movable_front == 0);
}

static void test_landing(void) {
    /* a landing on an input is not a write of the frame: the capture stays movable */
    XfbOrderEvent input[3] = {write_ev(0, 0x800000, 64, XFB_ORDER_SRC_LANDING),
                              cap_in(1, 0x800000, 64, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x810000, 3500)};
    XfbOrderResult r = run(input, 3, 0);
    CHECK(r.skinned == 1 && r.landed == 1 && r.landed_bytes == 64 && r.in_written == 0);
    CHECK(r.movable == 1 && r.movable_front == 1 && r.runs == 1);

    /* a landing on an output is not out_written either */
    XfbOrderEvent output[3] = {write_ev(0, 0x820000, 64, XFB_ORDER_SRC_LANDING),
                               cap_in(1, 0x800000, 64, XFB_ORDER_SRC_VERTEX), cap_out(1, 0x820000, 100)};
    r = run(output, 3, 0);
    CHECK(r.landed == 1 && r.landed_bytes == 64 && r.out_written == 0 && r.movable == 1);

    /* a landing between two captures does not end their run */
    XfbOrderEvent between[3] = {cap_out(0, 0x600000, 100), write_ev(1, 0x610000, 64, XFB_ORDER_SRC_LANDING),
                                cap_out(2, 0x620000, 100)};
    r = run(between, 3, 0);
    CHECK(r.skinned == 2 && r.runs == 1 && r.movable == 2 && r.landed == 1 && r.landed_bytes == 64);
}

static void test_runs_writers(void) {
    static const uint8_t breakers[] = {XFB_ORDER_SRC_COPY,    XFB_ORDER_SRC_DISPATCH, XFB_ORDER_SRC_CLEAR,
                                       XFB_ORDER_SRC_RELEASE, XFB_ORDER_SRC_DRAW,     XFB_ORDER_SRC_OTHER};
    for (uint32_t k = 0; k < sizeof breakers / sizeof breakers[0]; k++) {
        XfbOrderEvent ev[3] = {cap_out(0, 0x600000, 100), write_ev(1, 0x610000, 64, breakers[k]),
                               cap_out(2, 0x620000, 100)};
        XfbOrderResult r = run(ev, 3, 0);
        CHECK(r.skinned == 2 && r.runs == 2 && r.movable == 2 && r.in_written == 0);
    }
}

typedef struct {
    uint32_t present;
} PresentArg;

static void* foreign_present(void* arg) {
    xfb_order_present(((const PresentArg*)arg)->present);
    return NULL;
}

static void* foreign_draw(void* arg) {
    (void)arg;
    const int recorded = xfb_order_draw_begin(1, test_prog(7), 0x1000);
    xfb_order_input(XFB_ORDER_SRC_VERTEX, 0x500000, 64);
    xfb_order_output(0x510000, 3500);
    xfb_order_draw_end();
    return (void*)(intptr_t)recorded;
}

static void test_recorder_present_before_owner(void) {
    __atomic_store_n(&g_xfb_order_on, 1, __ATOMIC_RELAXED);
    /* a due present before any draw stores pending and records no frame; the first draw drops it */
    xfb_order_present(0);
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 0);
    CHECK(xfb_order_draw_begin(0, test_prog(0), 0x1000) == 0);
    xfb_order_draw_end();
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 0);
    /* the dropped present starts no frame at a later draw either */
    CHECK(xfb_order_draw_begin(0, test_prog(0), 0x1000) == 0);
    xfb_order_draw_end();
    /* the next due present of the owner starts the first recorded frame */
    xfb_order_present(XFB_ORDER_PERIOD);
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 1);
    CHECK(xfb_order_draw_begin(1, test_prog(1), 0x1000) == 1);
    xfb_order_input(XFB_ORDER_SRC_VERTEX, 0x500000, 64);
    xfb_order_output(0x510000, 3500);
    xfb_order_draw_end();
    XfbOrderResult r;
    xfb_order_finish(&r);
    CHECK(r.skinned == 1 && r.movable == 1 && r.incomplete == 0);
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 0);
}

static void test_recorder_pending_present(void) {
    __atomic_store_n(&g_xfb_order_on, 1, __ATOMIC_RELAXED);
    xfb_order_present(XFB_ORDER_PERIOD * 2);
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 1);
    CHECK(xfb_order_draw_begin(1, test_prog(0), 0x1000) == 1);
    xfb_order_input(XFB_ORDER_SRC_VERTEX, 0x500000, 64);
    xfb_order_output(0x510000, 3500);
    xfb_order_draw_end();
    PresentArg arg = {XFB_ORDER_PERIOD * 3};
    pthread_t t;
    CHECK(!pthread_create(&t, NULL, foreign_present, &arg));
    CHECK(!pthread_join(t, NULL));
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 1); /* the present only stored pending */
    /* the next owner hook closes the old frame and opens the new due frame */
    CHECK(xfb_order_draw_begin(0, test_prog(1), 0x1000) == 1);
    xfb_order_draw_end();
    CHECK(xfb_order_draw_begin(1, test_prog(2), 0x1000) == 1);
    xfb_order_input(XFB_ORDER_SRC_VERTEX, 0x500000, 64);
    xfb_order_output(0x510000, 3500);
    xfb_order_draw_end();
    XfbOrderResult r;
    xfb_order_finish(&r);
    CHECK(r.skinned == 1 && r.foreign == 0 && r.runs == 1 && r.movable == 1);
}

static void test_recorder_present_in_draw(void) {
    __atomic_store_n(&g_xfb_order_on, 1, __ATOMIC_RELAXED);
    xfb_order_present(XFB_ORDER_PERIOD * 4);
    CHECK(xfb_order_draw_begin(1, test_prog(0), 0x1000) == 1);
    xfb_order_output(0x510000, 3500);
    PresentArg arg = {XFB_ORDER_PERIOD * 4 + 1};
    pthread_t t;
    CHECK(!pthread_create(&t, NULL, foreign_present, &arg));
    CHECK(!pthread_join(t, NULL));
    /* the draw's own write keeps the frame open; the first hook after the draw closes it */
    xfb_order_write(0x700000, 64, XFB_ORDER_SRC_DRAW);
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 1);
    xfb_order_draw_end();
    xfb_order_write(0x700000, 64, XFB_ORDER_SRC_COPY);
    CHECK(__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) == 0);
}

static void test_recorder_foreign_draw(void) {
    __atomic_store_n(&g_xfb_order_on, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfb_order_rec, 1, __ATOMIC_RELEASE);
    pthread_t t;
    CHECK(!pthread_create(&t, NULL, foreign_draw, NULL));
    void* recorded = NULL;
    CHECK(!pthread_join(t, &recorded));
    CHECK((intptr_t)recorded == 0);
    XfbOrderResult r;
    xfb_order_finish(&r);
    CHECK(r.foreign == 1 && r.foreign_bytes == 0 && r.skinned == 0 && r.lost == 0 && r.incomplete == 0);
}

static void test_recorder_draw_write_capture(void) {
    __atomic_store_n(&g_xfb_order_on, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfb_order_rec, 1, __ATOMIC_RELEASE);
    xfb_order_draw_begin(0, test_prog(0), 0x1000);
    xfb_order_draw_end();
    xfb_order_write(0x500000, 64, XFB_ORDER_SRC_INLINE);
    xfb_order_draw_begin(1, test_prog(1), 0x1000);
    xfb_order_input(XFB_ORDER_SRC_VERTEX, 0x500000, 64);
    xfb_order_output(0x510000, 3500);
    xfb_order_draw_end();
    XfbOrderResult r;
    xfb_order_finish(&r);
    CHECK(r.skinned == 1 && r.before_other == 1 && r.runs == 1);
    CHECK(r.in_written == 1 && r.in_written_src[XFB_ORDER_SRC_VERTEX] == 1);
    CHECK(r.in_written_writer[XFB_ORDER_SRC_INLINE] == 1);
    CHECK(r.movable == 0 && r.movable_front == 0 && r.ndetail == 1);
    CHECK(r.landed == 0 && r.foreign == 0 && r.foreign_bytes == 0 && r.incomplete == 0);
}

static void* foreign_write(void* arg) {
    (void)arg;
    xfb_order_write(0x500000, 64, XFB_ORDER_SRC_INLINE);
    return NULL;
}

static void test_recorder_foreign(void) {
    __atomic_store_n(&g_xfb_order_on, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfb_order_rec, 1, __ATOMIC_RELEASE);
    xfb_order_draw_begin(1, test_prog(0), 0x1000);
    xfb_order_input(XFB_ORDER_SRC_VERTEX, 0x500000, 64);
    xfb_order_output(0x510000, 3500);
    xfb_order_draw_end();
    pthread_t t;
    CHECK(!pthread_create(&t, NULL, foreign_write, NULL));
    CHECK(!pthread_join(t, NULL));
    XfbOrderResult r;
    xfb_order_finish(&r);
    CHECK(r.foreign == 1 && r.foreign_bytes == 64);
    CHECK(r.skinned == 1 && r.in_written == 0 && r.movable == 1 && r.incomplete == 0);
}

static void test_recorder_lost(void) {
    __atomic_store_n(&g_xfb_order_on, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfb_order_rec, 1, __ATOMIC_RELEASE);
    xfb_order_draw_begin(1, test_prog(0), 0x1000);
    for (uint32_t i = 0; i < XFB_ORDER_MAX_EVENTS + 3; i++) xfb_order_write(0x100000, 8, XFB_ORDER_SRC_INLINE);
    XfbOrderResult r;
    xfb_order_finish(&r);
    CHECK(r.incomplete == 1 && r.lost == 3);
    CHECK(r.skinned == 0 && r.landed == 0 && r.foreign == 0);
}

int main(void) {
    test_empty();
    test_three_captures();
    test_after_other_pass();
    test_inline_update();
    test_output_read();
    test_output_neighbours();
    test_touch_and_one_byte();
    test_input_captured();
    test_unknown_input();
    test_two_runs();
    test_out_written();
    test_draw_write_input();
    test_same_draw_write();
    test_own_write_keeps_run();
    test_outputs_overlap();
    test_unknown_write();
    test_incomplete();
    test_movable_front();
    test_landing();
    test_runs_writers();
    test_recorder_present_before_owner();
    test_recorder_pending_present();
    test_recorder_present_in_draw();
    test_recorder_foreign_draw();
    test_recorder_draw_write_capture();
    test_recorder_foreign();
    test_recorder_lost();
    if (failures) {
        printf("xfb_order: %d failures\n", failures);
        return 1;
    }
    return 0;
}
