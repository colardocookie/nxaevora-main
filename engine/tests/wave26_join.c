/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */

/* Synthetic host model only. No profiler hooks or game data. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum { LEAD, CHILD_A, CHILD_B, WORKERS, JOB_A = WORKERS, JOB_B, MAIN_ACTOR, FENCE, ACTORS };
enum { LAUNCH, RELEASE_A, RELEASE_B, START, DONE, FAST, BLOCK, JOIN, PUBLISH, ARRIVE, POST, RETIRE,
       READY, CONTINUE_JOB, CONSUME, KINDS };
enum { CAP = 16, WAVES = 2 };

typedef uint64_t Tick;
typedef struct {
    Tick time;
    uint64_t epoch, frame, object, life;
    unsigned actor, core, wave, kind;
    bool uncertain;
} Event;

/* Single owner. Quiescent reader only. Loss poisons the capture even after drain. */
typedef struct {
    Event slots[CAP];
    unsigned first, count;
    bool lost;
} Ring;

static bool push(Ring* r, Event e) {
    if (r->lost || r->count == CAP) {
        r->lost = true;
        return false;
    }
    r->slots[(r->first + r->count) % CAP] = e;
    ++r->count;
    return true;
}

static bool pop(Ring* r, Event* e) {
    if (!r->count) return false;
    *e = r->slots[r->first];
    r->first = (r->first + 1) % CAP;
    --r->count;
    return true;
}

typedef struct {
    Ring rings[ACTORS];
    uint64_t epoch, frame, object, life[ACTORS];
    unsigned core[ACTORS], route;
    bool calibrated, stopped;
} Capture;

typedef struct {
    Tick release[WORKERS], start[WORKERS], done[WORKERS], decision, join;
    bool fast;
} Wave;

typedef struct {
    Wave wave[WAVES];
    Tick launch, publish, arrive, fence_ready, post, retire, job_ready, job, main_ready, consume;
} Graph;

/* Validate the entire epoch before exposing a graph. No timestamp sorting or gap repair. */
static bool decode(const Capture* c, Graph* out) {
    Tick seen[WAVES + 1][ACTORS][KINDS] = {0};
    if (!c->stopped || !c->calibrated || !c->epoch || !c->frame || !c->object ||
        (c->route != JOB_A && c->route != JOB_B && c->route != MAIN_ACTOR)) return false;
    unsigned count = 0;
    for (unsigned a = 0; a < ACTORS; ++a) {
        Ring r = c->rings[a];
        if (r.lost || r.count > CAP || r.first >= CAP) return false;
        Tick last = 0;
        Event e;
        while (pop(&r, &e)) {
            if (e.uncertain || e.epoch != c->epoch || e.frame != c->frame || e.object != c->object ||
                e.actor != a || !e.life || e.life != c->life[a] || e.core != c->core[a] ||
                e.time <= last || e.wave > WAVES || e.kind >= KINDS || seen[e.wave][a][e.kind]) return false;
            seen[e.wave][a][e.kind] = last = e.time;
            ++count;
        }
    }
    Graph g = {0};
    g.launch = seen[0][c->route][LAUNCH];
    if (!g.launch) return false;
    Tick prev = g.launch;
    for (unsigned i = 0; i < WAVES; ++i) {
        Wave* w = &g.wave[i];
        Tick (*rows)[KINDS] = seen[i + 1];
        Tick* lead = rows[LEAD];
        w->release[LEAD] = prev;
        w->release[CHILD_A] = lead[RELEASE_A];
        w->release[CHILD_B] = lead[RELEASE_B];
        if (!(prev < lead[RELEASE_A] && lead[RELEASE_A] < lead[RELEASE_B] &&
              lead[RELEASE_B] < lead[START])) return false;
        Tick last_child = 0;
        for (unsigned j = 0; j < WORKERS; ++j) {
            w->start[j] = rows[j][START];
            w->done[j] = rows[j][DONE];
            if (!(w->release[j] < w->start[j] && w->start[j] < w->done[j])) return false;
            if (j && w->done[j] > last_child) last_child = w->done[j];
        }
        w->fast = lead[FAST] != 0;
        w->decision = w->fast ? lead[FAST] : lead[BLOCK];
        w->join = lead[JOIN];
        if (w->fast == (lead[BLOCK] != 0) || w->decision <= lead[DONE] ||
            last_child == w->decision || w->fast != (last_child < w->decision) ||
            w->join <= w->decision || w->join <= last_child) return false;
        prev = w->join;
    }
    g.publish = seen[0][LEAD][PUBLISH];
    g.arrive = seen[0][LEAD][ARRIVE];
    g.fence_ready = seen[0][FENCE][READY];
    g.post = seen[0][LEAD][POST];
    g.retire = seen[0][LEAD][RETIRE];
    g.main_ready = seen[0][MAIN_ACTOR][READY];
    g.consume = seen[0][MAIN_ACTOR][CONSUME];
    if (!(prev < g.publish && g.publish < g.arrive && g.arrive < g.post && g.post < g.retire &&
          g.fence_ready && g.fence_ready < g.post &&
          g.main_ready && g.consume > g.main_ready)) return false;
    const bool via_job = c->route != MAIN_ACTOR;
    if (via_job) {
        g.job_ready = seen[0][c->route][READY];
        g.job = seen[0][c->route][CONTINUE_JOB];
        if (!(g.job_ready > g.launch && g.job > g.job_ready && g.job > g.publish)) return false;
    } else if (g.main_ready <= g.launch) return false;
    if (g.consume <= (via_job ? g.job : g.publish)) return false;
    /* Every required field consumed exactly once. Reject extras, including spurious routes. */
    if (count != WAVES * (2 + 2 * WORKERS + 2) + 8 + (via_job ? 2u : 0u)) return false;
    *out = g;
    return true;
}

