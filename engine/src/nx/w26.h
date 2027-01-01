/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */
#ifndef SNX_W26_H
#define SNX_W26_H

#include "w26_replay.h"
#include "w26_mode.h"

/* No guest site is installed by this header. The caller must independently
   verify the optimized image and resolve the task, callback and queue tokens.
   One bank per selected whole round, never reused until all owners exit. */
enum {
    W26_TASK_BEGIN = W26_KINDS, W26_TASK_END, W26_EXCLUDED, W26_DEQUEUE,
    W26_EXHAUST, W26_SIGNAL, W26_REWAIT, W26_WAIT_OK, W26_MARKS, W26_DEPTH = 48
};
typedef enum {
    W26_OK, W26_LOSS, W26_IDENTITY, W26_CLOCK, W26_AMBIGUOUS, W26_ORDER,
    W26_LINEAGE, W26_BARRIER, W26_INCOMPLETE, W26_REASONS
} W26Reason;

typedef struct {
    uint64_t before, local, after;
} W26Anchor;

typedef struct {
    W26Event event;
    uint64_t owner, task, token, seq;
} W26Mark;

typedef struct {
    W26Mark marks[W26_DEPTH];
    W26Anchor start, end;
    unsigned count;
    bool lost, sealed;
} W26Lane;

typedef struct {
    uint64_t owner, life;
    unsigned core;
} W26Owner;

typedef struct {
    W26Owner owners[W26_ACTORS];
    uint64_t epoch, frame, object, task, launch, release[W26_WAVES][2], fence;
    unsigned route;
} W26Binding;

typedef struct {
    W26Lane lanes[W26_ACTORS];
    bool drained;
} W26Bank;

typedef struct {
    uint64_t drained, by_reason[W26_REASONS];
} W26Totals;

/* Only the lane owner writes here. Skipped invalidations or sequence gaps
   poison the entire bank. A sealed lane is never reopened. */
static inline bool w26_record(W26Lane* l, W26Mark m) {
    if (l->sealed) return false;
    if (l->lost || l->count >= W26_DEPTH || m.seq != l->count + 1u) {
        l->lost = true;
        return false;
    }
    l->marks[l->count++] = m;
    return true;
}

static inline void w26_seal(W26Lane* l, W26Anchor end) {
    if (l->sealed) return;
    l->end = end;
    __atomic_store_n(&l->sealed, true, __ATOMIC_RELEASE);
}

/* Local ticks must already be monotonic nanoseconds. Both brackets use
   the same reference clock. Include the whole endpoint drift and bracket
   uncertainty. Uncalibrated TSC cycles are not a valid input. */
static inline bool w26_clock(const W26Lane* l, uint64_t* origin, uint64_t* error) {
    W26Anchor a = l->start, b = l->end;
    if (!a.before || !a.local || a.before > a.after || a.after >= b.before ||
        b.before > b.after || a.local >= b.local) return false;
    *origin = a.before + (a.after - a.before) / 2;
    uint64_t span = b.local - a.local;
    if (*origin > UINT64_MAX - span) return false;
    uint64_t projected = *origin + span;
    uint64_t lower = projected > b.before ? projected - b.before : 0;
    uint64_t upper = b.after > projected ? b.after - projected : 0;
    *error = w26_later(w26_later(lower, upper), a.after - *origin);
    return true;
}

static inline uint64_t w26_token(const W26Binding* b, unsigned a, unsigned wave, unsigned kind) {
    if (a == W26_FENCE || kind == W26_ARRIVE || kind == W26_POST) return b->fence;
    if (!wave || wave > W26_WAVES) return b->launch;
    if (kind == W26_RELEASE_A || a == W26_CHILD_A) return b->release[wave - 1][0];
    if (kind == W26_RELEASE_B || a == W26_CHILD_B) return b->release[wave - 1][1];
    return b->launch;
}

