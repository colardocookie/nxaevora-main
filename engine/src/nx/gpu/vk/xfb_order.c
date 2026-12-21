/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* SNX_ARCEUS_XFB_ORDER's event recorder and pure frame analysis (xfb_order.h). The recorder has fixed arrays and is
   owned by the first thread that draws, with no lock and no wait. The analysis reads one frame's events and has no
   Vulkan and no global state. Off or between recorded frames, the draw and write hooks test one int and do nothing. */
#include "nx/gpu/vk/xfb_order.h"
#include "nx/runtime/platform/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int g_xfb_order_on = -1;
int g_xfb_order_rec;

/* the owner thread: set by the first draw hook, read by the other hooks and the present */
static _Thread_local int t_xfb_owner;

/* the owner thread's recorder: fixed event array, lost count and per-draw state; the atomic fields
   are changed by other threads too and all others only by the owner */
static struct {
    XfbOrderEvent ev[XFB_ORDER_MAX_EVENTS];
    uint32_t n, lost, draw_no;
    uint8_t capture;
    uint8_t in_draw; /* between draw_begin and draw_end: no pending present closes the frame there */
    uint64_t prog, target;
    uint32_t frame;
    uint32_t owner_seen; /* 0 until the first draw claims ownership, then 1 */
    uint32_t pending;    /* present + 1 asked by a thread other than the owner */
    uint32_t foreign;
    uint64_t foreign_bytes;
    /* averages of the complete logged frames, one sum for each result counter */
    uint32_t frames;
    uint64_t sum[11];
} g_xfo;

/* the names of the source array, for the log: never positions the reader must know */
static const char* const g_xfb_src_names[XFB_ORDER_SOURCES] = {"vertex", "index",    "uniform", "texture", "storage",
                                                               "copy",   "dispatch", "inline",  "clear",   "release",
                                                               "draw",   "other",    "landing"};

/* ------------------------------------------------------------ pure frame analysis */
enum {
    XFB_F_IN_WRITTEN = 1u << 0,
    XFB_F_IN_CAPTURED = 1u << 1,
    XFB_F_OUT_READ = 1u << 2,
    XFB_F_OUT_WRITTEN = 1u << 3,
    XFB_F_UNKNOWN = 1u << 4
};

typedef struct {
    XfbOrderResult* out;
    const XfbOrderEvent* ev;
    uint32_t n;
    uint64_t first_target, cap_prog;
    uint32_t cap_draw, flags, in_src_bits, wr_src_bits;
    uint32_t first_other;
    uint8_t have_target, multi_target, run_active, in_cap, have_detail;
    uint8_t have_other, conflict_after_other;
    XfbOrderDetail detail;
} XfbScan;

/* byte ranges [a, a + alen) and [b, b + blen) share at least one byte */
static int xfb_range_overlap(uint64_t a, uint64_t alen, uint64_t b, uint64_t blen) {
    if (!alen || !blen) return 0;
    if (a <= b) return b - a < alen;
    return a - b < blen;
}

/* a GPU write that ends a run: copy, draw, dispatch, clear, release or other, not inline or landing */
static int xfb_writer_ends_run(uint8_t src) {
    return src == XFB_ORDER_SRC_COPY || src == XFB_ORDER_SRC_DRAW || src == XFB_ORDER_SRC_DISPATCH ||
           src == XFB_ORDER_SRC_CLEAR || src == XFB_ORDER_SRC_RELEASE || src == XFB_ORDER_SRC_OTHER;
}

/* the first range that made a draw non-movable is the one its detail line names */
static void xfb_detail_set(XfbScan* s, uint32_t reason, const XfbOrderEvent* range, uint32_t earlier_draw,
                           uint8_t earlier_kind, uint8_t earlier_src) {
    if (s->have_detail) return;
    s->have_detail = 1;
    XfbOrderDetail* d = &s->detail;
    d->prog = s->cap_prog;
    d->gva = range->gva;
    d->len = range->len;
    d->draw = s->cap_draw;
    d->earlier_draw = earlier_draw;
    d->reason = (uint8_t)reason;
    d->earlier_kind = earlier_kind;
    d->earlier_src = earlier_src;
}

