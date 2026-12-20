/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* First-use measurement (gpu/first_use.c): the lead, the ms split, the two line formats and the line limit. */
#include "nx/gpu/first_use.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void test_lead(void) {
    CHECK(first_use_lead_ms(1000000, 43000000) == 42);
    CHECK(first_use_lead_ms(0, 43000000) == -1);
    CHECK(first_use_lead_ms(43000001, 43000000) == -1);
    CHECK(first_use_lead_ms(43000000, 43000000) == 0);
    CHECK(first_use_lead_ms(1000000, 1999999) == 0);
}

static void test_span(void) {
    FirstUseSpan s = first_use_span(1234567);
    CHECK(s.ms == 1 && s.frac == 234);
    s = first_use_span(999);
    CHECK(s.ms == 0 && s.frac == 0);
    s = first_use_span(59000000);
    CHECK(s.ms == 59 && s.frac == 0);
    s = first_use_span(1234567890);
    CHECK(s.ms == 1234 && s.frac == 567);
}

static void test_format_gfx(void) {
    FirstUseGfx g = {.key = 0x0123456789abcdefull,
                     .vs = 0x1111111122222222ull,
                     .fs = 0x3333333344444444ull,
                     .lead = 42,
                     .queue_ns = 1234567,
                     .make_ns = 59000000,
                     .hit = 1,
                     .fast = 0};
    const char* want =
        "first-use: gfx key=0123456789abcdef vs=1111111122222222 fs=3333333344444444 lead=42 queue=1.234 make=59.000 "
        "hit=1 fast=0";
    char line[FIRST_USE_LINE_MAX];
    CHECK(first_use_format_gfx(&g, line, sizeof line) == strlen(want));
    CHECK(!strcmp(line, want));
    g.lead = -1;
    g.hit = 0;
    CHECK(first_use_format_gfx(&g, line, sizeof line) > 0);
    CHECK(!strcmp(line,
                  "first-use: gfx key=0123456789abcdef vs=1111111122222222 fs=3333333344444444 lead=-1 queue=1.234 "
                  "make=59.000 hit=0 fast=0"));
    g.fast = 1;
    CHECK(first_use_format_gfx(&g, line, sizeof line) > 0);
    CHECK(!strcmp(line,
                  "first-use: gfx key=0123456789abcdef vs=1111111122222222 fs=3333333344444444 lead=-1 queue=1.234 "
                  "make=59.000 hit=0 fast=1"));
    CHECK(first_use_format_gfx(NULL, line, sizeof line) == 0 && line[0] == 0);
    CHECK(first_use_format_gfx(&g, NULL, sizeof line) == 0);
    CHECK(first_use_format_gfx(&g, line, 0) == 0);
}

static void test_format_gfx_link(void) {
    FirstUseGfxLink l = {.key = 0x0123456789abcdefull,
                         .vs = 0x1111111122222222ull,
                         .fs = 0x3333333344444444ull,
                         .vi_ns = 1234567,
                         .out_ns = 0,
                         .link_ns = 59000000};
    const char* want =
        "first-use: gfx-link key=0123456789abcdef vs=1111111122222222 fs=3333333344444444 vi_ms=1.234 out_ms=0.000 "
        "link_ms=59.000";
    char line[FIRST_USE_LINE_MAX];
    CHECK(first_use_format_gfx_link(&l, line, sizeof line) == strlen(want));
    CHECK(!strcmp(line, want));
    l.vi_ns = 0;
    l.out_ns = 2345678;
    l.link_ns = 0;
    CHECK(first_use_format_gfx_link(&l, line, sizeof line) > 0);
    CHECK(!strcmp(line,
                  "first-use: gfx-link key=0123456789abcdef vs=1111111122222222 fs=3333333344444444 vi_ms=0.000 "
                  "out_ms=2.345 link_ms=0.000"));
    CHECK(first_use_format_gfx_link(NULL, line, sizeof line) == 0 && line[0] == 0);
    CHECK(first_use_format_gfx_link(&l, NULL, sizeof line) == 0);
    CHECK(first_use_format_gfx_link(&l, line, 0) == 0);
}

