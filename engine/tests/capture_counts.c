/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Compare capture reports against unconditional writes, including unreadable words,
   generation changes, page boundaries and diagnostic counter rollover. */
#include "nx/gpu/maxwell/capture_counts.h"
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                               \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static CaptureCounts c;

static void test_reasons(void) {
    memset(&c, 0, sizeof c);
    CHECK(cc_step(&c, 0x1000, 1, 1000, 1000) == 1); /* held: skipped, the address not entered */
    CHECK(c.n[CC_SKIPPED] == 1 && cc_seen(&c, 0x1000) == 0); /* (entered now, by the check) */
    memset(&c, 0, sizeof c);
    CHECK(cc_step(&c, 0x2004, 0, 1000, 1000) == 0); /* not readable without a wait: released, whatever w says */
    CHECK(c.n[CC_UNREAD] == 1);
    CHECK(cc_step(&c, 0x2004, 1, 0, 1000) == 0 && c.n[CC_FIRST] == 1);
    CHECK(cc_step(&c, 0x2004, 1, 7, 1000) == 0 && c.n[CC_CHANGED] == 1);
    CHECK(cc_step(&c, 0x2004, 1, 1000, 1000) == 1 && c.n[CC_SKIPPED] == 1);
    CHECK(cc_step(&c, 0x2004, 1, 1000, 999) == 0 && c.n[CC_CHANGED] == 2); /* another count: released */
}

/* the table fills, then every new address is FULL and the ones in it are still found */
static void test_full(void) {
    memset(&c, 0, sizeof c);
    for (uint64_t i = 0; i < CC_SEEN; i++) CHECK(cc_step(&c, 0x40000000ull + 4 * i, 1, 0, 1000) == 0);
    CHECK(c.n[CC_FIRST] == CC_SEEN && c.n[CC_FULL] == 0);
    CHECK(cc_step(&c, 0x7, 1, 0, 1000) == 0 && c.n[CC_FULL] == 1);
    CHECK(cc_step(&c, 0x40000000ull + 4 * 123, 1, 5, 1000) == 0 && c.n[CC_CHANGED] == 1);
    CHECK(cc_step(&c, 0x40000000ull + 4 * (CC_SEEN - 1), 1, 5, 1000) == 0 && c.n[CC_CHANGED] == 2);
}

/* a stream of reports and guest writes over a few words, the key off and on: memory after each step is the same.
   With the key the word is read as the stream sees it (here memory, the releases performed at once) */
static void test_exact(void) {
    uint32_t off[4] = {0}, on[4] = {0};
    unsigned skipped = 0, steps = 0;
    srand(7);
    memset(&c, 0, sizeof c);
    for (int s = 0; s < 20000; s++) {
        const int i = rand() % 4, what = rand() % 10;
        if (what == 0) { /* the guest writes the word */
            const uint32_t v = rand() % 3 ? 0 : 1000;
            off[i] = on[i] = v;
            continue;
        }
        const uint32_t made = what == 1 ? 999 : 1000; /* now and then another count */
        off[i] = made;
        if (!cc_step(&c, 0x100 + 4 * (uint64_t)i, rand() % 8 != 0, on[i], made)) on[i] = made;
        else
            skipped++;
        steps++;
        CHECK(!memcmp(off, on, sizeof off));
    }
    CHECK(skipped > steps / 2 && c.n[CC_SKIPPED] == skipped && c.n[CC_UNREAD] > 0 && c.n[CC_CHANGED] > 0);
}

static void test_line(void) {
    memset(&c, 0, sizeof c);
    c.n[CC_SKIPPED] = 643200, c.n[CC_FIRST] = 1072, c.n[CC_CHANGED] = 60, c.n[CC_FULL] = 0, c.n[CC_UNREAD] = 6;
    char line[320];
    const size_t n = cc_line(&c, 600, line, sizeof line);
    CHECK(n == strlen(line) && n < sizeof line);
    CHECK(strstr(line, "perf-capture-counts: frames=600 ") == line);
    CHECK(strstr(line, " skipped=1072.0 released=1.8/0.1/0.0/0.0") != NULL);
    for (int k = 0; k < CC_N; k++) CHECK(c.n[k] == 0); /* taken */
    char small[40];
    const size_t m = cc_line(&c, 0, small, sizeof small);
    CHECK(m == strlen(small) && m == sizeof small - 1 && !strncmp(small, "perf-capture-counts: frames=1 ", 30));
}

/* =2's span length: an END's 16 bytes, the rest of a span a lies in, and never past a's page */
static void test_span_len(void) {
    CcSpan s = {0};
    CHECK(cc_span_len(&s, 0x1004) == 16 && cc_span_len(&s, 0x1FF8) == 8 && cc_span_len(&s, 0x1FFE) == 4);
    s.lo = 0x1004, s.hi = 0x1014;
    CHECK(cc_span_len(&s, 0x100C) == 8 && cc_span_len(&s, 0x1010) == 4 && cc_span_len(&s, 0x1014) == 16);
    CHECK(cc_span_len(&s, 0x1000) == 16 && cc_span_len(&s, 0x1012) == 16); /* outside, or a word past its end */
    /* a word is taken from the span only whole inside it: its last word yes, one running past its end no */
    s.gen = 5, s.read = 1;
    for (int i = 0; i < 16; i++) s.b[i] = (uint8_t)(0x10 + i);
    int read = 0;
    uint32_t word = 0;
    CHECK(!cc_span_len(&s, UINT64_MAX - 2) && cc_span_len(&s, UINT64_MAX - 4) == 4);
    CHECK(!cc_span_word(&s, UINT64_MAX - 2, 5, &read, &word));
    CHECK(cc_span_word(&s, 0x1010, 5, &read, &word) == 1 && read && word == 0x1F1E1D1Cu);
    CHECK(cc_span_word(&s, 0x1012, 5, &read, &word) == 0 && cc_span_word(&s, 0x1014, 5, &read, &word) == 0);
    CHECK(cc_span_word(&s, 0x1002, 5, &read, &word) == 0 && cc_span_word(&s, 0x1010, 6, &read, &word) == 0);
}