/* a draw with a render target updates the first and differing target ids before_other tests against */
static void xfb_note_target(XfbScan* s, uint64_t target) {
    if (!target) return;
    if (!s->have_target) {
        s->have_target = 1;
        s->first_target = target;
    } else if (s->first_target != target)
        s->multi_target = 1;
}

/* a conflicting earlier event after the first other draw keeps a draw out of movable_front */
static void xfb_note_conflict(XfbScan* s, uint32_t at) {
    if (s->have_other && at > s->first_other) s->conflict_after_other = 1;
}

static void xfb_finish_cap(XfbScan* s) {
    if (!s->in_cap) return;
    s->in_cap = 0;
    const int unknown = (s->flags & XFB_F_UNKNOWN) != 0;
    if (!s->flags) {
        s->out->movable++;
        s->out->movable_front++;
    } else if (!unknown && !s->conflict_after_other) {
        s->out->movable_front++;
    }
    if (!s->flags) return;
    if (s->out->ndetail < XFB_ORDER_MAX_DETAILS && s->have_detail) s->out->detail[s->out->ndetail++] = s->detail;
    if (s->flags & XFB_F_IN_WRITTEN) {
        s->out->in_written++;
        for (uint32_t b = 0; b < XFB_ORDER_SOURCES; b++) {
            if ((s->in_src_bits >> b) & 1u) s->out->in_written_src[b]++;
            if ((s->wr_src_bits >> b) & 1u) s->out->in_written_writer[b]++;
        }
    }
    if (s->flags & XFB_F_IN_CAPTURED) s->out->in_captured++;
    if (s->flags & XFB_F_OUT_READ) s->out->out_read++;
    if (s->flags & XFB_F_OUT_WRITTEN) s->out->out_written++;
    if (unknown) s->out->unknown++;
}

static void xfb_begin_cap(XfbScan* s, const XfbOrderEvent* e) {
    s->in_cap = 1;
    s->cap_draw = e->draw;
    s->cap_prog = e->prog;
    s->flags = 0;
    s->in_src_bits = 0;
    s->wr_src_bits = 0;
    s->have_detail = 0;
    s->conflict_after_other = 0;
    s->out->skinned++;
    if (e->target) s->out->with_target++;
    if (!s->have_target || (!s->multi_target && s->first_target == e->target)) s->out->before_other++;
    xfb_note_target(s, e->target);
    if (!s->run_active) s->out->runs++;
    s->run_active = 1;
}

/* an input of a capture: unknown range, earlier GPU write or earlier capture output */
static void xfb_process_input(XfbScan* s, uint32_t at, const XfbOrderEvent* e) {
    if (!e->len) {
        s->flags |= XFB_F_UNKNOWN;
        xfb_detail_set(s, XFB_ORDER_REASON_UNKNOWN, e, UINT32_MAX, XFB_ORDER_KINDS, XFB_ORDER_SOURCES);
        return;
    }
    const XfbOrderEvent *wr = NULL, *cap = NULL;
    for (uint32_t j = 0; j < at; j++) {
        const XfbOrderEvent* p = &s->ev[j];
        if (p->kind == XFB_ORDER_GPU_WRITE && p->src != XFB_ORDER_SRC_LANDING &&
            !(p->src == XFB_ORDER_SRC_DRAW && p->draw == s->cap_draw) &&
            xfb_range_overlap(e->gva, e->len, p->gva, p->len)) {
            s->flags |= XFB_F_IN_WRITTEN;
            if (e->src < XFB_ORDER_SOURCES) s->in_src_bits |= 1u << e->src;
            if (p->src < XFB_ORDER_SOURCES) s->wr_src_bits |= 1u << p->src;
            if (!wr) wr = p;
            xfb_note_conflict(s, j);
        } else if (p->kind == XFB_ORDER_CAPTURE_OUT && p->draw != s->cap_draw &&
                   xfb_range_overlap(e->gva, e->len, p->gva, p->len)) {
            s->flags |= XFB_F_IN_CAPTURED;
            if (!cap) cap = p;
            xfb_note_conflict(s, j);
        }
    }
    if (wr)
        xfb_detail_set(s, XFB_ORDER_REASON_IN_WRITTEN, e, wr->draw, wr->kind, wr->src);
    else if (cap)
        xfb_detail_set(s, XFB_ORDER_REASON_IN_CAPTURED, e, cap->draw, cap->kind, cap->src);
}

