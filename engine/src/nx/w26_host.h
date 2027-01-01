/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */
#ifndef SNX_W26_HOST_H
#define SNX_W26_HOST_H

#include "w23.h"
#include "thread_profile.h"
#include <stddef.h>

/* Host evidence only. Do not infer callback identity, an unobserved fast
   barrier, completion, retirement or a winner from a condition variable. */
enum { W26_HOST_EVENT = W_COUNT + 1, W26_HOST_POST = 4 };
enum { W26_H_ID, W26_H_CLOCK, W26_H_ORDER, W26_H_AMBIG, W26_H_GAP, W26_H_REASONS };

typedef struct {
    uint64_t id, life, last_ns, waiting, key, frame, sequence;
    unsigned core, lane; /* one-based authenticated role, zero until first edge */
} W26Track;

enum { W26_HOST_CAP = 1024, W26_LANES = PROF_RW_OVERFLOW };
typedef struct {
    unsigned wr, rd, busy, peak;
    unsigned slot;
    uint64_t life; /* producer only, under busy */
    WEvent events[W26_HOST_CAP];
} W26HostLane;

typedef struct {
    W26Track track[W_HOST];
    uint64_t rejected[W26_H_REASONS], resolution, full, busy;
    unsigned cold_peak[W_HOST];
    W26HostLane lanes[W26_LANES];
} W26Host;

/* VI is the sole consumer. Retain the actual slot in HOST records, never
   recover it from the current role owner. CV records keep their own owner field. */
static inline int w26_host_pop(W26HostLane* q, WEvent* e) {
    unsigned pos = W_LOAD(q->rd);
    if (pos == __atomic_load_n(&q->wr, __ATOMIC_ACQUIRE)) return 0;
    *e = q->events[pos % W26_HOST_CAP];
    __atomic_store_n(&q->rd, pos + 1, __ATOMIC_RELEASE);
    return 1;
}

/* Only the authenticated actor writes a hot lane. Other W24 landings
   stay in the original slot ring. Serialise even unexpected re-entry
   without waiting. High water is the writer's cumulative observed peak. */
static inline void w26_publish(W26Host* h, WDiag* d, unsigned ix, WEvent e) {
    WRow* r = &d->rows[ix];
    const W26Track* t = &h->track[ix];
    const unsigned lane = t->sequence && t->id == e.id && e.id == W_LOAD(r->id) &&
                          t->life == W_LOAD(r->life) ? t->lane : 0;
    W26HostLane* q = lane ? &h->lanes[lane - 1] : NULL;
    unsigned* busy = q ? &q->busy : &r->busy;
    if (__atomic_exchange_n(busy, 1, __ATOMIC_ACQUIRE)) {
        W_INC(h->busy);
        W_INC(d->overflow);
        return;
    }
    if (q && q->life && q->slot != ix && W_LOAD(d->rows[q->slot].life) == q->life) {
        /* A second live slot cannot take over a role by matching its name. */
        W_INC(h->rejected[W26_H_ID]);
        W_INC(d->incomplete);
        __atomic_store_n(busy, 0, __ATOMIC_RELEASE);
        return;
    }
    if (q) {
        q->slot = ix;
        q->life = t->life;
    }
    unsigned* wr = q ? &q->wr : &r->wr;
    unsigned* rd = q ? &q->rd : &r->rd;
    unsigned* peak = q ? &q->peak : &h->cold_peak[ix];
    const unsigned cap = q ? W26_HOST_CAP : W_RING;
    const unsigned pos = W_LOAD(*wr);
    const unsigned used = pos - __atomic_load_n(rd, __ATOMIC_ACQUIRE);
    if (used >= cap) {
        W_INC(h->full);
        W_INC(d->overflow);
    } else {
        (q ? q->events : r->events)[pos % cap] = e;
        if (used + 1 > W_LOAD(*peak)) __atomic_store_n(peak, used + 1, __ATOMIC_RELAXED);
        __atomic_store_n(wr, pos + 1, __ATOMIC_RELEASE);
    }
    __atomic_store_n(busy, 0, __ATOMIC_RELEASE);
}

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
    if (t->life != life) {
        /* A slot changing roles must not overtake its unread prior life.
           Keep the previous route until a valid new edge chooses a lane. */
        *t = (W26Track){.id = id, .life = life, .lane = t->lane};
    }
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
    const unsigned lane = (unsigned)role + 1;
    if (t->lane && t->lane != lane) {
        W26HostLane* prior = &h->lanes[t->lane - 1];
        if (t->sequence || W_LOAD(prior->wr) != __atomic_load_n(&prior->rd, __ATOMIC_ACQUIRE)) {
            W_INC(h->rejected[W26_H_ID]);
            W_INC(d->incomplete);
            return;
        }
    }
    t->lane = lane;
    t->last_ns = ns;
    if (edge == P2_WAIT) {
        t->waiting = group;
        t->key = key;
        t->core = core;
        t->frame = f;
    }
    /* The VI consumer only sees committed slots. Keep the existing W24
       overflow counter and expose sequence gaps even if a record is lost. */
    w26_publish(h, d, ix, (WEvent){.op=W26_HOST_EVENT, .owner=ix, .id=id, .gen=life, .start=ns,
              .frame=f, .finish_frame=W_LOAD(d->frame), .key=key, .group=group, .flags=edge,
              .size=value, .granted_core=core, .requested_core=(unsigned)role,
              .mutex=lr, .jobs=++t->sequence});
}
#endif