static inline bool w26_bound(const W26Binding* b) {
    if (!b->epoch || !b->frame || !b->object || !b->task || !b->launch || !b->fence ||
        (b->route != W26_MAIN_ACTOR && b->route != W26_JOB_A && b->route != W26_JOB_B)) return false;
    for (unsigned a = 0; a < W26_ACTORS; ++a) {
        if (!b->owners[a].owner || !b->owners[a].life) return false;
        for (unsigned j = 0; j < a; ++j)
            if (b->owners[a].owner == b->owners[j].owner) return false;
    }
    for (unsigned i = 0; i < 4; ++i) {
        uint64_t t = b->release[i / 2][i % 2];
        if (!t || t == b->launch) return false;
        for (unsigned j = 0; j < i; ++j)
            if (t == b->release[j / 2][j % 2]) return false;
    }
    return true;
}

typedef struct {
    uint64_t begin, end, dequeue, exhaust[2][2], signal[2][2], retry[2], success[2], blocked[2];
    bool excluded[W26_ACTORS];
} W26Evidence;

/* Validate all side evidence before exposing the normalized graph. */
static inline W26Reason w26_evidence(W26Evidence* v, const W26Binding* b, W26Event e) {
    const unsigned a = e.actor, w = e.wave, k = e.kind;
    if (!w) {
        if (a == b->route && k == W26_TASK_BEGIN && !v->begin) v->begin = e.time;
        else if (a == b->route && k == W26_TASK_END && !v->end) v->end = e.time;
        else if (a == W26_LEAD && k == W26_DEQUEUE && !v->dequeue) v->dequeue = e.time;
        else if ((a == W26_JOB_A || a == W26_JOB_B) && a != b->route &&
                 k == W26_EXCLUDED && !v->excluded[a]) v->excluded[a] = true;
        else return W26_LINEAGE;
    } else if (a == W26_CHILD_A || a == W26_CHILD_B) {
        unsigned i = a - W26_CHILD_A;
        if (k == W26_EXHAUST && !v->exhaust[w-1][i]) v->exhaust[w-1][i] = e.time;
        else if (k == W26_SIGNAL && !v->signal[w-1][i]) v->signal[w-1][i] = e.time;
        else return W26_LINEAGE;
    } else if (a == W26_LEAD && v->blocked[w-1] && !v->success[w-1]) {
        if (k == W26_REWAIT) v->retry[w-1] = e.time;
        else if (k == W26_WAIT_OK) v->success[w-1] = e.time;
        else return W26_BARRIER;
    } else return W26_LINEAGE;
    return W26_OK;
}

static inline W26Reason w26_verify(const W26Binding* b, const W26Graph* g, const W26Evidence* v) {
    if (!v->begin || v->begin >= g->launch || v->dequeue <= g->launch ||
        v->dequeue >= g->wave[0].release[W26_CHILD_A] ||
        v->end <= (g->job ? g->job : g->publish) || v->end >= g->consume) return W26_LINEAGE;
    for (unsigned a = W26_JOB_A; a <= W26_JOB_B; ++a)
        if (a != b->route && !v->excluded[a]) return W26_LINEAGE;
    for (unsigned i = 0; i < W26_WAVES; ++i) {
        const W26Wave* w = &g->wave[i];
        uint64_t last = 0;
        for (unsigned j = 0; j < 2; ++j) {
            unsigned a = W26_CHILD_A + j;
            if (!(w->start[a] < v->exhaust[i][j] && v->exhaust[i][j] < w->done[a] &&
                  w->done[a] < v->signal[i][j] && v->signal[i][j] < w->join)) return W26_LINEAGE;
            last = w26_later(last, v->signal[i][j]);
        }
        if (w->fast) {
            if (v->retry[i] || v->success[i] || last >= w->decision) return W26_BARRIER;
        } else if (v->success[i] <= w26_later(last, w->decision) || v->success[i] >= w->join ||
                   (v->retry[i] && (v->retry[i] <= w->decision || v->retry[i] >= last))) {
            return W26_BARRIER;
        }
    }
    return W26_OK;
}