/* =2's model: two control blocks, each END the disable (the span forgotten) and four reports at address + 4 + 4i.
   Between an END's words results are added (gen) or land (none), mappings change (gen), and each release made counts
   (gen). The guest writes only between ENDs. Memory with the key equals memory without it after every step */
static struct {
    uint32_t off[8], on[8], pv[8];
    int pend[8], after_off[8], after_on[8]; /* a result pending, and a release made since it was added */
    uint64_t gen;
} m2;
static uint64_t m2_addr(int w) { return (w < 4 ? 0x1000u : 0x3000u) + 4 + 4 * (uint64_t)(w & 3); }
static int m2_word(uint64_t a) { return (int)((a & 0xFFF) - 4) / 4 + (a >= 0x3000 ? 4 : 0); }
static int m2_read(uint64_t a, void* dst, uint32_t len) {
    uint8_t* d = dst;
    for (uint64_t x = a; x < a + len; x += 4) {
        /* past the block: zero, nothing pending */
        const int w = (x & 0xFFF) >= 4 && (x & 0xFFF) < 20 ? m2_word(x) : -1;
        if (w >= 0 && m2.pend[w]) return 0;
        const uint32_t v = w >= 0 ? m2.on[w] : 0;
        d[x - a] = (uint8_t)v, d[x - a + 1] = (uint8_t)(v >> 8), d[x - a + 2] = (uint8_t)(v >> 16),
                 d[x - a + 3] = (uint8_t)(v >> 24);
    }
    return 1;
}
static void m2_between(void) { /* another thread, between two words */
    const int w = rand() % 8, what = rand() % 40;
    if (what == 0 && !m2.pend[w]) { /* a result added over the word */
        m2.pend[w] = 1, m2.pv[w] = rand() % 2 ? 1000 : 3, m2.after_off[w] = m2.after_on[w] = 0;
        m2.gen++;
    } else if (what < 6 && m2.pend[w]) { /* it lands: under a release made since, the release wins */
        if (!m2.after_off[w]) m2.off[w] = m2.pv[w];
        if (!m2.after_on[w]) m2.on[w] = m2.pv[w];
        m2.pend[w] = 0;
    } else if (what == 6 || what == 7)
        m2.gen++; /* a mapping change or reset */
}
static void test_span_exact(void) {
    CcSpan span = {0};
    unsigned skipped = 0, reused = 0, steps = 0;
    srand(11);
    memset(&c, 0, sizeof c);
    memset(&m2, 0, sizeof m2);
    for (int e = 0; e < 6000; e++) {
        const int blk = rand() % 2;
        if (rand() % 4 == 0) { /* the guest writes a word between ENDs */
            const int w = rand() % 8;
            m2.off[w] = m2.on[w] = rand() % 3 ? 0 : 1000;
        }
        span.hi = 0; /* the disable */
        for (int i = 0; i < 4; i++) {
            const int w = blk * 4 + i;
            const uint32_t made = rand() % 10 ? 1000 : 999;
            m2_between();
            m2.off[w] = made;
            if (m2.pend[w]) m2.after_off[w] = 1;
            uint32_t word = 0;
            int re;
            const int read = cc_span_take(&span, m2_addr(w), m2.gen, m2_read, &word, &re);
            reused += re;
            if (cc_step(&c, m2_addr(w), read, word, made))
                skipped++;
            else {
                m2.on[w] = made, m2.gen++; /* the release, queued */
                if (m2.pend[w]) m2.after_on[w] = 1;
            }
            steps++;
            CHECK(!memcmp(m2.off, m2.on, sizeof m2.off));
        }
    }
    CHECK(skipped > steps / 2 && reused > steps / 4 && c.n[CC_UNREAD] > 0 && c.n[CC_CHANGED] > 0);
}

static void test_parse(void) {
    int bad = 1;
    const char* valid[] = {NULL, "", "0", "1", "2"};
    const char* invalid[] = {"3", "-1", "01", "1x", " 1"};
    for (int i = 0; i < 5; i++) {
        CHECK(cc_mode_parse(valid[i], &bad) == (i > 2 ? i - 2 : 0) && !bad);
        CHECK(!cc_mode_parse(invalid[i], &bad) && bad);
    }
    CHECK(cc_mode_parse("2", NULL) == 2 && !cc_mode_parse("3", NULL));
}

int main(void) {
    test_reasons();
    test_full();
    test_exact();
    test_line();
    test_span_len();
    test_span_exact();
    test_parse();
    if (failures) return 1;
    printf("capture_counts: ok\n");
    return 0;
}