typedef struct {
    Tick last, runner, gain;
    unsigned winners;
} Order;
typedef struct {
    Order wave[WAVES];
    Tick publish_gain, post_gain, consume_gain;
} Result;
typedef struct { Tick cut[WAVES][WORKERS]; } Cuts;

static Tick later(Tick a, Tick b) { return a > b ? a : b; }

/* Hold launch offsets, downstream overhead and external readiness fixed.
   This models fixed work assignments, not redistribution of dynamic claims. */
static bool replay(const Capture* c, const Cuts* cuts, Result* out) {
    Graph g;
    if (!decode(c, &g)) return false;
    Result r = {0};
    for (unsigned i = 0; i < WAVES; ++i) {
        const Wave* w = &g.wave[i];
        Order* o = &r.wave[i];
        Tick before = w->decision;
        Tick after = 0;
        for (unsigned j = 0; j < WORKERS; ++j) {
            const Tick t = w->done[j], cut = cuts->cut[i][j];
            if (cut > t - w->start[j]) return false;
            if (t > o->last) {
                o->runner = o->last;
                o->last = t;
                o->winners = 1u << j;
            } else {
                o->runner = later(o->runner, t);
                if (t == o->last) o->winners |= 1u << j;
            }
            if (j == LEAD) after = w->decision - cut;
            before = later(before, t);
            after = later(after, t - cut);
        }
        o->gain = before - after;
        r.publish_gain += o->gain;
    }
    r.post_gain = later(g.arrive, g.fence_ready) - later(g.arrive - r.publish_gain, g.fence_ready);
    Tick gain = r.publish_gain, source = g.publish;
    if (g.job) {
        gain = later(source, g.job_ready) - later(source - gain, g.job_ready);
        source = g.job;
    }
    r.consume_gain = later(source, g.main_ready) - later(source - gain, g.main_ready);
    *out = r;
    return true;
}

static void emit(Capture* c, unsigned a, unsigned wave, unsigned kind, Tick time) {
    CHECK(!c->stopped);
    CHECK(push(&c->rings[a], (Event){time, c->epoch, c->frame, c->object, c->life[a],
                                     a, c->core[a], wave, kind, false}));
}