/* an output of a capture: earlier read by another draw, or earlier GPU write or capture output */
static void xfb_process_output(XfbScan* s, uint32_t at, const XfbOrderEvent* e) {
    if (!e->len) return;
    const XfbOrderEvent *rd = NULL, *wr = NULL;
    for (uint32_t j = 0; j < at; j++) {
        const XfbOrderEvent* p = &s->ev[j];
        if ((p->kind == XFB_ORDER_READ || p->kind == XFB_ORDER_CAPTURE_IN) && p->draw != s->cap_draw &&
            xfb_range_overlap(e->gva, e->len, p->gva, p->len)) {
            s->flags |= XFB_F_OUT_READ;
            if (!rd) rd = p;
            xfb_note_conflict(s, j);
        } else if (((p->kind == XFB_ORDER_GPU_WRITE && p->src != XFB_ORDER_SRC_LANDING &&
                     !(p->src == XFB_ORDER_SRC_DRAW && p->draw == s->cap_draw)) ||
                    (p->kind == XFB_ORDER_CAPTURE_OUT && p->draw != s->cap_draw)) &&
                   xfb_range_overlap(e->gva, e->len, p->gva, p->len)) {
            s->flags |= XFB_F_OUT_WRITTEN;
            if (!wr) wr = p;
            xfb_note_conflict(s, j);
        }
    }
    if (rd)
        xfb_detail_set(s, XFB_ORDER_REASON_OUT_READ, e, rd->draw, rd->kind, rd->src);
    else if (wr)
        xfb_detail_set(s, XFB_ORDER_REASON_OUT_WRITTEN, e, wr->draw, wr->kind, wr->src);
}

/* a write that the current skinning draw itself makes, to its targets or storage: it does not end its own run */
static int xfb_own_draw_write(const XfbScan* s, const XfbOrderEvent* e) {
    return s->in_cap && e->src == XFB_ORDER_SRC_DRAW && e->draw == s->cap_draw;
}

void xfb_order_analyze(const XfbOrderEvent* events, uint32_t n, uint32_t lost, XfbOrderResult* result) {
    if (!result) return;
    memset(result, 0, sizeof *result);
    result->lost = lost;
    result->incomplete = lost ? 1 : 0;
    if (!events) n = 0;
    XfbScan s;
    memset(&s, 0, sizeof s);
    s.out = result;
    s.ev = events;
    s.n = n;
    for (uint32_t i = 0; i < n; i++) {
        const XfbOrderEvent* e = &events[i];
        if (e->kind == XFB_ORDER_READ) {
            s.run_active = 0; /* another draw's read lies between skinning draws */
        } else if (e->kind == XFB_ORDER_GPU_WRITE) {
            if (e->src == XFB_ORDER_SRC_LANDING) {
                result->landed++;
                result->landed_bytes += e->len;
            } else if (!e->len) {
                result->unknown_writes++;
            } else if (xfb_writer_ends_run(e->src) && !xfb_own_draw_write(&s, e)) {
                s.run_active = 0;
            }
        } else if (e->kind == XFB_ORDER_CAPTURE_IN || e->kind == XFB_ORDER_CAPTURE_OUT) {
            if (!s.in_cap || e->draw != s.cap_draw) {
                xfb_finish_cap(&s);
                xfb_begin_cap(&s, e);
            } else if (!s.cap_prog && e->prog)
                s.cap_prog = e->prog;
            if (e->kind == XFB_ORDER_CAPTURE_IN)
                xfb_process_input(&s, i, e);
            else
                xfb_process_output(&s, i, e);
        } else if (e->kind == XFB_ORDER_OTHER_PASS) {
            if (!s.have_other) {
                s.have_other = 1;
                s.first_other = i;
            }
            xfb_note_target(&s, e->target);
            s.run_active = 0; /* every other draw ends a run */
        }
    }
    xfb_finish_cap(&s);
}

