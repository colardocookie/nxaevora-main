/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */
#ifndef SNX_W26_BRIDGE_H
#define SNX_W26_BRIDGE_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

/* Constant NULL at ordinary call sites removes instrumentation from hot loops. */
#if defined(__clang__) || defined(__GNUC__)
#define B26_INLINE static inline __attribute__((always_inline))
#else
#define B26_INLINE static inline
#endif

#define B26_SER(X) X(root_ns) X(validate_ns) X(wire_ns) X(unpin_ns) X(roots) X(ready) X(chunks) X(raw) \
    X(calls) X(dead) X(depth_stop) X(budget) X(raw_ops) X(pinned) X(pin_bytes) X(scratch) X(scratch_bytes) \
    X(small) X(mid) X(big) X(small_bytes) X(mid_bytes) X(big_bytes) X(eligible) X(eligible_bytes) \
    X(ref_fail) X(growth) X(tex_slices) X(tex_fix) X(comparisons) X(pin_small) X(pin_mid) X(pin_big) X(pin_small_bytes) X(pin_mid_bytes) X(pin_big_bytes) X(side) X(checks) X(wire_n) X(wire_bytes) X(ready_ref_fail)
#define B26_SYNC(X) X(setup_ns) X(snapshot_wait_ns) X(snapshot_hold_ns) X(host_ns) X(vk_wait_ns) \
    X(sweep_ns) X(class_ns) X(drop_wait_ns) X(drop_hold_ns) X(sort_ns) X(inv_ns) X(sync_tail_ns) \
    X(live) X(host_miss) X(host_reuse) X(single) X(wide) X(dirty) X(drop) X(dirty_runs) X(invalidations) \
    X(inv_bytes) X(blocked) X(wide_full) X(empty_sync) X(sync_fail) X(fallback_ns) X(fallback)
#define B26_PUB(X) X(merge_ns) X(pub_host_ns) X(pub_wait_ns) X(pub_sweep_ns) X(ranges_wait_ns) \
    X(ranges_hold_ns) X(pub_tail_ns) X(acquire_ns) X(empty_pub) X(pending) X(merged) X(cpu_runs) X(mixed) X(alias_restore) \
    X(pub_miss) X(pub_dup) X(pub_hosts) X(exact) X(negative) X(positive) X(diff) X(same) X(disjoint) \
    X(page_tests) X(multi_tests) X(wide_tests) X(landing) X(legacy) X(trims) X(splits) X(removes) \
    X(extends) X(inserts) X(filter_updates) X(grows) X(published) X(acquire_all)
#define B26_FIELDS(X) B26_SER(X) B26_SYNC(X) B26_PUB(X)
typedef struct {
#define B26_FIELD(k) uint64_t k;
    B26_FIELDS(B26_FIELD)
#undef B26_FIELD
} B26Counts;

typedef struct B26Job {
    B26Counts c;
    uint64_t (*now)(void);
    uint64_t last, serial;
    unsigned bad, max_depth, overlap;
} B26Job;

static inline void b26_mark(B26Job* b, uint64_t* dest) {
    const uint64_t t = b->now();
    if (!t || t < b->last) b->bad = 1;
    else if (dest) *dest += t - b->last;
    b->last = t;
}
#define B26_START(b) do { if (b) b26_mark(b, NULL); } while (0)
#define B26_END(b,k) do { if (b) b26_mark(b, &(b)->c.k); } while (0)

typedef struct {
    B26Counts c;
    uint64_t jobs, accepted, sampled, rejected, failed_sample, failed_budget, failed_ref, bad, first, last, first_frame, last_frame;
    unsigned max_depth;
} B26Window;

/* One GPU submitter. Rotate a single sample within each block of 32 jobs
   separately for flush and present, independent of the reporting cadence. */
static inline int b26_sample(uint64_t ordinal) {
    return (ordinal & 31) == ((ordinal >> 5) & 31);
}
static inline void b26_fold(B26Window* w, const B26Job* b, uint64_t frame, int ok) {
    if (!w->jobs++) w->first_frame = frame;
    w->last_frame = frame;
    if (!ok) {
        ++w->rejected;
        if (b) {
            ++w->failed_sample;
            w->failed_budget += !!b->c.budget;
            w->failed_ref += b->c.ref_fail;
        }
        return;
    }
    ++w->accepted;
    if (!b) return;
    const B26Counts* c = &b->c;
    if (b->bad || !b->serial || c->roots != c->ready + c->chunks + c->raw ||
        c->drop > c->dirty || c->dirty > c->live || c->positive != c->same + c->diff + c->disjoint ||
        c->pinned != c->pin_small + c->pin_mid + c->pin_big ||
        c->pin_bytes != c->pin_small_bytes + c->pin_mid_bytes + c->pin_big_bytes ||
        c->pinned + c->scratch != c->wire_n || c->pin_bytes + c->scratch_bytes != c->wire_bytes) {
        ++w->bad;
        return;
    }
#define B26_CHECK(k) if (c->k > UINT64_MAX - w->c.k) { ++w->bad; return; }
    B26_FIELDS(B26_CHECK)
#undef B26_CHECK
    if (!w->sampled++) w->first = b->serial;
    w->last = b->serial;
    if (w->max_depth < b->max_depth) w->max_depth = b->max_depth;
#define B26_ADD(k) w->c.k += c->k;
    B26_FIELDS(B26_ADD)
#undef B26_ADD
}

static inline int b26_format(char* line, size_t size, const B26Window* w, int present, unsigned part) {
#define B26_FMT(k) " " #k "=%llu"
#define B26_VAL(k) , (unsigned long long)w->c.k
#define B26_U(k) (unsigned long long)w->k
    int n = snprintf(line, size, "w26-bridge: version=1 present=%d jobs=%llu accepted=%llu rejected=%llu "
                     "failed_sample=%llu failed_budget=%llu failed_ref=%llu sampled=%llu bad=%llu "
                     "first_frame=%llu last_frame=%llu first_serial=%llu last_serial=%llu max_depth=%u",
                     present, B26_U(jobs), B26_U(accepted), B26_U(rejected), B26_U(failed_sample),
                     B26_U(failed_budget), B26_U(failed_ref), B26_U(sampled), B26_U(bad), B26_U(first_frame),
                     B26_U(last_frame), B26_U(first), B26_U(last), w->max_depth);
    if (n <= 0 || (size_t)n >= size) return 0;
    line += n;
    size -= (size_t)n;
    switch (part) {
    case 0: n = snprintf(line, size, " part=ser" B26_SER(B26_FMT) B26_SER(B26_VAL)); break;
    case 1: n = snprintf(line, size, " part=sync" B26_SYNC(B26_FMT) B26_SYNC(B26_VAL)); break;
    case 2: n = snprintf(line, size, " part=pub" B26_PUB(B26_FMT) B26_PUB(B26_VAL)); break;
    default: return 0;
    }
#undef B26_U
#undef B26_VAL
#undef B26_FMT
    return n > 0 && (size_t)n < size;
}
#endif