static Capture fixture(unsigned route) {
    Capture c = {.epoch = 7, .frame = 64, .object = 3, .life = {1, 2, 3, 4, 5, 6, 7},
                 .core = {0, 1, 2, 1, 2, 0, 3}, .route = route, .calibrated = true};
    emit(&c, route, 0, LAUNCH, 1);
    for (unsigned wave = 1; wave <= WAVES; ++wave) {
        const Tick base = (wave - 1) * 100;
        emit(&c, LEAD, wave, RELEASE_A, base + 10);
        emit(&c, LEAD, wave, RELEASE_B, base + 20);
        emit(&c, CHILD_A, wave, START, base + 15);
        emit(&c, CHILD_B, wave, START, base + 25);
        emit(&c, LEAD, wave, START, base + 30);
        emit(&c, LEAD, wave, DONE, base + 60);
        emit(&c, CHILD_A, wave, DONE, base + (wave == 1 ? 90 : 40));
        emit(&c, CHILD_B, wave, DONE, base + (wave == 1 ? 80 : 50));
        emit(&c, LEAD, wave, wave == 1 ? BLOCK : FAST, base + 65);
        emit(&c, LEAD, wave, JOIN, base + (wave == 1 ? 95 : 70));
    }
    emit(&c, LEAD, 0, PUBLISH, 180);
    emit(&c, LEAD, 0, ARRIVE, 190);
    emit(&c, FENCE, 0, READY, 120);
    emit(&c, LEAD, 0, POST, 200);
    emit(&c, LEAD, 0, RETIRE, 220);
    if (route != MAIN_ACTOR) {
        emit(&c, route, 0, READY, 172);
        emit(&c, route, 0, CONTINUE_JOB, 190);
    }
    emit(&c, MAIN_ACTOR, 0, READY, 185);
    emit(&c, MAIN_ACTOR, 0, CONSUME, 210);
    c.stopped = true;
    return c;
}

static void test_ring(void) {
    Ring r = {0};
    Event e;
    CHECK(!pop(&r, &e));
    for (unsigned i = 1; i <= CAP; ++i) CHECK(push(&r, (Event){.time = i}));
    for (unsigned i = 1; i <= 5; ++i) CHECK(pop(&r, &e) && e.time == i);
    for (unsigned i = 1; i <= 5; ++i) CHECK(push(&r, (Event){.time = CAP + i}));
    CHECK(!push(&r, (Event){0}) && r.lost);
    for (unsigned i = 6; i <= CAP + 5; ++i) CHECK(pop(&r, &e) && e.time == i);
    CHECK(!pop(&r, &e) && !push(&r, (Event){0}));
    r = (Ring){0};
    CHECK(push(&r, (Event){.epoch = 2}) && pop(&r, &e) && e.epoch == 2);
}