/* ------------------------------------------------------------ recorder and log */
static void xfb_order_push(uint8_t kind, uint8_t src, uint64_t gva, uint64_t len, uint32_t draw, uint64_t target,
                           uint64_t prog) {
    if (g_xfo.n >= XFB_ORDER_MAX_EVENTS) {
        g_xfo.lost++;
        return;
    }
    XfbOrderEvent* e = &g_xfo.ev[g_xfo.n++];
    e->gva = gva;
    e->len = len;
    e->target = target;
    e->prog = prog;
    e->draw = draw;
    e->kind = kind;
    e->src = src;
}

static void xfb_order_read_switch(void) {
    const char* v = getenv("SNX_ARCEUS_XFB_ORDER");
    const int on = v && !strcmp(v, "1");
    const int prev = __atomic_exchange_n(&g_xfb_order_on, on, __ATOMIC_RELAXED);
    if (prev < 0 && on)
        LOG("xfb-order: SNX_ARCEUS_XFB_ORDER=1: one frame of each %u presents, read-only\n", XFB_ORDER_PERIOD);
}

static const char* xfb_order_reason_name(uint8_t reason) {
    static const char* const names[] = {"none", "in_written", "in_captured", "out_read", "out_written", "unknown"};
    if (reason >= sizeof names / sizeof names[0]) return "?";
    return names[reason];
}

/* the named counts of sources [first, last], for the log */
static void xfb_order_names(char* buf, size_t cap, const uint32_t* counts, int first, int last) {
    size_t at = 0;
    if (!cap) return;
    buf[0] = 0;
    for (int i = first; i <= last && at + 1 < cap; i++) {
        int n = snprintf(buf + at, cap - at, "%s%s:%u", i == first ? "" : ",", g_xfb_src_names[i], counts[i]);
        if (n > 0) at += (size_t)n < cap - at ? (size_t)n : cap - 1 - at;
    }
}

