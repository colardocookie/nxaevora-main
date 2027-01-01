/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */
#ifndef SNX_W23_H
#define SNX_W23_H
#include <stdint.h>

/* Host-only. Pointers installed once at startup, before any guest or renderer thread.
   A null pointer also lets standalone kernel, watch and command-store users opt out. */
enum { W_CALL, W_COPY, W_SERIAL, W_OTHER, W_HELD, W_SLOW, W_CORE_LOCK, W_STRIPE,
       W_DRAIN, W_POOL, W_DETACH, W_FALLBACK, W_RETRY, W_LAND, W_TEXEL, W_MAP, W_READ,
       W_HCALL, W_HSTATE, W_HCTRL, W_HEND, W_HOTHER,
       W_POST, W_FINISH, W_SUBMIT, W_COMPLETE, W_CV, W_SVC, W_COUNT = W_SVC + 129 };
enum { W_HOST = 256, W_RING = 256 };
typedef struct {
    uint64_t id, start, end, size, frame, jobs, key, gen, signal, resume, waker, result, group;
    unsigned op, flags;
    /* CV-only burst. Signal selection and actual wake can have different producers. */
    uint64_t mutex, eligible, releaser, prior, release_prior, request, locked, owner, grant, finish_frame;
    unsigned requested_core, granted_core;
} WEvent;
typedef struct {
    uint64_t life, id, count[W_COUNT], ns[W_COUNT], fast[4];
    /* Pending belongs to the waiter, shared with signalers only under klock. */
    WEvent pending;
    uint64_t last_cv; /* klock, zero after an unsampled enqueue */
    WEvent landing; /* waiter after resume, shared only while queued under core_lk */
    unsigned wr, rd, busy;
    WEvent events[W_RING];
} WRow;
enum { P2_SIGNAL_EVENT = W_COUNT };
enum { P2_WAIT = 1, P2_RETURN, P2_SIGNAL };
struct P2;
typedef struct {
    struct P2* p2;
    void (*edge)(unsigned, uint64_t, uint64_t, uint64_t, unsigned);
    int on;
    uint64_t (*now)(void);
    unsigned (*current)(void);
    uint64_t frame, jobs, generation, overflow, exits, restores, incomplete;
    uint64_t cv_started, cv_finished;
    WRow rows[W_HOST + 1];
} WDiag;
extern _Thread_local unsigned w_depth, w_edge;
extern WDiag *w_kernel, *w_gpu, *w_store, *w_watch;
#define W_LOAD(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define W_INC(x) __atomic_add_fetch(&(x), 1, __ATOMIC_RELAXED)
#define W_TAKE(x) __atomic_exchange_n(&(x), 0, __ATOMIC_RELAXED)
static inline int w_on(WDiag* d) { return d && W_LOAD(d->on); }
/* 1 full, 2 list/SVC gates, 3 isolated keyed CV bursts. */
enum { W_CV_ONLY = 3 };
static inline int w_cv_only(WDiag* d) { return d && W_LOAD(d->on) == W_CV_ONLY; }
static inline int w_gates(WDiag* d) {
    const int mode = d ? W_LOAD(d->on) : 0;
    return mode == 1 || mode == 2;
}
static inline int w_cv_mode(const char* cv, int profile, int diag, int gates) {
    if (!cv || !cv[0] || (cv[0] == '0' && !cv[1])) return 0;
    return cv[0] == '1' && !cv[1] && profile && !diag && !gates ? W_CV_ONLY : -1;
}
/* Two consecutive enqueue frames in each 512. Rotate the phase to avoid
   sampling a fixed parity of periodic work. Never truncate a wait at a boundary. */
static inline int w_cv_frame(uint64_t f) {
    return ((f & 511u) - (128u + ((f >> 9) & 255u))) < 2u;
}
static inline int w_full(WDiag* d) { return d && W_LOAD(d->on) == 1; }
static inline uint64_t w_start(WDiag* d) { return w_full(d) ? d->now() : 0; }
static inline WRow* w_row(WDiag* d) {
    unsigned ix = d->current();
    return &d->rows[ix < W_HOST ? ix : W_HOST];
}
static inline void w_add(WRow* r, unsigned op, uint64_t dt) {
    W_INC(r->count[op]);
    if (dt) __atomic_fetch_add(&r->ns[op], dt, __ATOMIC_RELAXED);
}
static inline void w_note(WDiag* d, unsigned op) {
    if (w_full(d)) w_add(w_row(d), op, 0);
}
/* Single consumer on the VI thread. Shared host row has multiple producers.
   Never spin, even if a callback interrupts its own producer. */
static inline void w_publish(WDiag* d, WRow* r, WEvent e) {
    if (__atomic_exchange_n(&r->busy, 1, __ATOMIC_ACQUIRE)) {
        W_INC(d->overflow);
        return;
    }
    unsigned pos = W_LOAD(r->wr);
    if (pos - __atomic_load_n(&r->rd, __ATOMIC_ACQUIRE) >= W_RING) {
        W_INC(d->overflow);
    } else {
        r->events[pos % W_RING] = e;
        __atomic_store_n(&r->wr, pos + 1, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&r->busy, 0, __ATOMIC_RELEASE);
}
static inline int w_pop(WRow* r, WEvent* e) {
    unsigned pos = W_LOAD(r->rd);
    if (pos == __atomic_load_n(&r->wr, __ATOMIC_ACQUIRE)) return 0;
    *e = r->events[pos % W_RING];
    __atomic_store_n(&r->rd, pos + 1, __ATOMIC_RELEASE);
    return 1;
}
/* Capture consecutive boundaries in sparse bursts. Slow landings are independent. */
static inline int w_trace(uint64_t f) { return (f & 1023) == 512; }
static inline void w_end(WDiag* d, unsigned op, uint64_t start, uint64_t size) {
    if (!start) return;
    uint64_t end = d->now(), f = W_LOAD(d->frame);
    WRow* r = w_row(d);
    w_add(r, op, end - start);
    if ((op >= W_LAND && op <= W_READ) ? end - start >= 1000000 :
        /* Keep full per-class aggregates, but trace only CV dispatch.
           #57a's high-rate lock SVCs exhausted the burst rings. */
        (op >= W_POST && w_trace(f) && (op < W_SVC || op == W_SVC+0x1c || op == W_SVC+0x1d)))
        w_publish(d, r, (WEvent){.id=W_LOAD(r->id), .op=op, .start=start, .end=end,
                                  .size=size, .frame=f, .jobs=W_LOAD(d->jobs)});
}
/* No live producer at pool lifetime boundaries. Preserve unread records, which
   already contain their own identity. Discard partial statistics on reuse. */
static inline void w_reset(WDiag* d, unsigned ix, uint64_t id) {
    if (!w_on(d) || ix >= W_HOST) return;
    WRow* r = &d->rows[ix];
    if (r->pending.gen) W_INC(d->incomplete);
    if (r->landing.gen) W_INC(d->incomplete);
    if (__atomic_load_n(&d->p2, __ATOMIC_ACQUIRE)) W_INC(r->life);
    r->last_cv = 0;
    r->landing = (WEvent){0};
    r->pending = (WEvent){0};
    __atomic_store_n(&r->id, 0, __ATOMIC_RELEASE);
    for (unsigned j = 0; j < W_COUNT; ++j) {
        W_TAKE(r->count[j]);
        W_TAKE(r->ns[j]);
    }
    for (unsigned j = 0; j < 4; ++j) W_TAKE(r->fast[j]);
    __atomic_store_n(&r->id, id, __ATOMIC_RELEASE);
}
#endif
