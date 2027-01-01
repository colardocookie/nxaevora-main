/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */
#ifndef SNX_W25_H
#define SNX_W25_H
#include "nx/w23.h"
#include "nx/w26_host.h"
#include "nx/thread_profile.h"
#include <stdlib.h>
#include <string.h>

/* One experiment per process. Each includes the unmodified W24 CV sampler.
   W25_CV is reserved for P1 and cannot be combined with these modes. */
enum { P2_JOIN = 1, P2_COUNT, P2_SPARSE, P2_HOST };
static inline int p2_flag(const char* s) {
    if (!s) return 0;
    return (*s == '0' || *s == '1') && !s[1] ? *s - '0' : -1;
}
static inline int p2_mode(int profile) {
#define FLAG(name) p2_flag(getenv("SNX_ARCEUS_" #name))
    int j = FLAG(W25_JOIN), c = FLAG(W25_COUNT), s = FLAG(W25_SPARSE);
    if (!j && !c && !s) return 0;
    if (j < 0 || c < 0 || s < 0 || j+c+s != 1 || !profile || FLAG(ASAGIRI_PROFILE) != 1 ||
        FLAG(W23_DIAG) || FLAG(W23_GATES_ONLY) || FLAG(W24_CV) || FLAG(W25_CV) ||
        FLAG(PROFILE) || FLAG(PERF_TIMES) != 1) return -1;
#undef FLAG
    return j ? P2_JOIN : c ? P2_COUNT : P2_SPARSE;
}

enum { P2_PRESENT = 1, P2_FLUSH, P2_FINISH, P2_OTHER_POST };
static inline WEvent p2_marker(WDiag* d, uint64_t frame, uint64_t stamp, unsigned kind) {
    WEvent post = {.op=W_POST, .frame=frame, .start=d->now()};
    if (__atomic_load_n(&d->p2, __ATOMIC_ACQUIRE)) {
        WRow* r = w_row(d); /* only the running actor can retire this slot */
        post.id = W_LOAD(r->id);
        post.gen = W_LOAD(r->life);
        post.size = stamp;
        post.flags = kind;
    }
    return post;
}

/* Events are worker intervals bounded by actual kernel edges. They do not
   imply a guest barrier or assign a winner. No guest arguments are retained. */
enum { P2_SLOTS = 128, P2_LIMIT = 4096, P2_RATE = 32 };
enum { P2_NATIVE, P2_STRIPE, P2_OBJECT, P2_LOOKUP, P2_APPEND, P2_RELEASE, P2_REST, P2_PARTS };
enum { P2_OTHER, P2_CALL, P2_STATE, P2_CTRL, P2_END, P2_MAP, P2_ADDRESS, P2_FAMILIES };
typedef struct {
    uint64_t count, samples, elapsed, ns[P2_PARTS];
} P2Cost;
typedef struct {
    uint64_t frame, id, life, begin, end, epoch, first, last, key, group, calibration;
    unsigned start_edge, end_edge, selected, core, last_core, calls, nested, bad, retries;
    unsigned hit, conflict, probes, failed, detached, pooled, freed, bytes, phase;
    unsigned operations[P2_PARTS];
    P2Cost family[P2_FAMILIES];
} P2Summary;
typedef struct {
    unsigned state; /* free, filling, ready. VI is the only consumer. */
    P2Summary v;
    uint32_t sequence[P2_LIMIT];
} P2Block;
typedef struct P2 {
    int mode;
    uint64_t started, closed, lost, unknown;
    union { P2Block blocks[P2_SLOTS]; W26Host host; };
} P2;
/* JOIN-only storage uses the already exclusive, process-lifetime allocation.
   Neither WDiag nor W25 needs additional storage. */
_Static_assert(sizeof(W26Host) <= sizeof(P2Block) * P2_SLOTS, "W26 fits the W25 allocation");
typedef struct {
    P2Block* block;
    uint64_t (*now)(void);
    uint64_t begin, prev, times[P2_PARTS];
    unsigned family, depth, part;
} P2Local;
extern _Thread_local P2Local p2_local;