static void xfb_order_log(uint32_t frame, const XfbOrderResult* r, uint64_t analyze_us) {
    if (!r->skinned) return;
    if (!r->incomplete) {
        g_xfo.frames++;
        g_xfo.sum[0] += r->skinned;
        g_xfo.sum[1] += r->before_other;
        g_xfo.sum[2] += r->runs;
        g_xfo.sum[3] += r->in_written;
        g_xfo.sum[4] += r->in_captured;
        g_xfo.sum[5] += r->out_read;
        g_xfo.sum[6] += r->out_written;
        g_xfo.sum[7] += r->unknown;
        g_xfo.sum[8] += r->movable;
        g_xfo.sum[9] += r->movable_front;
        g_xfo.sum[10] += r->with_target;
    }
    char in_names[192], wr_names[192];
    xfb_order_names(in_names, sizeof in_names, r->in_written_src, XFB_ORDER_SRC_VERTEX, XFB_ORDER_SRC_STORAGE);
    xfb_order_names(wr_names, sizeof wr_names, r->in_written_writer, XFB_ORDER_SRC_COPY, XFB_ORDER_SRC_OTHER);
    const double frames = g_xfo.frames ? (double)g_xfo.frames : 1.0;
    LOG("xfb-order: frame=%u skinned=%u before_other=%u runs=%u in_written=%u in_captured=%u out_read=%u "
        "out_written=%u unknown=%u unknown_writes=%u movable=%u movable_front=%u with_target=%u landed=%u "
        "landed_bytes=%llu foreign=%u foreign_bytes=%llu incomplete=%u lost=%u analyze_us=%llu in_src=%s by=%s "
        "frames=%u avg=%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f\n",
        frame, r->skinned, r->before_other, r->runs, r->in_written, r->in_captured, r->out_read, r->out_written,
        r->unknown, r->unknown_writes, r->movable, r->movable_front, r->with_target, r->landed,
        (unsigned long long)r->landed_bytes, r->foreign, (unsigned long long)r->foreign_bytes, (unsigned)r->incomplete,
        r->lost, (unsigned long long)analyze_us, in_names, wr_names, g_xfo.frames, (double)g_xfo.sum[0] / frames,
        (double)g_xfo.sum[1] / frames, (double)g_xfo.sum[2] / frames, (double)g_xfo.sum[3] / frames,
        (double)g_xfo.sum[4] / frames, (double)g_xfo.sum[5] / frames, (double)g_xfo.sum[6] / frames,
        (double)g_xfo.sum[7] / frames, (double)g_xfo.sum[8] / frames, (double)g_xfo.sum[9] / frames,
        (double)g_xfo.sum[10] / frames);
    for (uint32_t k = 0; k < r->ndetail; k++) {
        const XfbOrderDetail* d = &r->detail[k];
        long long earlier = d->earlier_draw == UINT32_MAX ? -1 : (long long)d->earlier_draw;
        LOG("xfb-order: frame=%u draw=%u vs=%llx reason=%s gva=%llx len=%llu earlier=%lld\n", frame, d->draw,
            (unsigned long long)d->prog, xfb_order_reason_name(d->reason), (unsigned long long)d->gva,
            (unsigned long long)d->len, earlier);
    }
}

static uint64_t xfb_order_now_ns(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void xfb_order_finish(XfbOrderResult* out) {
    if (!__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE)) {
        if (out) memset(out, 0, sizeof *out);
        return;
    }
    __atomic_store_n(&g_xfb_order_rec, 0, __ATOMIC_RELEASE);
    const uint64_t t0 = xfb_order_now_ns();
    XfbOrderResult r;
    xfb_order_analyze(g_xfo.ev, g_xfo.n, g_xfo.lost, &r);
    const uint64_t t1 = xfb_order_now_ns();
    const uint64_t analyze_us = t1 > t0 ? (t1 - t0) / 1000ull : 0ull;
    r.foreign = __atomic_load_n(&g_xfo.foreign, __ATOMIC_RELAXED);
    r.foreign_bytes = __atomic_load_n(&g_xfo.foreign_bytes, __ATOMIC_RELAXED);
    xfb_order_log(g_xfo.frame, &r, analyze_us);
    g_xfo.n = 0;
    g_xfo.lost = 0;
    g_xfo.draw_no = 0;
    g_xfo.in_draw = 0;
    g_xfo.capture = 0;
    __atomic_store_n(&g_xfo.foreign, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfo.foreign_bytes, 0ull, __ATOMIC_RELAXED);
    if (out) *out = r;
}

static void xfb_order_begin_frame(uint32_t present) {
    g_xfo.frame = present;
    g_xfo.n = 0;
    g_xfo.lost = 0;
    g_xfo.draw_no = 0;
    g_xfo.capture = 0;
    __atomic_store_n(&g_xfo.foreign, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfo.foreign_bytes, 0ull, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfb_order_rec, 1, __ATOMIC_RELEASE);
}

/* the present on the owner thread: close the old frame, start one when the present is due */
static void xfb_order_present_now(uint32_t present) {
    if (__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE)) xfb_order_finish(NULL);
    if (present % XFB_ORDER_PERIOD == 0) xfb_order_begin_frame(present);
}