static void test_format_cs(void) {
    FirstUseCs c = {.code = 0xfedcba9876543210ull,
                    .lx = 8,
                    .ly = 4,
                    .lz = 2,
                    .shared = 1024,
                    .lead = 42,
                    .translate_ns = 1234567,
                    .module_ns = 2345678,
                    .make_ns = 59000000,
                    .wait_ns = 0,
                    .masks = {0x1u, 0x2u, 0x4u},
                    .from_worker = 0};
    const char* want =
        "first-use: cs code=fedcba9876543210 block=8x4x2 shared=1024 lead=42 translate=1.234 module=2.345 "
        "make=59.000 masks=00000001/00000002/00000004 from=gpu wait=0.000";
    char line[FIRST_USE_LINE_MAX];
    CHECK(first_use_format_cs(&c, line, sizeof line) == strlen(want));
    CHECK(!strcmp(line, want));
    c.wait_ns = 1234567;
    c.from_worker = 1;
    const char* want_worker =
        "first-use: cs code=fedcba9876543210 block=8x4x2 shared=1024 lead=42 translate=1.234 module=2.345 "
        "make=59.000 masks=00000001/00000002/00000004 from=worker wait=1.234";
    CHECK(first_use_format_cs(&c, line, sizeof line) == strlen(want_worker));
    CHECK(!strcmp(line, want_worker));
    CHECK(first_use_format_cs(NULL, line, sizeof line) == 0 && line[0] == 0);
    CHECK(first_use_format_cs(&c, NULL, sizeof line) == 0);
    CHECK(first_use_format_cs(&c, line, 0) == 0);
}

static void test_format_cs_job(void) {
    FirstUseCsJob j = {.content = 0x0123456789abcdefull,
                       .ok = 1,
                       .queue_ns = 1234567,
                       .make_ns = 59000000};
    const char* want_ok = "first-use: cs-job content=0123456789abcdef ok=1 queue=1.234 make=59.000";
    char line[FIRST_USE_LINE_MAX];
    CHECK(first_use_format_cs_job(&j, line, sizeof line) == strlen(want_ok));
    CHECK(!strcmp(line, want_ok));
    j.content = 0xfedcba9876543210ull;
    j.ok = 0;
    j.queue_ns = 2345678;
    j.make_ns = 1234567;
    const char* want_fail = "first-use: cs-job content=fedcba9876543210 ok=0 queue=2.345 make=1.234";
    CHECK(first_use_format_cs_job(&j, line, sizeof line) == strlen(want_fail));
    CHECK(!strcmp(line, want_fail));
    CHECK(first_use_format_cs_job(NULL, line, sizeof line) == 0 && line[0] == 0);
    CHECK(first_use_format_cs_job(&j, NULL, sizeof line) == 0);
    CHECK(first_use_format_cs_job(&j, line, 0) == 0);
}

static void test_limit(void) {
    int ok = 1;
    for (unsigned i = 1; i <= FIRST_USE_LINES_MAX; i++)
        if (first_use_line_take() != FIRST_USE_LINE_OK) ok = 0;
    CHECK(ok);
    CHECK(first_use_line_take() == FIRST_USE_LINE_LIMIT);
    CHECK(first_use_line_take() == FIRST_USE_LINE_NONE);
    CHECK(first_use_line_take() == FIRST_USE_LINE_NONE);
    char line[FIRST_USE_LINE_MAX];
    CHECK(first_use_format_limit(line, sizeof line) == strlen("first-use: limit reached (4096 lines)"));
    CHECK(!strcmp(line, "first-use: limit reached (4096 lines)"));
    CHECK(first_use_format_limit(NULL, sizeof line) == 0);
    CHECK(first_use_format_limit(line, 0) == 0);
}

int main(void) {
    test_lead();
    test_span();
    test_format_gfx();
    test_format_gfx_link();
    test_format_cs();
    test_format_cs_job();
    test_limit();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("first_use: ok\n");
    return 0;
}
