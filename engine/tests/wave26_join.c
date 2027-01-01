/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2027 the NXAevora contributors */

/* Synthetic host model only. No profiler hooks or game data. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#endif
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)

#include "../src/nx/w26.h"
#include "../src/nx/w26_host.h"

static void emit(W26Capture* c, unsigned a, unsigned wave, unsigned kind, W26Tick time) {
    CHECK(!c->stopped);
    CHECK(w26_push(&c->rings[a], (W26Event){time, c->epoch, c->frame, c->object, c->life[a],
                                     a, c->core[a], wave, kind, false}));
}

static W26Capture fixture(unsigned route) {
    W26Capture c = {.epoch = 7, .frame = 64, .object = 3, .life = {1, 2, 3, 4, 5, 6, 7},
                 .core = {0, 1, 2, 1, 2, 0, 3}, .route = route, .calibrated = true};
    emit(&c, route, 0, W26_LAUNCH, 1);
    for (unsigned wave = 1; wave <= W26_WAVES; ++wave) {
        const W26Tick base = (wave - 1) * 100;
        emit(&c, W26_LEAD, wave, W26_RELEASE_A, base + 10);
        emit(&c, W26_LEAD, wave, W26_RELEASE_B, base + 20);
        emit(&c, W26_CHILD_A, wave, W26_START, base + 15);
        emit(&c, W26_CHILD_B, wave, W26_START, base + 25);
        emit(&c, W26_LEAD, wave, W26_START, base + 30);
        emit(&c, W26_LEAD, wave, W26_DONE, base + 60);
        emit(&c, W26_CHILD_A, wave, W26_DONE, base + (wave == 1 ? 90 : 40));
        emit(&c, W26_CHILD_B, wave, W26_DONE, base + (wave == 1 ? 80 : 50));
        emit(&c, W26_LEAD, wave, wave == 1 ? W26_BLOCK : W26_FAST, base + 65);
        emit(&c, W26_LEAD, wave, W26_JOIN, base + (wave == 1 ? 95 : 70));
    }
    emit(&c, W26_LEAD, 0, W26_PUBLISH, 180);
    emit(&c, W26_LEAD, 0, W26_ARRIVE, 190);
    emit(&c, W26_FENCE, 0, W26_READY, 120);
    emit(&c, W26_LEAD, 0, W26_POST, 200);
    emit(&c, W26_LEAD, 0, W26_RETIRE, 220);
    if (route != W26_MAIN_ACTOR) {
        emit(&c, route, 0, W26_READY, 172);
        emit(&c, route, 0, W26_CONTINUE_JOB, 190);
    }
    emit(&c, W26_MAIN_ACTOR, 0, W26_READY, 185);
    emit(&c, W26_MAIN_ACTOR, 0, W26_CONSUME, 210);
    c.stopped = true;
    return c;
}

static void test_ring(void) {
    W26Ring r = {0};
    W26Event e;
    CHECK(!w26_pop(&r, &e));
    for (unsigned i = 1; i <= W26_CAP; ++i) CHECK(w26_push(&r, (W26Event){.time = i}));
    for (unsigned i = 1; i <= 5; ++i) CHECK(w26_pop(&r, &e) && e.time == i);
    for (unsigned i = 1; i <= 5; ++i) CHECK(w26_push(&r, (W26Event){.time = W26_CAP + i}));
    CHECK(!w26_push(&r, (W26Event){0}) && r.lost);
    for (unsigned i = 6; i <= W26_CAP + 5; ++i) CHECK(w26_pop(&r, &e) && e.time == i);
    CHECK(!w26_pop(&r, &e) && !w26_push(&r, (W26Event){0}));
    r = (W26Ring){0};
    CHECK(w26_push(&r, (W26Event){.epoch = 2}) && w26_pop(&r, &e) && e.epoch == 2);
}

static void test_replay(void) {
    const W26Cuts none = {0};
    W26Result r;
    for (unsigned route = W26_JOB_A; route <= W26_MAIN_ACTOR; ++route) {
        W26Capture c = fixture(route);
        CHECK(w26_replay(&c, &none, &r) && !r.post_gain && !r.consume_gain);
        CHECK(r.wave[0].last == 90 && r.wave[0].runner == 80 && r.wave[0].winners == 2);
        CHECK(r.wave[1].last == 160 && r.wave[1].runner == 150 && r.wave[1].winners == 1);
        W26Cuts single = {.cut = {{0, 40, 0}}};
        CHECK(w26_replay(&c, &single, &r) && r.post_gain == 10);
        CHECK(r.consume_gain == (route == W26_MAIN_ACTOR ? 0u : 5u));
        W26Cuts shared = {.cut = {{0, 40, 30}, {25, 0, 0}}};
        CHECK(w26_replay(&c, &shared, &r));
        CHECK(r.wave[0].gain == 25 && r.wave[1].gain == 15 && r.post_gain == 40 && r.retire_gain == 40);
        CHECK(r.consume_gain == (route == W26_MAIN_ACTOR ? 0u : 5u));
        c.rings[W26_FENCE].slots[0].time = 187;
        CHECK(w26_replay(&c, &shared, &r) && r.post_gain == 3 && r.retire_gain == 3 && r.publish_gain == 40);
        c.rings[W26_FENCE].slots[0].time = 195;
        CHECK(w26_replay(&c, &shared, &r) && !r.post_gain && !r.retire_gain && r.publish_gain == 40);
        CHECK(r.consume_gain == (route == W26_MAIN_ACTOR ? 0u : 5u));
        shared.cut[1][W26_LEAD] = UINT64_MAX;
        CHECK(!w26_replay(&c, &shared, &r));
    }
    W26Capture c = fixture(W26_JOB_B);
    c.rings[W26_CHILD_B].slots[1].time = 93;
    CHECK(w26_replay(&c, &none, &r) && r.wave[0].winners == 4 && r.wave[0].runner == 90);
    c.rings[W26_CHILD_B].slots[1].time = 90;
    W26Cuts tied = {.cut = {{0, 10, 0}}};
    CHECK(w26_replay(&c, &tied, &r) && !r.post_gain && r.wave[0].winners == 6 && r.wave[0].runner == 90);
    tied.cut[0][W26_CHILD_B] = 6;
    CHECK(w26_replay(&c, &tied, &r) && r.post_gain == 6 && r.consume_gain == 5);
    c.rings[W26_MAIN_ACTOR].slots[0].time = 100;
    tied.cut[0][W26_CHILD_B] = 10;
    CHECK(w26_replay(&c, &tied, &r) && r.post_gain == 10 && r.consume_gain == 8);
}

static void test_reject(void) {
    const W26Capture base = fixture(W26_JOB_A);
    W26Capture c;
    W26Graph g;
    for (unsigned a = 0; a < W26_ACTORS; ++a) {
        for (unsigned i = 0; i < base.rings[a].count; ++i) {
            c = base;
            W26Ring* r = &c.rings[a];
            for (unsigned j = i + 1; j < r->count; ++j) r->slots[j - 1] = r->slots[j];
            --r->count;
            CHECK(!w26_decode(&c, &g));
        }
    }
#define REJECT(change) do { c = base; change; CHECK(!w26_decode(&c, &g)); } while (0)
    REJECT(c.epoch = 0);
    REJECT(c.frame = 0);
    REJECT(c.object = 0);
    REJECT(c.life[W26_LEAD] = 0);
    REJECT(c.rings[W26_CHILD_B].slots[0].life = 0);
    REJECT(c.rings[W26_CHILD_B].slots[2].time = c.rings[W26_CHILD_B].slots[1].time);
    REJECT(c.rings[W26_CHILD_B].slots[2].time = c.rings[W26_CHILD_B].slots[1].time - 1);
    REJECT(c.rings[W26_MAIN_ACTOR].slots[0].time = 1);
    REJECT(c.stopped = false);
    REJECT(c.calibrated = false);
    REJECT(c.rings[W26_JOB_B].lost = true);
    REJECT(c.route = W26_JOB_B);
    REJECT(c.life[W26_CHILD_A]++);
    REJECT(c.rings[W26_CHILD_A].slots[1].life++);
    REJECT(c.rings[W26_CHILD_A].slots[1].actor = W26_CHILD_B);
    REJECT(c.rings[W26_CHILD_A].slots[1].core++);
    REJECT(c.rings[W26_CHILD_A].slots[1].frame++);
    REJECT(c.rings[W26_CHILD_A].slots[1].epoch++);
    REJECT(c.rings[W26_CHILD_A].slots[1].object++);
    REJECT(c.rings[W26_CHILD_A].slots[1].wave = 2);
    REJECT(c.rings[W26_CHILD_A].slots[1].wave = W26_WAVES + 1);
    REJECT(c.rings[W26_CHILD_A].slots[1].kind = W26_KINDS);
    REJECT(c.rings[W26_CHILD_A].slots[1].uncertain = true);
    REJECT(c.rings[W26_CHILD_A].slots[0].time = 9);
    REJECT(c.rings[W26_CHILD_A].slots[1].time = 96);
    REJECT(c.rings[W26_CHILD_A].slots[3].time = 165);
    REJECT(c.rings[W26_LEAD].slots[4].kind = W26_FAST);
    REJECT(c.rings[W26_LEAD].slots[10].kind = W26_BLOCK);
    REJECT(c.rings[W26_JOB_A].slots[2].time = 179);
    REJECT(c.rings[W26_MAIN_ACTOR].slots[1].time = 189);
    REJECT(c.rings[W26_LEAD].slots[13].time = 179);
    REJECT(c.rings[W26_LEAD].slots[14].time = 220);
    REJECT(c.rings[W26_LEAD].slots[15].time = 199);
    REJECT(c.rings[W26_FENCE].slots[0].time = 200);
    REJECT(c.rings[W26_LEAD].slots[15].kind = W26_POST);
    REJECT(c.rings[W26_LEAD].slots[14].kind = W26_RETIRE);
    W26Event extra = base.rings[W26_CHILD_A].slots[3];
    extra.time++;
    REJECT(CHECK(w26_push(&c.rings[W26_CHILD_A], extra)));
    extra.kind = W26_READY;
    REJECT(CHECK(w26_push(&c.rings[W26_CHILD_A], extra)));
#undef REJECT
}

static void setting(const char* key, const char* value) {
#ifdef _WIN32
    CHECK(!_putenv_s(key, value ? value : ""));
#else
    CHECK(!(value ? setenv(key, value, 1) : unsetenv(key)));
#endif
}

static void test_mode(void) {
    const char* mode = "SNX_ARCEUS_W26_JOIN";
    const char* conflicts[] = {
        "SNX_ARCEUS_PROFILE", "SNX_ARCEUS_W23_DIAG", "SNX_ARCEUS_W23_GATES_ONLY",
        "SNX_ARCEUS_W24_CV", "SNX_ARCEUS_ASAGIRI_W24_DIAG", "ASAGIRI_W24_DIAG",
        "SNX_ARCEUS_W25_CV", "SNX_ARCEUS_W25_JOIN", "SNX_ARCEUS_W25_COUNT", "SNX_ARCEUS_W25_SPARSE"
    };
    setting(mode, NULL);
    CHECK(!w26_requested() && w26_flag("") < 0);
    setting(mode, "0");
    CHECK(!w26_requested());
    setting(mode, "01");
    CHECK(w26_requested() < 0);
    setting(mode, "1");
    for (unsigned i = 0; i < sizeof conflicts / sizeof *conflicts; ++i) setting(conflicts[i], NULL);
    setting("SNX_ARCEUS_ASAGIRI_PROFILE", NULL);
    setting("SNX_ARCEUS_PERF_TIMES", NULL);
    CHECK(w26_requested() < 0);
    setting("SNX_ARCEUS_ASAGIRI_PROFILE", "1");
    CHECK(w26_requested() < 0);
    setting("SNX_ARCEUS_PERF_TIMES", "1");
    CHECK(w26_requested() == 1);
    for (unsigned i = 0; i < sizeof conflicts / sizeof *conflicts; ++i) {
        setting(conflicts[i], "1");
        CHECK(w26_requested() < 0);
        setting(conflicts[i], "bad");
        CHECK(w26_requested() < 0);
        setting(conflicts[i], "0");
        CHECK(w26_requested() == 1);
    }
    setting("SNX_ARCEUS_ASAGIRI_PROFILE", "true");
    CHECK(w26_requested() < 0);
    setting(mode, NULL);
}

typedef struct {
    W26Bank* bank;
    const W26Binding* binding;
    const W26Capture* source;
    unsigned actor;
} Writer;

static void mark(const Writer* p, unsigned wave, unsigned kind, uint64_t ns) {
    const W26Binding* b = p->binding;
    unsigned a = p->actor;
    W26Lane* lane = &p->bank->lanes[a];
    W26Event event = {ns + a * 1000, b->epoch, b->frame, b->object, b->owners[a].life,
                      a, b->owners[a].core, wave, kind, false};
    W26Mark m = {event, b->owners[a].owner, b->task, w26_token(b, a, wave, kind), lane->count + 1u};
    CHECK(w26_record(lane, m));
}

static void* write_lane(void* arg) {
    Writer* p = arg;
    unsigned a = p->actor;
    W26Lane* lane = &p->bank->lanes[a];
    lane->start = (W26Anchor){9, 10 + a * 1000, 11};
    if (a == p->binding->route) mark(p, 0, W26_TASK_BEGIN, 50);
    if (a == W26_LEAD) mark(p, 0, W26_DEQUEUE, 200);
    if ((a == W26_JOB_A || a == W26_JOB_B) && a != p->binding->route)
        mark(p, 0, W26_EXCLUDED, 23000 + 20 * a);
    W26Ring r = p->source->rings[a];
    W26Event e;
    while (w26_pop(&r, &e)) {
        uint64_t t = e.time * 100;
        if (e.kind == W26_CONTINUE_JOB) t += 10;
        if (a == W26_FENCE) t += 50;
        bool child_done = (a == W26_CHILD_A || a == W26_CHILD_B) && e.kind == W26_DONE;
        if (child_done) mark(p, e.wave, W26_EXHAUST, t - 20);
        if (a == W26_MAIN_ACTOR && a == p->binding->route && e.kind == W26_CONSUME)
            mark(p, 0, W26_TASK_END, 19400);
        mark(p, e.wave, e.kind, t);
        if (child_done) mark(p, e.wave, W26_SIGNAL, t + 20);
        if (e.kind == W26_BLOCK) {
            mark(p, e.wave, W26_REWAIT, 8040);
            mark(p, e.wave, W26_REWAIT, 8080);
            mark(p, e.wave, W26_WAIT_OK, 9100);
        }
        if (e.kind == W26_CONTINUE_JOB) mark(p, 0, W26_TASK_END, 19400);
    }
    w26_seal(lane, (W26Anchor){23999, 24000 + a * 1000, 24001});
    return NULL;
}

static void prepare(W26Bank* bank, W26Binding* b, unsigned route) {
    W26Capture c = fixture(route);
    *b = (W26Binding){.epoch = c.epoch, .frame = c.frame, .object = c.object, .task = 11,
                      .launch = 12, .release = {{13,14},{15,16}}, .fence = 17, .route = route};
    Writer writers[W26_ACTORS];
#ifndef _WIN32
    pthread_t threads[W26_ACTORS];
#endif
    for (unsigned a = 0; a < W26_ACTORS; ++a)
        b->owners[a] = (W26Owner){101 + a, c.life[a], c.core[a]};
    for (unsigned a = 0; a < W26_ACTORS; ++a) {
        writers[a] = (Writer){bank, b, &c, a};
#ifndef _WIN32
        CHECK(!pthread_create(&threads[a], NULL, write_lane, &writers[a]));
#else
        write_lane(&writers[a]);
#endif
    }
#ifndef _WIN32
    for (unsigned a = 0; a < W26_ACTORS; ++a) CHECK(!pthread_join(threads[a], NULL));
#endif
}

static void test_collector(void) {
    W26Totals totals = {0};
    W26Capture capture;
    W26Reason reason;
    W26Bank original = {0};
    W26Binding binding;
    for (unsigned route = W26_JOB_A; route <= W26_MAIN_ACTOR; ++route) {
        original = (W26Bank){0};
        prepare(&original, &binding, route);
        W26Bank bank = original;
        CHECK(!w26_record(&bank.lanes[0], (W26Mark){0}));
        CHECK(w26_drain(&bank, &binding, &totals, &reason, &capture) && reason == W26_OK);
        CHECK(!w26_drain(&bank, &binding, &totals, &reason, &capture));
        const W26Cuts cuts = {.cut = {{0, 4000, 3000}, {2500, 0, 0}}};
        W26Result r;
        CHECK(w26_replay(&capture, &cuts, &r) && r.publish_gain == 4000 && r.retire_gain == 4000);
        CHECK(r.consume_gain == (route == W26_MAIN_ACTOR ? 0u : 510u));
    }
    CHECK(totals.drained == 3 && totals.by_reason[W26_OK] == 3);
    W26Bank bank = original;
    W26Binding b;
    bank.lanes[W26_CHILD_A].sealed = false;
    CHECK(!w26_drain(&bank, &binding, &totals, &reason, &capture) && totals.drained == 3);
#define BAD(want, change) do { \
    bank = original; b = binding; change; \
    CHECK(w26_drain(&bank, &b, &totals, &reason, &capture)); \
    CHECK(reason == (want) && !capture.epoch); \
} while (0)
    BAD(W26_IDENTITY, b.owners[1].owner = b.owners[0].owner);
    BAD(W26_IDENTITY, b.owners[2].life = 0);
    BAD(W26_IDENTITY, b.release[1][0] = b.release[0][0]);
    BAD(W26_IDENTITY, bank.lanes[1].marks[1].owner++);
    BAD(W26_IDENTITY, bank.lanes[1].marks[1].event.core++);
    BAD(W26_LINEAGE, bank.lanes[1].marks[0].token++);
    BAD(W26_LINEAGE, bank.lanes[1].marks[0].task++);
    BAD(W26_LINEAGE, bank.lanes[W26_JOB_A].count = 0);
    BAD(W26_LINEAGE, bank.lanes[W26_CHILD_A].count--);
    BAD(W26_INCOMPLETE, bank.lanes[W26_LEAD].count--);
    BAD(W26_CLOCK, bank.lanes[1].start.local = 0);
    BAD(W26_CLOCK, bank.lanes[1].end.after = UINT64_MAX);
    BAD(W26_AMBIGUOUS, bank.lanes[1].marks[2].event.uncertain = true);
    BAD(W26_AMBIGUOUS, bank.lanes[1].end.after += 500);
    BAD(W26_ORDER, bank.lanes[1].marks[2].event.time = bank.lanes[1].marks[1].event.time);
    BAD(W26_LOSS, bank.lanes[1].marks[2].seq++);
    BAD(W26_LOSS, bank.lanes[2].lost = true);
    BAD(W26_BARRIER, bank.lanes[0].marks[8].event.kind = W26_REWAIT);
#undef BAD
    uint64_t sum = 0;
    for (unsigned i = 0; i < W26_REASONS; ++i) {
        CHECK(totals.by_reason[i] != 0);
        sum += totals.by_reason[i];
    }
    CHECK(sum == totals.drained);
    W26Lane lane = {0};
    for (unsigned i = 1; i <= W26_DEPTH; ++i) CHECK(w26_record(&lane, (W26Mark){.seq = i}));
    CHECK(!w26_record(&lane, (W26Mark){.seq = W26_DEPTH + 1}) && lane.lost);
    lane = (W26Lane){0};
    CHECK(!w26_record(&lane, (W26Mark){.seq = 2}) && lane.lost);
    CHECK(!w26_record(&lane, (W26Mark){.seq = 1}));
}

static uint64_t tick;
static uint64_t host_now(void) { return ++tick; }
static uint64_t bad_now(void) { return --tick; }

static void test_host(void) {
    static WDiag d;
    static W26Host h;
    W26HostLane* lane = &h.lanes[PROF_JOB2];
    WEvent e;
    d.now = host_now;
    CHECK(!w26_bracket(NULL));
    CHECK((h.resolution = w26_bracket(d.now)) == 1);
    CHECK(!w26_bracket(bad_now));
    d.frame = 128;
    WRow* r = &d.rows[7];
    r->id = 11;
#define EDGE(k, n, a, b, v) w26_host_edge(&h, &d, 7, PROF_JOB2, 11, 2, 99, k, n, a, b, v)
    EDGE(P2_WAIT, 8, 16, 12, 0);
    CHECK(w26_host_pop(lane, &e) && e.op == W26_HOST_EVENT && e.flags == P2_WAIT && e.jobs == 1 &&
          e.id == 11 && e.gen == 1 && e.key == 16 && e.group == 12 && e.mutex == 99);
    d.frame = 130;
    EDGE(P2_RETURN, 0, 77, 17, 0);
    CHECK(w26_host_pop(lane, &e) && e.flags == P2_RETURN && e.group == 12 && e.frame == 128 &&
          e.finish_frame == 130 && e.mutex == 77 && e.jobs == 2 && e.start == tick);
    EDGE(P2_RETURN, 0, 77, 17, 0);
    EDGE(P2_SIGNAL, 0, 16, 0, 0);
    CHECK(!w26_host_pop(lane, &e));
    EDGE(W26_HOST_POST, 80, 130, 0, 1);
    CHECK(w26_host_pop(lane, &e) && e.flags == W26_HOST_POST && e.size == 1 && e.frame == 130);
    d.frame = 129;
    EDGE(P2_SIGNAL, 79, 16, 0, 0);
    EDGE(P2_SIGNAL, 81, 16, 0, 0);
    EDGE(P2_SIGNAL, 0, 16, 0, 0);
    EDGE(P2_WAIT, 90, 0, 1, 0);
    CHECK(!w26_host_pop(lane, &e) && h.rejected[W26_H_ORDER] == 1 && h.rejected[W26_H_AMBIG] == 1 &&
          h.rejected[W26_H_CLOCK] == 1 && h.rejected[W26_H_GAP] == 1);
    EDGE(P2_SIGNAL, 100, 16, 28, 2);
    CHECK(w26_host_pop(lane, &e) && e.flags == P2_SIGNAL && e.size == 2 && e.group == 28 && e.jobs == 4);
    r->id = 0;
    EDGE(P2_SIGNAL, 110, 16, 0, 0);
    CHECK(h.rejected[W26_H_ID] == 1 && !w26_host_pop(lane, &e));
    r->id = 11;
    EDGE(P2_WAIT, 120, 16, 30, 0);
    ++r->life;
    EDGE(P2_RETURN, 0, 77, 17, 0);
    EDGE(P2_SIGNAL, 150, 16, 0, 0);
    CHECK(w26_host_pop(lane, &e) && e.gen == 1 && w26_host_pop(lane, &e) && e.gen == 2 && e.jobs == 1 && !w26_host_pop(lane, &e));
    lane->wr = lane->rd + W26_HOST_CAP;
    EDGE(P2_SIGNAL, 160, 16, 0, 0);
    CHECK(d.overflow == 1 && h.track[7].sequence == 2);
#undef EDGE
}

static void test_host_capacity(void) {
    static WDiag d;
    static W26Host h;
    WEvent e;
    h.resolution = 1;
    d.frame = 128;
    CHECK(W26_HOST_CAP == 1024 && W26_LANES == 6 && W_RING == 256);
    for (unsigned role = 0; role < W26_LANES; ++role) {
        const unsigned ix = role + 20;
        WRow* r = &d.rows[ix];
        W26HostLane* q = &h.lanes[role];
        r->id = ix;
        q->wr = q->rd = UINT32_MAX - 513u;
        for (unsigned i = 0; i < 512; ++i) {
            w26_host_edge(&h, &d, ix, (int)role, ix, 0, 99, P2_SIGNAL, i * 5u + 10, 16, 0, 0);
            w26_publish(&h, &d, ix, (WEvent){.op=W_CV, .id=ix, .gen=i+1, .owner=777});
        }
        CHECK(q->peak == 1024 && q->wr - q->rd == 1024 && !r->wr && !r->busy);
    }
    CHECK(!d.overflow && !h.busy && !h.full);
    for (unsigned role = 0; role < W26_LANES; ++role) {
        const unsigned ix = role + 20;
        W26HostLane* q = &h.lanes[role];
        w26_host_edge(&h, &d, ix, (int)role, ix, 0, 99, P2_SIGNAL, 3000, 16, 0, 0);
        CHECK(h.full == role + 1 && d.overflow == role + 1 && !q->busy);
        for (unsigned i = 1; i <= 512; ++i) {
            CHECK(w26_host_pop(q, &e) && e.op == W26_HOST_EVENT && e.owner == ix && e.jobs == i &&
                  e.requested_core == role && e.id == ix);
            CHECK(w26_host_pop(q, &e) && e.op == W_CV && e.gen == i && e.owner == 777);
        }
        CHECK(!w26_host_pop(q, &e));
        w26_host_edge(&h, &d, ix, (int)role, ix, 0, 99, P2_SIGNAL, 3010, 16, 0, 0);
        CHECK(w26_host_pop(q, &e) && e.jobs == 514 && q->peak == 1024);
    }
    W26HostLane* main = &h.lanes[PROF_MAIN];
    main->busy = 1;
    w26_publish(&h, &d, 20, (WEvent){.op=W_CV, .id=20});
    CHECK(h.full == 6 && h.busy == 1 && d.overflow == 7 && main->busy && !w26_host_pop(main, &e));
    main->busy = 0;

    /* Another live slot cannot steal the role. Once retired, retained
       records keep their original owner even if the next actor moves. */
    d.rows[55].id = 101;
    w26_host_edge(&h, &d, 55, PROF_MAIN, 101, 1, 22, P2_SIGNAL, 10, 16, 0, 0);
    CHECK(!w26_host_pop(main, &e) && h.rejected[W26_H_ID] == 1 && d.incomplete == 1);
    w26_host_edge(&h, &d, 20, PROF_MAIN, 20, 1, 22, P2_SIGNAL, 3020, 16, 0, 0);
    ++d.rows[20].life;
    d.rows[20].id = 120;
    w26_host_edge(&h, &d, 20, PROF_JOB1, 120, 1, 22, P2_SIGNAL, 3030, 16, 0, 0);
    CHECK(d.incomplete == 2 && h.rejected[W26_H_ID] == 2);
    w26_host_edge(&h, &d, 55, PROF_MAIN, 101, 1, 22, P2_SIGNAL, 3040, 16, 0, 0);
    CHECK(w26_host_pop(main, &e) && e.owner == 20 && e.id == 20 && e.gen == 1);
    CHECK(w26_host_pop(main, &e) && e.owner == 55 && e.id == 101 && e.gen == 1);
    for (unsigned i = 0; i <= W_RING; ++i)
        w26_publish(&h, &d, 20, (WEvent){.op=W_CV, .id=120, .gen=i+1});
    CHECK(h.cold_peak[20] == W_RING && h.full == 7 && h.busy == 1 && d.overflow == 8);
    CHECK(!w26_host_pop(main, &e));
    for (unsigned i = 1; i <= W_RING; ++i)
        CHECK(w_pop(&d.rows[20], &e) && e.gen == i && e.id == 120);
}