/* the owner's next hook after a non-owner present closes the frame it asked for */
static void xfb_order_service(void) {
    uint32_t p = __atomic_exchange_n(&g_xfo.pending, 0u, __ATOMIC_ACQ_REL);
    if (p) xfb_order_present_now(p - 1);
}

void xfb_order_present(uint32_t present) {
    int on = __atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED);
    if (on < 0) {
        xfb_order_read_switch();
        on = __atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED);
    }
    if (on <= 0) return;
    if (!t_xfb_owner) {
        __atomic_store_n(&g_xfo.pending, present + 1, __ATOMIC_RELEASE);
        return;
    }
    xfb_order_present_now(present);
}

int xfb_order_draw_begin(int capture, uint64_t prog, uint64_t target) {
    if (__atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED) <= 0) return 0;
    if (!t_xfb_owner) {
        uint32_t expected = 0;
        if (!__atomic_compare_exchange_n(&g_xfo.owner_seen, &expected, 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            /* another drawing thread records nothing; a draw in a recorded frame counts in foreign */
            if (__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE))
                __atomic_add_fetch(&g_xfo.foreign, 1u, __ATOMIC_RELAXED);
            return 0;
        }
        t_xfb_owner = 1;
        /* the owner is known now: an older pending present starts no frame, the next due one does */
        __atomic_store_n(&g_xfo.pending, 0u, __ATOMIC_RELEASE);
    } else if (__atomic_load_n(&g_xfo.pending, __ATOMIC_ACQUIRE)) {
        xfb_order_service();
    }
    if (!__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE)) return 0;
    g_xfo.in_draw = 1;
    g_xfo.capture = capture ? 1u : 0u;
    g_xfo.prog = prog;
    g_xfo.target = target;
    if (!capture) xfb_order_push(XFB_ORDER_OTHER_PASS, XFB_ORDER_SRC_VERTEX, 0, 0, g_xfo.draw_no, target, 0);
    return 1;
}

void xfb_order_input(uint8_t src, uint64_t gva, uint64_t len) {
    if (__atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED) <= 0 || !t_xfb_owner) return;
    if (!__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE)) return;
    if (g_xfo.capture)
        xfb_order_push(XFB_ORDER_CAPTURE_IN, src, gva, len, g_xfo.draw_no, g_xfo.target, g_xfo.prog);
    else
        xfb_order_push(XFB_ORDER_READ, src, gva, len, g_xfo.draw_no, 0, 0);
}

void xfb_order_output(uint64_t gva, uint64_t len) {
    if (__atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED) <= 0 || !t_xfb_owner) return;
    if (!__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE) || !g_xfo.capture) return;
    xfb_order_push(XFB_ORDER_CAPTURE_OUT, XFB_ORDER_SRC_VERTEX, gva, len, g_xfo.draw_no, g_xfo.target, g_xfo.prog);
}

void xfb_order_draw_end(void) {
    if (__atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED) <= 0 || !t_xfb_owner) return;
    if (!__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE)) return;
    g_xfo.draw_no++;
    g_xfo.in_draw = 0;
    g_xfo.capture = 0;
}

void xfb_order_write(uint64_t gva, uint64_t len, uint8_t src) {
    if (__atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED) <= 0) return;
    if (!t_xfb_owner) {
        if (!__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE)) return;
        __atomic_add_fetch(&g_xfo.foreign, 1u, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_xfo.foreign_bytes, len, __ATOMIC_RELAXED);
        return;
    }
    if (!g_xfo.in_draw && __atomic_load_n(&g_xfo.pending, __ATOMIC_ACQUIRE)) xfb_order_service();
    if (!__atomic_load_n(&g_xfb_order_rec, __ATOMIC_ACQUIRE)) return;
    xfb_order_push(XFB_ORDER_GPU_WRITE, src, gva, len, g_xfo.draw_no, 0, 0);
}
