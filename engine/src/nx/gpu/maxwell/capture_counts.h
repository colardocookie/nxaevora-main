/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* SNX_ARCEUS_PERF_CAPTURE_COUNTS=1: a capture's END reports each buffer's byte count,
   which we make up (1000) and write by a payload release. When the word already holds that count as the stream sees
   it, the release would leave guest memory as it is, so none is made. engines.c decides with this, the window line
   reads its counts. Pure, so the host test includes it alone */
#ifndef SNX_GPU_MAXWELL_CAPTURE_COUNTS_H
#define SNX_GPU_MAXWELL_CAPTURE_COUNTS_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

static inline int cc_mode_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if ((v[0] == '0' || v[0] == '1' || v[0] == '2') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

#define CC_SEEN 4096u /* the report addresses released to, to tell a first release from a changed word */
/* skipped as held; released: first seen, the word changed, the table full, the word not readable without a wait */
enum { CC_SKIPPED, CC_FIRST, CC_CHANGED, CC_FULL, CC_UNREAD, CC_N };
typedef struct {
    uint64_t seen[CC_SEEN]; /* 0 empty: a report address is never 0 (engines.c asks only for one) */
    uint64_t n[CC_N];       /* the window's, written by the GPU thread, taken by the line */
} CaptureCounts;
extern CaptureCounts g_capture_counts; /* engines.c's */

/* 1 when a was released to before, else it is entered: 0, or -1 with the table full */
static inline int cc_seen(CaptureCounts* c, uint64_t a) {
    uint32_t i = (uint32_t)((a >> 2) * 0x9E3779B97F4A7C15ull >> 52) % CC_SEEN;
    for (uint32_t k = 0; k < CC_SEEN; k++, i = (i + 1) % CC_SEEN) {
        if (c->seen[i] == a) return 1;
        if (!c->seen[i]) {
            c->seen[i] = a;
            return 0;
        }
    }
    return -1;
}
/* the decision for the report at a: read 1 when word is the stream's value there, made the count it would write.
   1 to skip the release, 0 to make it as before. Each call counts once. The read sees releases queued at a's own GPU
   address (vk_release_read), not through an alias, which all write the same made-up count. A guest write to the word
   between this check and the release's landing is assumed not to happen: games wait on the fence first */
static inline int cc_step(CaptureCounts* c, uint64_t a, int read, uint32_t word, uint32_t made) {
    int k;
    if (read && word == made)
        k = CC_SKIPPED;
    else if (!read)
        k = CC_UNREAD;
    else {
        const int s = cc_seen(c, a);
        k = s > 0 ? CC_CHANGED : s < 0 ? CC_FULL : CC_FIRST;
    }
    __atomic_fetch_add(&c->n[k], 1, __ATOMIC_RELAXED);
    return k == CC_SKIPPED;
}
/* the window's line, its counts taken (another thread's line may read while the GPU thread counts) */
static inline size_t cc_line(CaptureCounts* c, uint32_t frames, char* out, size_t size) {
    uint64_t n[CC_N];
    for (int k = 0; k < CC_N; k++) n[k] = __atomic_exchange_n(&c->n[k], 0, __ATOMIC_RELAXED);
    const double f = frames ? frames : 1;
    const int w = snprintf(out, size,
                           "perf-capture-counts: frames=%u (a frame: capture byte count reports skipped as the word "
                           "held the count; released as first seen/changed/table full/unread) skipped=%.1f "
                           "released=%.1f/%.1f/%.1f/%.1f",
                           frames ? frames : 1, n[CC_SKIPPED] / f, n[CC_FIRST] / f, n[CC_CHANGED] / f, n[CC_FULL] / f,
                           n[CC_UNREAD] / f);
    return w < 0 ? 0 : (size_t)w < size ? (size_t)w : size ? size - 1 : 0;
}

/* =2: an END's four counts lie at address + 4 + 4i, so the first report reads 16 bytes
   once and the others take their word from it while the renderer's generation (results added, mapping changes,
   releases queued) is the one before that read. Any change sends the next word back to a read, and each disable (an
   END's first word) forgets the span, so no two ENDs share one */
#define CC_SPAN 16u
typedef struct {
    uint64_t lo, hi, gen; /* the bytes read, [lo, hi), and the generation before the read. hi 0: none */
    uint8_t b[CC_SPAN];
    int read; /* the bytes are the stream's, else not readable without a wait */
} CcSpan;
/* 1 when a's word lies in the span and gen is its generation: *read and *word from it */
static inline int cc_span_word(const CcSpan* s, uint64_t a, uint64_t gen, int* read, uint32_t* word) {
    if (!s->hi || gen != s->gen || a + 4 < a || a < s->lo || a + 4 > s->hi) return 0;
    const uint8_t* p = s->b + (a - s->lo);
    *read = s->read;
    *word = s->read ? (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 : 0;
    return 1;
}
/* the bytes a read from a takes: to the end of the span a lies in, else 16 kept in a's 4 KB page, at least the word */
static inline uint32_t cc_span_len(const CcSpan* s, uint64_t a) {
    if (a + 4 < a) return 0;
    if (s->hi && a >= s->lo && a + 4 <= s->hi) return (uint32_t)(s->hi - a);
    const uint64_t room = 4096 - (a & 4095);
    const uint32_t len = room < 4 ? 4 : room < CC_SPAN ? (uint32_t)room : CC_SPAN;
    return a + len < a ? 4 : len;
}

/* the word at a from the span, read again first (rd: the renderer's report_read) unless a lies in it and gen is the
   one it was read at. 1 with *word as the stream has it, 0 when not readable without a wait. *reused: from the span */
static inline int cc_span_take(CcSpan* s, uint64_t a, uint64_t gen, int (*rd)(uint64_t a, void* dst, uint32_t len),
                               uint32_t* word, int* reused) {
    int read = 0;
    *reused = cc_span_word(s, a, gen, &read, word);
    if (*reused) return read;
    const uint32_t len = cc_span_len(s, a);
    s->read = len && rd(a, s->b, len);
    s->lo = a, s->hi = len ? a + len : 0, s->gen = gen;
    return cc_span_word(s, a, gen, &read, word) && read;
}

#endif