/* Conservative across owners. Even unrelated overlapping brackets discard
   a round, so the rejection histogram must accompany every export. */
static inline W26Reason w26_reconcile(const W26Bank* bank, const W26Binding* b, W26Capture* out) {
    for (unsigned a = 0; a < W26_ACTORS; ++a)
        if (!__atomic_load_n(&bank->lanes[a].sealed, __ATOMIC_ACQUIRE)) return W26_INCOMPLETE;
    if (!w26_bound(b)) return W26_IDENTITY;
    W26Capture c = {.epoch = b->epoch, .frame = b->frame, .object = b->object,
                    .route = b->route, .calibrated = true, .stopped = true};
    W26Evidence v = {0};
    W26Graph g;
    uint64_t origin[W26_ACTORS], error[W26_ACTORS];
    for (unsigned a = 0; a < W26_ACTORS; ++a) {
        const W26Lane* l = &bank->lanes[a];
        if (l->lost || l->count > W26_DEPTH) return W26_LOSS;
        if (!w26_clock(l, &origin[a], &error[a])) return W26_CLOCK;
        c.life[a] = b->owners[a].life;
        c.core[a] = b->owners[a].core;
        for (unsigned i = 0; i < l->count; ++i) {
            const W26Mark* m = &l->marks[i];
            W26Event e = m->event;
            if (m->seq != i + 1u) return W26_LOSS;
            if (m->owner != b->owners[a].owner || e.actor != a || e.life != c.life[a] ||
                e.core != c.core[a] || e.epoch != c.epoch || e.frame != c.frame ||
                e.object != c.object || e.wave > W26_WAVES || e.kind >= W26_MARKS) return W26_IDENTITY;
            if (m->task != b->task || m->token != w26_token(b, a, e.wave, e.kind)) return W26_LINEAGE;
            if (e.uncertain) return W26_AMBIGUOUS;
            if (e.time <= l->start.local || e.time >= l->end.local) return W26_CLOCK;
            if (i && e.time <= l->marks[i-1].event.time) return W26_ORDER;
            e.time = origin[a] + (e.time - l->start.local);
            if (e.time <= error[a] || e.time > UINT64_MAX - error[a]) return W26_CLOCK;
            for (unsigned p = 0; p < a; ++p) {
                const W26Lane* prior = &bank->lanes[p];
                for (unsigned j = 0; j < prior->count; ++j) {
                    uint64_t t = origin[p] + (prior->marks[j].event.time - prior->start.local);
                    if (e.time - error[a] <= t + error[p] && t - error[p] <= e.time + error[a])
                        return W26_AMBIGUOUS;
                }
            }
            if (e.kind < W26_KINDS) {
                if (a == W26_LEAD && e.wave && e.kind == W26_BLOCK) v.blocked[e.wave-1] = e.time;
                if (!w26_push(&c.rings[a], e)) return W26_LOSS;
            } else {
                W26Reason reason = w26_evidence(&v, b, e);
                if (reason != W26_OK) return reason;
            }
        }
    }
    if (!w26_decode(&c, &g)) return W26_INCOMPLETE;
    W26Reason reason = w26_verify(b, &g, &v);
    if (reason == W26_OK) *out = c;
    return reason;
}

/* One reader, one drain. Each owner seals after its last mark, including
   non-participants. A refusal to drain is not a rejected completed round. */
static inline bool w26_drain(W26Bank* bank, const W26Binding* b, W26Totals* totals,
                             W26Reason* reason, W26Capture* out) {
    if (bank->drained || totals->drained == UINT64_MAX) return false;
    for (unsigned a = 0; a < W26_ACTORS; ++a)
        if (!__atomic_load_n(&bank->lanes[a].sealed, __ATOMIC_ACQUIRE)) return false;
    bank->drained = true;
    *out = (W26Capture){0};
    *reason = w26_reconcile(bank, b, out);
    ++totals->drained;
    ++totals->by_reason[*reason];
    return true;
}
#endif
