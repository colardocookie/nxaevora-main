/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */

#ifndef SNX_W26_REPLAY_H
#define SNX_W26_REPLAY_H

#include <stdbool.h>
#include <stdint.h>

/* Normalized, fixed-assignment replay. Raw observations require independent
   lineage, clock and lifetime checks before they may enter this model. */
enum { W26_LEAD, W26_CHILD_A, W26_CHILD_B, W26_WORKERS, W26_JOB_A = W26_WORKERS, W26_JOB_B, W26_MAIN_ACTOR, W26_FENCE, W26_ACTORS };
enum { W26_LAUNCH, W26_RELEASE_A, W26_RELEASE_B, W26_START, W26_DONE, W26_FAST, W26_BLOCK, W26_JOIN, W26_PUBLISH, W26_ARRIVE, W26_POST, W26_RETIRE,
       W26_READY, W26_CONTINUE_JOB, W26_CONSUME, W26_KINDS };
enum { W26_CAP = 16, W26_WAVES = 2 };

typedef uint64_t W26Tick;
typedef struct {
    W26Tick time;
    uint64_t epoch, frame, object, life;
    unsigned actor, core, wave, kind;
    bool uncertain;
} W26Event;

/* Single owner. Quiescent reader only. Loss poisons the capture even after drain. */
typedef struct {
    W26Event slots[W26_CAP];
    unsigned first, count;
    bool lost;
} W26Ring;

static inline bool w26_push(W26Ring* r, W26Event e) {
    if (r->lost || r->count == W26_CAP) {
        r->lost = true;
        return false;
    }
    r->slots[(r->first + r->count) % W26_CAP] = e;
    ++r->count;
    return true;
}

static inline bool w26_pop(W26Ring* r, W26Event* e) {
    if (!r->count) return false;
    *e = r->slots[r->first];
    r->first = (r->first + 1) % W26_CAP;
    --r->count;
    return true;
}

typedef struct {
    W26Ring rings[W26_ACTORS];
    uint64_t epoch, frame, object, life[W26_ACTORS];
    unsigned core[W26_ACTORS], route;
    bool calibrated, stopped;
} W26Capture;

typedef struct {
    W26Tick release[W26_WORKERS], start[W26_WORKERS], done[W26_WORKERS], decision, join;
    bool fast;
} W26Wave;

typedef struct {
    W26Wave wave[W26_WAVES];
    W26Tick launch, publish, arrive, fence_ready, post, retire, job_ready, job, main_ready, consume;
} W26Graph;