static void test_replay(void) {
    const Cuts none = {0};
    Result r;
    for (unsigned route = JOB_A; route <= MAIN_ACTOR; ++route) {
        Capture c = fixture(route);
        CHECK(replay(&c, &none, &r) && !r.post_gain && !r.consume_gain);
        CHECK(r.wave[0].last == 90 && r.wave[0].runner == 80 && r.wave[0].winners == 2);
        CHECK(r.wave[1].last == 160 && r.wave[1].runner == 150 && r.wave[1].winners == 1);
        Cuts single = {.cut = {{0, 40, 0}}};
        CHECK(replay(&c, &single, &r) && r.post_gain == 10);
        CHECK(r.consume_gain == (route == MAIN_ACTOR ? 0u : 5u));
        Cuts shared = {.cut = {{0, 40, 30}, {25, 0, 0}}};
        CHECK(replay(&c, &shared, &r));
        CHECK(r.wave[0].gain == 25 && r.wave[1].gain == 15 && r.post_gain == 40);
        CHECK(r.consume_gain == (route == MAIN_ACTOR ? 0u : 5u));
        c.rings[FENCE].slots[0].time = 187;
        CHECK(replay(&c, &shared, &r) && r.post_gain == 3 && r.publish_gain == 40);
        c.rings[FENCE].slots[0].time = 195;
        CHECK(replay(&c, &shared, &r) && !r.post_gain && r.publish_gain == 40);
        CHECK(r.consume_gain == (route == MAIN_ACTOR ? 0u : 5u));
        shared.cut[1][LEAD] = UINT64_MAX;
        CHECK(!replay(&c, &shared, &r));
    }
    Capture c = fixture(JOB_B);
    c.rings[CHILD_B].slots[1].time = 93;
    CHECK(replay(&c, &none, &r) && r.wave[0].winners == 4 && r.wave[0].runner == 90);
    c.rings[CHILD_B].slots[1].time = 90;
    Cuts tied = {.cut = {{0, 10, 0}}};
    CHECK(replay(&c, &tied, &r) && !r.post_gain && r.wave[0].winners == 6 && r.wave[0].runner == 90);
    tied.cut[0][CHILD_B] = 6;
    CHECK(replay(&c, &tied, &r) && r.post_gain == 6 && r.consume_gain == 5);
    c.rings[MAIN_ACTOR].slots[0].time = 100;
    tied.cut[0][CHILD_B] = 10;
    CHECK(replay(&c, &tied, &r) && r.post_gain == 10 && r.consume_gain == 8);
}

static void test_reject(void) {
    const Capture base = fixture(JOB_A);
    Capture c;
    Graph g;
    for (unsigned a = 0; a < ACTORS; ++a) {
        for (unsigned i = 0; i < base.rings[a].count; ++i) {
            c = base;
            Ring* r = &c.rings[a];
            for (unsigned j = i + 1; j < r->count; ++j) r->slots[j - 1] = r->slots[j];
            --r->count;
            CHECK(!decode(&c, &g));
        }
    }
#define REJECT(change) do { c = base; change; CHECK(!decode(&c, &g)); } while (0)
    REJECT(c.stopped = false);
    REJECT(c.calibrated = false);
    REJECT(c.rings[JOB_B].lost = true);
    REJECT(c.route = JOB_B);
    REJECT(c.life[CHILD_A]++);
    REJECT(c.rings[CHILD_A].slots[1].life++);
    REJECT(c.rings[CHILD_A].slots[1].actor = CHILD_B);
    REJECT(c.rings[CHILD_A].slots[1].core++);
    REJECT(c.rings[CHILD_A].slots[1].frame++);
    REJECT(c.rings[CHILD_A].slots[1].epoch++);
    REJECT(c.rings[CHILD_A].slots[1].object++);
    REJECT(c.rings[CHILD_A].slots[1].wave = 2);
    REJECT(c.rings[CHILD_A].slots[1].wave = WAVES + 1);
    REJECT(c.rings[CHILD_A].slots[1].kind = KINDS);
    REJECT(c.rings[CHILD_A].slots[1].uncertain = true);
    REJECT(c.rings[CHILD_A].slots[0].time = 9);
    REJECT(c.rings[CHILD_A].slots[1].time = 96);
    REJECT(c.rings[CHILD_A].slots[3].time = 165);
    REJECT(c.rings[LEAD].slots[4].kind = FAST);
    REJECT(c.rings[LEAD].slots[10].kind = BLOCK);
    REJECT(c.rings[JOB_A].slots[2].time = 179);
    REJECT(c.rings[MAIN_ACTOR].slots[1].time = 189);
    REJECT(c.rings[LEAD].slots[13].time = 179);
    REJECT(c.rings[LEAD].slots[14].time = 220);
    REJECT(c.rings[LEAD].slots[15].time = 199);
    REJECT(c.rings[FENCE].slots[0].time = 200);
    Event extra = base.rings[CHILD_A].slots[3];
    extra.time++;
    REJECT(CHECK(push(&c.rings[CHILD_A], extra)));
    extra.kind = READY;
    REJECT(CHECK(push(&c.rings[CHILD_A], extra)));
#undef REJECT
}

int main(void) {
    test_ring();
    test_replay();
    test_reject();
    return 0;
}