#ifndef _WIN32
static WDiag stream_diag;
static W26Host stream_host;
static void* host_writer(void* arg) {
    W26HostLane* q = arg;
    for (unsigned i = 0; i < 8192; ++i) {
        /* Test backpressure only. The producer under test never waits. */
        while (i - __atomic_load_n(&q->rd, __ATOMIC_ACQUIRE) >= 900) {}
        w26_host_edge(&stream_host, &stream_diag, 39, PROF_RW1, 91, 1, 12, P2_SIGNAL, 4u*i+4, 16, 0, 1);
    }
    return NULL;
}
static void test_host_concurrent(void) {
    pthread_t actor;
    W26HostLane* q = &stream_host.lanes[PROF_RW1];
    stream_host.resolution = 1;
    stream_diag.frame = 128;
    stream_diag.rows[39].id = 91;
    CHECK(!pthread_create(&actor, NULL, host_writer, q));
    for (unsigned i = 1; i <= 8192; ++i) {
        WEvent e;
        while (!w26_host_pop(q, &e)) {}
        CHECK(e.id == 91 && e.owner == 39 && e.jobs == i && e.start == 4u*i);
    }
    CHECK(!pthread_join(actor, NULL) && !stream_diag.overflow && q->peak && q->peak <= 900);
}
#endif

int main(void) {
    test_host();
    test_host_capacity();
#ifndef _WIN32
    test_host_concurrent();
#endif
    test_mode();
    test_ring();
    test_replay();
    test_reject();
    test_collector();
    return 0;
}