/* Validate the entire epoch before exposing a graph. No timestamp sorting or gap repair. */
static inline bool w26_decode(const W26Capture* c, W26Graph* out) {
    W26Tick seen[W26_WAVES + 1][W26_ACTORS][W26_KINDS] = {0};
    if (!c->stopped || !c->calibrated || !c->epoch || !c->frame || !c->object ||
        (c->route != W26_JOB_A && c->route != W26_JOB_B && c->route != W26_MAIN_ACTOR)) return false;
    unsigned count = 0;
    for (unsigned a = 0; a < W26_ACTORS; ++a) {
        W26Ring r = c->rings[a];
        if (r.lost || r.count > W26_CAP || r.first >= W26_CAP) return false;
        W26Tick last = 0;
        W26Event e;
        while (w26_pop(&r, &e)) {
            if (e.uncertain || e.epoch != c->epoch || e.frame != c->frame || e.object != c->object ||
                e.actor != a || !e.life || e.life != c->life[a] || e.core != c->core[a] ||
                e.time <= last || e.wave > W26_WAVES || e.kind >= W26_KINDS || seen[e.wave][a][e.kind]) return false;
            seen[e.wave][a][e.kind] = last = e.time;
            ++count;
        }
    }
    W26Graph g = {0};
    g.launch = seen[0][c->route][W26_LAUNCH];
    if (!g.launch) return false;
    W26Tick prev = g.launch;
    for (unsigned i = 0; i < W26_WAVES; ++i) {
        W26Wave* w = &g.wave[i];
        W26Tick (*rows)[W26_KINDS] = seen[i + 1];
        W26Tick* lead = rows[W26_LEAD];
        w->release[W26_LEAD] = prev;
        w->release[W26_CHILD_A] = lead[W26_RELEASE_A];
        w->release[W26_CHILD_B] = lead[W26_RELEASE_B];
        if (!(prev < lead[W26_RELEASE_A] && lead[W26_RELEASE_A] < lead[W26_RELEASE_B] &&
              lead[W26_RELEASE_B] < lead[W26_START])) return false;
        W26Tick last_child = 0;
        for (unsigned j = 0; j < W26_WORKERS; ++j) {
            w->start[j] = rows[j][W26_START];
            w->done[j] = rows[j][W26_DONE];
            if (!(w->release[j] < w->start[j] && w->start[j] < w->done[j])) return false;
            if (j && w->done[j] > last_child) last_child = w->done[j];
        }
        w->fast = lead[W26_FAST] != 0;
        w->decision = w->fast ? lead[W26_FAST] : lead[W26_BLOCK];
        w->join = lead[W26_JOIN];
        if (w->fast == (lead[W26_BLOCK] != 0) || w->decision <= lead[W26_DONE] ||
            last_child == w->decision || w->fast != (last_child < w->decision) ||
            w->join <= w->decision || w->join <= last_child) return false;
        prev = w->join;
    }
    g.publish = seen[0][W26_LEAD][W26_PUBLISH];
    g.arrive = seen[0][W26_LEAD][W26_ARRIVE];
    g.fence_ready = seen[0][W26_FENCE][W26_READY];
    g.post = seen[0][W26_LEAD][W26_POST];
    g.retire = seen[0][W26_LEAD][W26_RETIRE];
    g.main_ready = seen[0][W26_MAIN_ACTOR][W26_READY];
    g.consume = seen[0][W26_MAIN_ACTOR][W26_CONSUME];
    if (!(prev < g.publish && g.publish < g.arrive && g.arrive < g.post && g.post < g.retire &&
          g.fence_ready && g.fence_ready < g.post &&
          g.main_ready > g.launch && g.consume > g.main_ready)) return false;
    const bool via_job = c->route != W26_MAIN_ACTOR;
    if (via_job) {
        g.job_ready = seen[0][c->route][W26_READY];
        g.job = seen[0][c->route][W26_CONTINUE_JOB];
        if (!(g.job_ready > g.launch && g.job > g.job_ready && g.job > g.publish)) return false;
    }
    if (g.consume <= (via_job ? g.job : g.publish)) return false;
    /* Every required field consumed exactly once. Reject extras, including spurious routes. */
    if (count != W26_WAVES * (2 + 2 * W26_WORKERS + 2) + 8 + (via_job ? 2u : 0u)) return false;
    *out = g;
    return true;
}

typedef struct {
    W26Tick last, runner, gain;
    unsigned winners;
} W26Order;
typedef struct {
    W26Order wave[W26_WAVES];
    W26Tick publish_gain, post_gain, retire_gain, consume_gain;
} W26Result;
typedef struct { W26Tick cut[W26_WAVES][W26_WORKERS]; } W26Cuts;

static inline W26Tick w26_later(W26Tick a, W26Tick b) { return a > b ? a : b; }

/* Hold launch offsets, downstream overhead and external readiness fixed.
   This models fixed work assignments, not redistribution of dynamic claims. */
static inline bool w26_replay(const W26Capture* c, const W26Cuts* cuts, W26Result* out) {
    W26Graph g;
    if (!w26_decode(c, &g)) return false;
    W26Result r = {0};
    for (unsigned i = 0; i < W26_WAVES; ++i) {
        const W26Wave* w = &g.wave[i];
        W26Order* o = &r.wave[i];
        W26Tick before = w->decision;
        W26Tick after = 0;
        for (unsigned j = 0; j < W26_WORKERS; ++j) {
            const W26Tick t = w->done[j], cut = cuts->cut[i][j];
            if (cut > t - w->start[j]) return false;
            if (t > o->last) {
                o->runner = o->last;
                o->last = t;
                o->winners = 1u << j;
            } else {
                o->runner = w26_later(o->runner, t);
                if (t == o->last) o->winners |= 1u << j;
            }
            if (j == W26_LEAD) after = w->decision - cut;
            before = w26_later(before, t);
            after = w26_later(after, t - cut);
        }
        o->gain = before - after;
        r.publish_gain += o->gain;
    }
    r.post_gain = w26_later(g.arrive, g.fence_ready) - w26_later(g.arrive - r.publish_gain, g.fence_ready);
    /* Retirement has a measured post-to-retire duration. A separate external
       retirement dependency requires another model, so it cannot be folded in. */
    const W26Tick retire_at = (g.post - r.post_gain) + (g.retire - g.post);
    r.retire_gain = g.retire - retire_at;
    W26Tick gain = r.publish_gain, source = g.publish;
    if (g.job) {
        gain = w26_later(source, g.job_ready) - w26_later(source - gain, g.job_ready);
        source = g.job;
    }
    r.consume_gain = w26_later(source, g.main_ready) - w26_later(source - gain, g.main_ready);
    *out = r;
    return true;
}

#endif