static inline P2* p2_active(WDiag* d) {
    return d ? __atomic_load_n(&d->p2, __ATOMIC_ACQUIRE) : NULL;
}
static inline void p2_boundary(P2* p, P2Local* t, uint64_t (*now)(void), int worker,
                               uint64_t id, uint64_t life, unsigned core, uint64_t frame,
                               unsigned edge, uint64_t stamp, uint64_t key, uint64_t group, unsigned selected) {
    if (p->mode == P2_HOST) return;
    if (t->depth) { /* Never reassign a live handler to another interval. */
        t->block->v.bad++;
        return;
    }
    if (t->block) {
        P2Block* b = t->block;
        P2Summary* v = &b->v;
        if (id != v->id || life != v->life || worker <= 0 || stamp < v->begin ||
            (v->last && v->last > stamp)) v->bad++;
        v->end = stamp;
        v->end_edge = edge;
        v->key = key;
        v->group = group;
        v->selected = selected;
        v->last_core = core;
        t->block = NULL;
        __atomic_store_n(&b->state, 2, __ATOMIC_RELEASE);
        W_INC(p->closed);
    }
    if (!w_cv_frame(frame)) return;
    if (!id || worker < 0) { W_INC(p->unknown); return; }
    if (p->mode == P2_JOIN || !worker || edge == P2_WAIT) return;
    /* Single bounded claim. Never wait under klock. Even a zero-waiter
       signal splits an interval. Its selected count is not join proof. */
    unsigned index = (unsigned)(W_INC(p->started) - 1) % P2_SLOTS;
    P2Block* b = &p->blocks[index];
    unsigned free_state = 0;
    if (!__atomic_compare_exchange_n(&b->state, &free_state, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        W_INC(p->lost);
        return;
    }
    b->v = (P2Summary){.frame=frame, .id=id, .life=life, .begin=stamp, .start_edge=edge, .core=core,
                       .phase=(unsigned)((id + (frame >> 9) + edge*7u) % P2_RATE)};
    t->block = b;
    t->now = p->mode == P2_SPARSE ? now : NULL;
    if (t->now) {
        const uint64_t a = now();
        b->v.calibration = now() - a;
    }
}

/* Only the owning worker touches a filling block. No shared counter, clock
   or lookup on the count-only dispatch path. Costs use exclusive phases. */
static inline void p2_begin(P2Local* t) {
    if (!t->block) return;
    P2Summary* v = &t->block->v;
    if (t->depth++) { v->nested++; return; }
    t->part = P2_NATIVE;
    t->family = P2_OTHER;
    t->begin = 0;
    if (t->now && (v->calls % P2_RATE) == v->phase) {
        memset(t->times, 0, sizeof t->times);
        t->prev = t->begin = t->now();
    }
}
static inline unsigned p2_phase(unsigned part) {
    P2Local* t = &p2_local;
    if (t->depth != 1) return P2_REST;
    unsigned prev = t->part;
    if (t->begin) {
        uint64_t stamp = t->now();
        t->times[prev] += stamp - t->prev;
        t->prev = stamp;
    }
    t->part = part;
    return prev;
}
static inline unsigned p2_enter(unsigned part) {
    if (p2_local.depth == 1) p2_local.block->v.operations[part]++;
    return p2_phase(part);
}
static inline P2Summary* p2_current(void) {
    return p2_local.depth == 1 ? &p2_local.block->v : NULL;
}
static inline void p2_family(unsigned family) {
    if (p2_local.depth == 1) p2_local.family = family;
}
static inline void p2_end(P2Local* t, uint64_t epoch, unsigned slot, unsigned hash,
                          unsigned hit, unsigned conflict, unsigned probes, unsigned mixed) {
    if (!t->block || !t->depth || --t->depth) return;
    P2Summary* v = &t->block->v;
    P2Cost* cost = &v->family[t->family];
    if (t->begin) {
        uint64_t end = t->now();
        t->times[t->part] += end - t->prev;
        if (!v->first) v->first = t->begin;
        v->last = end;
        cost->samples++;
        cost->elapsed += end - t->begin;
        for (unsigned i=0; i<P2_PARTS; ++i) cost->ns[i] += t->times[i];
    }
    if (!v->calls) v->epoch = epoch;
    if (!epoch || v->epoch != epoch || slot >= 1024 || hash >= 1024 || mixed >= 16 || v->calls >= P2_LIMIT) {
        v->bad++;
        return;
    }
    /* Linear probing makes the actual probe count recoverable from the
       registered index and original hash. No entry address in the trace. */
    t->block->sequence[v->calls++] = slot | hash<<10 | hit<<20 | conflict<<21 | t->family<<22 | mixed<<25;
    cost->count++;
    v->hit += hit;
    v->conflict += conflict;
    v->probes += probes;
}
#endif
