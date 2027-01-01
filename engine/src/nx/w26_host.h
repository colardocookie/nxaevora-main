/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */
#ifndef SNX_W26_HOST_H
#define SNX_W26_HOST_H

#include "w23.h"
#include "thread_profile.h"

/* Host evidence only. Do not infer callback identity, an unobserved fast
   barrier, completion, retirement or a winner from a condition variable. */
enum { W26_HOST_EVENT = W_COUNT + 1, W26_HOST_POST = 4 };
enum { W26_H_ID, W26_H_CLOCK, W26_H_ORDER, W26_H_AMBIG, W26_H_GAP, W26_H_REASONS };

typedef struct {
    uint64_t id, life, last_ns, waiting, key, frame, sequence;
    unsigned core;
} W26Track;

typedef struct {
    W26Track track[W_HOST];
    uint64_t rejected[W26_H_REASONS], resolution;
} W26Host;

/* plat_ns is shared with PERF_TIMES. The observed bracket is a lower
   bound on uncertainty, never proof of cross-core clock agreement. */
static inline uint64_t w26_bracket(uint64_t (*now)(void)) {
    if (!now) return 0;
    uint64_t prev = now(), max_gap = 0;
    if (!prev) return 0;
    for (unsigned i = 0; i < 32; ++i) {
        uint64_t t = now();
        if (t < prev) return 0;
        if (t - prev > max_gap) max_gap = t - prev;
        prev = t;
    }
    return max_gap;
}

/* Only the actor touches its own track. Slot recycling occurs after the
   previous actor exits. A skipped enqueue always invalidates its predecessor. */
static inline void w26_host_edge(W26Host* h, WDiag* d, unsigned ix, int role, uint64_t id,
                                 unsigned core, uint64_t lr, unsigned edge, uint64_t ns,
                                 uint64_t key, uint64_t group, unsigned value) {
    const int post = edge == W26_HOST_POST;
    uint64_t f = post ? key : W_LOAD(d->frame);
    if (!post && edge != P2_RETURN && !ns && !w_cv_frame(f)) {
        if (ix < W_HOST && edge == P2_WAIT) h->track[ix].waiting = 0;
        return;
    }
    if (ix >= W_HOST || !id || W_LOAD(d->rows[ix].id) != id) {
        W_INC(h->rejected[W26_H_ID]);
        return;
    }
    WRow* r = &d->rows[ix];
    W26Track* t = &h->track[ix];
    uint64_t life = W_LOAD(r->life);
    if (!life) {
        if (t->life) {
            W_INC(h->rejected[W26_H_ID]);
            return;
        }
        life = W_INC(r->life); /* already running when diagnostics started */
    }
    if (t->life != life) *t = (W26Track){.id = id, .life = life};
    if (edge == P2_RETURN && !t->waiting) return;
    const uint64_t waiting = t->waiting;
    if (edge == P2_WAIT || edge == P2_RETURN) t->waiting = 0;
    if (role == PROF_OTHER && !post && !waiting) return;
    if (t->id != id || role < PROF_MAIN || role >= PROF_RW_OVERFLOW || core >= 4 ||
        t->sequence == UINT64_MAX) {
        W_INC(h->rejected[W26_H_ID]);
        return;
    }
    if (edge == P2_RETURN) {
        ns = d->now();
        if (t->core != core || t->key != (group & ~3ull)) {
            W_INC(h->rejected[W26_H_GAP]);
            return;
        }
        lr = key; /* saved SVC entry LR, not a guest stack walk */
        key = t->key;
        group = waiting;
        f = t->frame;
    } else if (edge == P2_WAIT) {
        if (waiting || !group || !key) {
            W_INC(h->rejected[W26_H_GAP]);
            return;
        }
    } else if (post) {
        if (!f || value < 1 || value > 3) {
            W_INC(h->rejected[W26_H_GAP]);
            return;
        }
        key = group = 0;
    } else if (edge != P2_SIGNAL || !key) {
        W_INC(h->rejected[W26_H_GAP]);
        return;
    }
    if (!ns || !h->resolution) {
        W_INC(h->rejected[W26_H_CLOCK]);
        return;
    }
    if (ns <= t->last_ns) {
        W_INC(h->rejected[W26_H_ORDER]);
        return;
    }
    if (t->last_ns && ns - t->last_ns <= h->resolution) {
        W_INC(h->rejected[W26_H_AMBIG]);
        return;
    }
    t->last_ns = ns;
    if (edge == P2_WAIT) {
        t->waiting = group;
        t->key = key;
        t->core = core;
        t->frame = f;
    }
    /* The VI consumer only sees committed slots. Keep the existing W24
       overflow counter and expose sequence gaps even if a record is lost. */
    w_publish(d, r, (WEvent){.op=W26_HOST_EVENT, .id=id, .gen=life, .start=ns,
              .frame=f, .finish_frame=W_LOAD(d->frame), .key=key, .group=group, .flags=edge,
              .size=value, .granted_core=core, .requested_core=(unsigned)role,
              .mutex=lr, .jobs=++t->sequence});
}
#endif
