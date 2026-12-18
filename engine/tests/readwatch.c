/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The read probe's watch table (vk/readwatch.c) over a fake page backend that counts its calls: holds, stale marks,
   shared steps and the limit, blind pages, landings, unmaps, spans and the site table. */
#include "nx/gpu/vk/readwatch.h"
#include "nx/runtime/platform/log.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the host clock: only the window timer reads it */
static uint64_t g_test_now;
uint64_t plat_ns(void) { return g_test_now; }

/* the fake backend: the guest pages it has guarded now, and its call counts */
#define FAKE_MAX 40000u
static uint64_t g_fake[FAKE_MAX];
static unsigned g_fake_n;
static unsigned g_arm_calls;
static unsigned g_disarm_calls;

static int fake_has(uint64_t page) {
    for (unsigned i = 0; i < g_fake_n; i++)
        if (g_fake[i] == page) return 1;
    return 0;
}
static void fake_remove_raw(uint64_t page) {
    for (unsigned i = 0; i < g_fake_n; i++)
        if (g_fake[i] == page) {
            g_fake[i] = g_fake[--g_fake_n];
            return;
        }
}
int readwatch_arm_page(uint64_t page) {
    g_arm_calls++;
    if (!fake_has(page) && g_fake_n < FAKE_MAX) g_fake[g_fake_n++] = page;
    return 1;
}
void readwatch_disarm_page(uint64_t page) {
    g_disarm_calls++;
    fake_remove_raw(page);
}
/* the OS removes the guard of the fault page before the handler runs */
static void fake_fault(uint64_t page) { fake_remove_raw(page); }
static void fake_reset(void) {
    g_fake_n = 0;
    g_arm_calls = 0;
    g_disarm_calls = 0;
}
static void case_start(void) {
    readwatch_reset();
    fake_reset();
}

#define CAPTURE_SIZE 8192u
static char g_capture[CAPTURE_SIZE];
static size_t g_capture_len;
static void capture_reset(void) {
    g_capture[0] = 0;
    g_capture_len = 0;
}
void logf_(int level, const char* fmt, ...) {
    (void)level;
    va_list ap;
    va_start(ap, fmt);
    if (g_capture_len < CAPTURE_SIZE - 1) {
        const int n = vsnprintf(g_capture + g_capture_len, CAPTURE_SIZE - g_capture_len, fmt, ap);
        if (n > 0) {
            const size_t add = (size_t)n;
            const size_t room = CAPTURE_SIZE - 1 - g_capture_len;
            g_capture_len += add < room ? add : room;
        }
    }
    va_end(ap);
}
void fatal(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    exit(2);
}

static int failures;
static void check(int ok, const char* what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}
static ReadWatchCounts get_counts(void) {
    ReadWatchCounts c;
    readwatch_counts(&c);
    return c;
}

int main(void) {
    readwatch_start(1);
    check(g_readwatch_on == 1, "the switch is on");

    /* T1: hold, a guest read inside, then the next hold arms the same range again */
    {
        case_start();
        ReadWatchSpan s = {0x200000ull, 0x100ull};
        readwatch_hold(&s, 1);
        check(fake_has(0x200), "T1: hold arms the page");
        check(get_counts().watches_held == 1, "T1: one HELD watch");
        fake_fault(0x200);
        check(readwatch_fault(0x200010ull, 0, 0, 0x11110000ull) == RW_FAULT_DONE, "T1: read inside watch handled");
        ReadWatchCounts c = get_counts();
        check(c.r_held == 1 && c.r_stale == 0, "T1: r HELD = 1");
        check(!fake_has(0x200), "T1: the page stays open after the fault");
        const unsigned arm_before = g_arm_calls;
        readwatch_hold(&s, 1);
        c = get_counts();
        check(fake_has(0x200) && g_arm_calls == arm_before + 1, "T1: next hold arms again");
        check(c.watches_held == 1 && c.watches_stale == 0, "T1: still one watch");
    }

    /* T2: stale keeps the watch and does not change the guard */
    {
        case_start();
        ReadWatchSpan s = {0x210000ull, 0x100ull};
        readwatch_hold(&s, 1);
        readwatch_stale(&s, 1);
        ReadWatchCounts c = get_counts();
        check(c.watches_stale == 1 && c.watches_held == 0, "T2: stale keeps the watch in STALE");
        check(fake_has(0x210), "T2: stale does not change the guard");
        fake_fault(0x210);
        check(readwatch_fault(0x210020ull, 0, 0, 0x22220000ull) == RW_FAULT_DONE, "T2: stale read handled");
        c = get_counts();
        check(c.r_stale == 1 && c.r_held == 0, "T2: r STALE = 1, r HELD = 0");
    }

    /* T3: a shared read steps 16 times, then the page counts blind; a new hold gives 16 steps again */
    {
        case_start();
        ReadWatchSpan s = {0x220000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (unsigned i = 0; i < READWATCH_STEPS_PER_PAGE; i++) {
            fake_fault(0x220);
            check(readwatch_fault(0x220800ull, 0, 0, 0x33330000ull) == RW_FAULT_STEP,
                  "T3: shared read asks for a step");
            check(readwatch_step() == 1 && fake_has(0x220), "T3: the step arms the page again");
        }
        ReadWatchCounts c = get_counts();
        check(c.shared == READWATCH_STEPS_PER_PAGE && c.blind == 0, "T3: 16 shared faults step without blind");
        fake_fault(0x220);
        check(readwatch_fault(0x220800ull, 0, 0, 0x33330000ull) == RW_FAULT_DONE, "T3: after 16 steps no step");
        check(readwatch_step() == 0, "T3: no pending step after the limit");
        c = get_counts();
        check(c.shared == READWATCH_STEPS_PER_PAGE + 1 && c.blind == 1, "T3: the page counts blind");
        check(!fake_has(0x220), "T3: the page stays open after the limit");
        readwatch_hold(&s, 1);
        check(fake_has(0x220), "T3: a new hold arms the page");
        for (unsigned i = 0; i < READWATCH_STEPS_PER_PAGE; i++) {
            fake_fault(0x220);
            check(readwatch_fault(0x220800ull, 0, 0, 0x33330000ull) == RW_FAULT_STEP,
                  "T3: the new hold gives steps again");
            check(readwatch_step() == 1 && fake_has(0x220), "T3: the page arms after each new step");
        }
        check(get_counts().blind == 1, "T3: 16 more steps stay under the limit");
        fake_fault(0x220);
        check(readwatch_fault(0x220800ull, 0, 0, 0x33330000ull) == RW_FAULT_DONE,
              "T3: the new limit is 16 again");
        check(get_counts().blind == 2, "T3: a second blind event after the new limit");
    }

    /* T4: a runtime fault never steps, counts rt and blind_rt, and counts no r */
    {
        case_start();
        ReadWatchSpan s = {0x230000ull, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(0x230);
        check(readwatch_fault(0x230010ull, 0, 1, 0x44440000ull) == RW_FAULT_DONE, "T4: runtime fault no step");
        check(readwatch_step() == 0, "T4: no pending step for a runtime fault");
        ReadWatchCounts c = get_counts();
        check(c.rt == 1 && c.blind_rt == 1, "T4: rt = 1 and blind_rt = 1");
        check(c.r_held == 0 && c.r_stale == 0 && c.w_held == 0 && c.w_stale == 0,
              "T4: runtime fault counts no r or w");
        check(c.shared == 0, "T4: runtime fault is not shared");
        check(!fake_has(0x230), "T4: the page stays open after a runtime fault");
    }

    /* T5: an arm of a page that is still guarded makes no backend call */
    {
        case_start();
        ReadWatchSpan a = {0x240000ull, 0x100ull};
        ReadWatchSpan b = {0x240800ull, 0x100ull};
        readwatch_hold(&a, 1);
        check(g_arm_calls == 1 && fake_has(0x240), "T5: first hold calls the backend once");
        readwatch_hold(&a, 1);
        check(g_arm_calls == 1, "T5: an equal hold on a guarded page makes no call");
        readwatch_hold(&b, 1);
        check(g_arm_calls == 1, "T5: a second watch on a guarded page makes no call");
        ReadWatchCounts c = get_counts();
        check(c.watches_held == 2 && c.armed == 1, "T5: both watches share the armed page");
    }

    /* T6: a landing covers the watch fully and removes it; a partial landing keeps it */
    {
        case_start();
        ReadWatchSpan a = {0x250000ull, 0x1000ull};
        readwatch_hold(&a, 1);
        check(fake_has(0x250), "T6: the full page watch is armed");
        readwatch_written(0x250000ull, 0x1000ull);
        ReadWatchCounts c = get_counts();
        check(c.watches_held == 0 && c.pages == 0 && c.armed == 0, "T6: full landing closes the watch");
        check(!fake_has(0x250), "T6: full landing removes the guard");
        ReadWatchSpan b = {0x251000ull, 0x1000ull};
        readwatch_hold(&b, 1);
        readwatch_written(0x251000ull, 0x800ull);
        c = get_counts();
        check(c.watches_held == 1 && fake_has(0x251), "T6: partial landing keeps the watch and guard");
    }

    /* T7: two watches on one page; closing one leaves the page guarded for the other */
    {
        case_start();
        ReadWatchSpan a = {0x260000ull, 0x100ull};
        ReadWatchSpan b = {0x260800ull, 0x100ull};
        readwatch_hold(&a, 1);
        readwatch_hold(&b, 1);
        check(fake_has(0x260) && get_counts().armed == 1, "T7: two watches share one guarded page");
        readwatch_written(0x260000ull, 0x100ull);
        ReadWatchCounts c = get_counts();
        check(c.watches_held == 1 && c.pages == 1 && c.armed == 1, "T7: closing one keeps the page record");
        check(fake_has(0x260), "T7: closing one keeps the page guarded for the other");
        fake_fault(0x260);
        check(readwatch_fault(0x260810ull, 0, 0, 0x77770000ull) == RW_FAULT_DONE, "T7: read in remaining watch");
        check(get_counts().r_held == 1, "T7: the remaining watch counts the read");
    }

    /* T8: a mapping change on one page closes only its watches; a full unmap closes all */
    {
        case_start();
        ReadWatchSpan a = {0x270000ull, 0x100ull};
        ReadWatchSpan b = {0x271000ull, 0x100ull};
        readwatch_hold(&a, 1);
        readwatch_hold(&b, 1);
        check(fake_has(0x270) && fake_has(0x271), "T8: both pages are armed");
        ReadWatchSpan u = {0x270000ull, 0x1000ull};
        readwatch_unmap(&u, 1);
        ReadWatchCounts c = get_counts();
        check(c.watches_held == 1 && c.pages == 1 && c.armed == 1, "T8: one-page unmap closes only its watch");
        check(!fake_has(0x270) && fake_has(0x271), "T8: only the unmapped page loses the guard");
        readwatch_unmap(NULL, 0);
        c = get_counts();
        check(c.watches_held == 0 && c.watches_stale == 0 && c.pages == 0 && c.armed == 0,
              "T8: full unmap closes everything");
        check(g_fake_n == 0, "T8: no page stays guarded after a full unmap");
        check(g_disarm_calls >= 2, "T8: the guards were removed through the backend");
    }

    /* T9: non-adjacent spans keep byte limits; the gap between them does not count */
    {
        case_start();
        ReadWatchSpan spans[2] = {{0x280000ull, 0x40ull}, {0x280080ull, 0x40ull}};
        readwatch_hold(spans, 2);
        check(fake_has(0x280), "T9: the page is guarded");
        fake_fault(0x280);
        check(readwatch_fault(0x280090ull, 0, 0, 0x99990000ull) == RW_FAULT_DONE, "T9: second span read handled");
        check(get_counts().r_held == 1, "T9: r HELD = 1 for the second span");
        readwatch_hold(spans, 2);
        fake_fault(0x280);
        check(readwatch_fault(0x280040ull, 0, 0, 0x99990001ull) == RW_FAULT_STEP,
              "T9: read between spans is shared and steps");
        ReadWatchCounts c = get_counts();
        check(c.r_held == 1 && c.shared == 1, "T9: read between spans does not count as r");
        check(readwatch_step() == 1 && fake_has(0x280), "T9: the shared page is armed again after the step");
    }

    /* T10: the site table joins one instruction pointer; entry 65 counts sites_lost */
    {
        case_start();
        ReadWatchSpan s = {0x290000ull, 0x100ull};
        readwatch_hold(&s, 1);
        const uint64_t rip_a = 0xA0000010ull;
        for (unsigned i = 0; i < 3; i++) {
            fake_fault(0x290);
            check(readwatch_fault(0x290008ull, 0, 0, rip_a) == RW_FAULT_DONE, "T10: counted fault handled");
            readwatch_hold(&s, 1);
        }
        ReadWatchCounts c = get_counts();
        check(c.sites == 1, "T10: the same instruction pointer uses one entry");
        ReadWatchSiteInfo info[READWATCH_SITES];
        unsigned n = readwatch_sites(info, READWATCH_SITES);
        check(n == 1 && info[0].count == 3 && info[0].rip == rip_a, "T10: the entry counts all three reads");
        for (unsigned i = 1; i < READWATCH_SITES; i++) {
            fake_fault(0x290);
            check(readwatch_fault(0x290008ull, 0, 0, 0xB0000000ull + (uint64_t)i * 0x10ull) == RW_FAULT_DONE,
                  "T10: a new site is handled");
            readwatch_hold(&s, 1);
        }
        c = get_counts();
        check(c.sites == READWATCH_SITES && c.sites_lost == 0, "T10: 64 site entries are full");
        fake_fault(0x290);
        check(readwatch_fault(0x290008ull, 0, 0, 0xC0000000ull) == RW_FAULT_DONE, "T10: entry 65 is handled");
        c = get_counts();
        check(c.sites == READWATCH_SITES && c.sites_lost == 1, "T10: entry 65 counts sites_lost");
    }

    /* T11: a full watch table and too many spans count lost and arm no page without a record */
    {
        case_start();
        for (unsigned i = 0; i < READWATCH_WATCHES; i++) {
            ReadWatchSpan s = {0x600000ull + (uint64_t)i * 0x1000ull, 0x100ull};
            readwatch_hold(&s, 1);
        }
        ReadWatchCounts c = get_counts();
        check(c.watches_held == READWATCH_WATCHES && c.pages == READWATCH_WATCHES, "T11: watch table full");
        ReadWatchSpan extra = {0x3000000ull, 0x1000ull};
        readwatch_hold(&extra, 1);
        c = get_counts();
        check(c.lost == 1, "T11: a watch past the full table counts lost");
        check(c.watches_held == READWATCH_WATCHES && c.pages == READWATCH_WATCHES &&
                  c.armed == READWATCH_WATCHES,
              "T11: a lost watch changes no record");
        check(!fake_has(0x3000), "T11: a lost watch arms no page");
        check(readwatch_fault(0x3000000ull, 0, 0, 0xABC00000ull) == RW_FAULT_DONE && get_counts().stray == 1,
              "T11: no record means stray, not guarded");
        case_start();
        ReadWatchSpan many[READWATCH_SPANS + 1u];
        for (unsigned i = 0; i <= READWATCH_SPANS; i++) {
            many[i].addr = 0x4000000ull + (uint64_t)i * 0x2000ull;
            many[i].size = 0x100ull;
        }
        readwatch_hold(many, READWATCH_SPANS + 1u);
        c = get_counts();
        check(c.lost == 1 && c.watches_held == 0 && g_fake_n == 0,
              "T11: more than 8 spans is lost and guards no page");
    }

    /* T12: a STALE watch that overlaps the new hold only on the last page closes; a HELD one there stays */
    {
        case_start();
        ReadWatchSpan stale_s = {0x302000ull, 0x100ull};
        ReadWatchSpan held_s = {0x302800ull, 0x100ull};
        readwatch_hold(&stale_s, 1);
        readwatch_stale(&stale_s, 1);
        readwatch_hold(&held_s, 1);
        ReadWatchSpan s = {0x300000ull, 0x3000ull};
        readwatch_hold(&s, 1);
        ReadWatchCounts c = get_counts();
        check(c.watches_stale == 0, "T12: stale watch on the last page closes");
        check(c.watches_held == 2, "T12: held watch on the last page stays and the new hold is held");
    }

    /* T13: a written range over three watches on shared pages closes all three and leaves no page record */
    {
        case_start();
        ReadWatchSpan a = {0x310000ull, 0x2000ull};
        ReadWatchSpan b = {0x310000ull, 0x100ull};
        ReadWatchSpan c = {0x311000ull, 0x100ull};
        readwatch_hold(&a, 1);
        readwatch_hold(&b, 1);
        readwatch_hold(&c, 1);
        check(fake_has(0x310) && fake_has(0x311), "T13: both shared pages are guarded");
        readwatch_written(0x310000ull, 0x2000ull);
        ReadWatchCounts got = get_counts();
        check(got.watches_held == 0 && got.pages == 0 && got.armed == 0,
              "T13: all three watches and their page records close");
        check(g_fake_n == 0 && !fake_has(0x310) && !fake_has(0x311),
              "T13: no page stays guarded after the written range");
    }

    /* T14: a host access outside each watch is blind; inside a watch counts os_r and the site */
    {
        case_start();
        capture_reset();
        ReadWatchSpan s = {0x320000ull, 0x100ull};
        readwatch_hold(&s, 1);
        const int outside = readwatch_host_begin(0x320800ull, 1, 0, "outside");
        ReadWatchCounts c = get_counts();
        check(c.os_r == 0 && c.blind == 1, "T14: a host access outside the watch is blind, not os_r");
        check(!fake_has(0x320), "T14: the guarded page is open after the host access");
        readwatch_host_end(outside);
        readwatch_hold(&s, 1);
        const int inside = readwatch_host_begin(0x320010ull, 1, 0, "inside");
        c = get_counts();
        check(c.os_r == 1 && c.blind == 1, "T14: a host access inside the watch counts os_r");
        check(!fake_has(0x320), "T14: the overlapped page stays open during the host access");
        readwatch_host_end(inside);
        readwatch_print();
        check(strstr(g_capture, "class=os r") != NULL && strstr(g_capture, "at=inside") != NULL,
              "T14: the os_r site is recorded");
    }

    /* T15: two holds of the same three pages ask six pages and make three arm calls */
    {
        case_start();
        ReadWatchSpan s = {0x330000ull, 0x3000ull};
        readwatch_hold(&s, 1);
        readwatch_hold(&s, 1);
        ReadWatchCounts c = get_counts();
        check(c.asked == 6, "T15: two holds of three pages ask six pages");
        check(g_arm_calls == 3, "T15: the second hold makes no new arm call");
    }

    /* T16: 33 runtime sites stop at 32, a guest site still lands, and the line clears the site table */
    {
        case_start();
        ReadWatchSpan s = {0x340000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (unsigned i = 0; i <= READWATCH_RT_SITES; i++) {
            fake_fault(0x340);
            check(readwatch_fault(0x340008ull, 0, 1, 0xD0000000ull + (uint64_t)i * 0x10ull) == RW_FAULT_DONE,
                  "T16: a runtime site fault is handled");
            readwatch_hold(&s, 1);
        }
        ReadWatchCounts c = get_counts();
        check(c.sites == READWATCH_RT_SITES && c.sites_lost == 1,
              "T16: 33 runtime sites give 32 entries and one sites_lost");
        ReadWatchSiteInfo info[READWATCH_SITES];
        check(readwatch_sites(info, READWATCH_SITES) == READWATCH_RT_SITES, "T16: 32 runtime entries in the table");
        fake_fault(0x340);
        check(readwatch_fault(0x340008ull, 0, 0, 0xE0000000ull) == RW_FAULT_DONE, "T16: a guest site fault is handled");
        c = get_counts();
        check(c.sites == READWATCH_RT_SITES + 1 && c.sites_lost == 1, "T16: a guest site still gets an entry");
        char line[READWATCH_LINE_SIZE];
        check(readwatch_line(line, sizeof line) > 0, "T16: the line prints");
        c = get_counts();
        check(c.sites == 0 && readwatch_sites(info, READWATCH_SITES) == 0,
              "T16: the site table is empty after the line");
    }

    /* T17: an unmap with a bad span (size 0) closes all watches and guards */
    {
        case_start();
        ReadWatchSpan a = {0x350000ull, 0x100ull};
        readwatch_hold(&a, 1);
        check(fake_has(0x350), "T17: the page is guarded before the bad unmap");
        ReadWatchSpan bad = {0x350000ull, 0};
        readwatch_unmap(&bad, 1);
        ReadWatchCounts c = get_counts();
        check(c.watches_held == 0 && c.watches_stale == 0 && c.pages == 0 && c.armed == 0,
              "T17: an unmap with a bad span closes all");
        check(g_fake_n == 0, "T17: no page stays guarded after the bad unmap");
    }

    /* T18: pages that follow each other join into one span with byte limits */
    {
        const uint64_t vmap[3] = {0x100, 0x101, 0x102};
        uint64_t pos = 0;
        ReadWatchSpan s;
        check(readwatch_next_span(vmap, 3, 0x7000010ull, 0x2000, &pos, &s) == 1, "T18: one span");
        check(s.addr == 0x100010ull && s.size == 0x2000, "T18: first offset and all three pages");
        check(readwatch_next_span(vmap, 3, 0x7000010ull, 0x2000, &pos, &s) == 0, "T18: then the end");
    }

    /* T19: a gap in the CPU pages, an unmapped page and a later run give three spans */
    {
        const uint64_t vmap[4] = {0x200, 0x100, ~0ull, 0x101};
        uint64_t pos = 0;
        ReadWatchSpan s;
        check(readwatch_next_span(vmap, 4, 0x7000800ull, 0x3000, &pos, &s) == 1 && s.addr == 0x200800ull &&
                  s.size == 0x800,
              "T19: first span");
        check(readwatch_next_span(vmap, 4, 0x7000800ull, 0x3000, &pos, &s) == 1 && s.addr == 0x100000ull &&
                  s.size == 0x1000,
              "T19: second span");
        check(readwatch_next_span(vmap, 4, 0x7000800ull, 0x3000, &pos, &s) == 1 && s.addr == 0x101000ull &&
                  s.size == 0x800,
              "T19: third span");
        check(readwatch_next_span(vmap, 4, 0x7000800ull, 0x3000, &pos, &s) == 0, "T19: then the end");
    }

    /* T20: size 0 gives no span; a size past the last page stops at npages */
    {
        const uint64_t vmap[2] = {0x100, 0x101};
        uint64_t pos = 0;
        ReadWatchSpan s;
        check(readwatch_next_span(vmap, 1, 0x7000000ull, 0, &pos, &s) == 0, "T20: size 0 has no span");
        pos = 0;
        check(readwatch_next_span(vmap, 1, 0x7000000ull, 0x2000, &pos, &s) == 1 && s.addr == 0x100000ull &&
                  s.size == 0x1000,
              "T20: the last page ends at the page limit");
        check(readwatch_next_span(vmap, 1, 0x7000000ull, 0x2000, &pos, &s) == 0,
              "T20: no span from past npages");
    }

    /* T22: a hold inside an active host span makes no arm call; end guards the page */
    {
        case_start();
        const int span = readwatch_host_begin(0x360000ull, 0x1000ull, 0, "span");
        check(span > 0, "T22: the host span starts");
        const unsigned arms0 = g_arm_calls;
        ReadWatchSpan s = {0x360000ull, 0x100ull};
        readwatch_hold(&s, 1);
        check(g_arm_calls == arms0, "T22: the hold inside the span makes no arm call");
        check(!fake_has(0x360), "T22: the page stays open inside the span");
        check(get_counts().armed == 0, "T22: the page is not armed inside the span");
        readwatch_host_end(span);
        check(g_arm_calls == arms0 + 1 && fake_has(0x360), "T22: end guards the page");
        check(get_counts().armed == 1, "T22: the page is armed after end");
    }

    /* T23: two active spans on one page: the first end does not arm, the second does */
    {
        case_start();
        const int a = readwatch_host_begin(0x370000ull, 0x1000ull, 0, "span-a");
        const int b = readwatch_host_begin(0x370000ull, 0x1000ull, 0, "span-b");
        check(a > 0 && b > 0 && a != b, "T23: two host spans are active");
        ReadWatchSpan s = {0x370000ull, 0x100ull};
        readwatch_hold(&s, 1);
        const unsigned arms0 = g_arm_calls;
        check(arms0 == 0 && !fake_has(0x370), "T23: the hold inside both spans makes no arm call");
        readwatch_host_end(a);
        check(g_arm_calls == arms0 && !fake_has(0x370), "T23: the first end does not arm while the second span is active");
        readwatch_host_end(b);
        check(g_arm_calls == arms0 + 1 && fake_has(0x370), "T23: the second end guards the page");
    }

    /* T24: a host access over two guarded pages overlaps a watch on the first only */
    {
        case_start();
        ReadWatchSpan a = {0x380000ull, 0x100ull};
        ReadWatchSpan b = {0x381800ull, 0x100ull};
        readwatch_hold(&a, 1);
        readwatch_hold(&b, 1);
        check(fake_has(0x380) && fake_has(0x381), "T24: both pages are guarded");
        const int span = readwatch_host_begin(0x380000ull, 0x1010ull, 0, "two-pages");
        ReadWatchCounts c = get_counts();
        check(c.os_r == 1, "T24: os_r = 1");
        check(c.blind == 1, "T24: blind = 1");
        check(!fake_has(0x380) && !fake_has(0x381), "T24: both pages are open during the host access");
        readwatch_host_end(span);
        check(!fake_has(0x380), "T24: the first page stays open after end");
        check(fake_has(0x381), "T24: the second page is guarded after end");
        check(get_counts().armed == 1, "T24: one page is armed after end");
    }

    /* T25: a guest read opens a page; runtime begin and end leave it open, the next hold arms it */
    {
        case_start();
        ReadWatchSpan s = {0x390000ull, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(0x390);
        check(readwatch_fault(0x390010ull, 0, 0, 0x22220001ull) == RW_FAULT_DONE, "T25: the guest read is handled");
        check(get_counts().r_held == 1 && !fake_has(0x390), "T25: the guest read opens the page");
        readwatch_runtime_begin(s.addr, s.size);
        readwatch_runtime_end(s.addr, s.size);
        check(!fake_has(0x390), "T25: runtime begin and end leave the page open");
        check(get_counts().armed == 0, "T25: the page is not armed after the runtime end");
        const unsigned arms0 = g_arm_calls;
        readwatch_hold(&s, 1);
        check(g_arm_calls == arms0 + 1 && fake_has(0x390), "T25: the next hold arms the page");
    }

    /* T26: 33 active spans: the last token is -1 and the overflow count stops arms until end(-1) */
    {
        case_start();
        for (unsigned i = 0; i < READWATCH_HOST_SPANS; i++)
            check(readwatch_host_begin(0x500000ull + (uint64_t)i * 0x1000ull, 0x10ull, 0, "many") > 0,
                  "T26: an active span takes a free slot");
        const int last = readwatch_host_begin(0x600000ull, 0x10ull, 0, "overflow");
        check(last == -1, "T26: the 33rd active span gives token -1");
        ReadWatchSpan s = {0x700000ull, 0x100ull};
        readwatch_hold(&s, 1);
        check(g_arm_calls == 0 && !fake_has(0x700), "T26: overflow stops the arm of a page outside all spans");
        check(get_counts().armed == 0, "T26: the page is not armed while the table overflows");
        readwatch_host_end(-1);
        check(g_arm_calls == 0 && !fake_has(0x700), "T26: end(-1) arms nothing");
        readwatch_hold(&s, 1);
        check(g_arm_calls == 1 && fake_has(0x700), "T26: the next hold arms the page after end(-1)");
    }

    /* T27: a guard set again before the fault takes the lock is removed by the fault */
    {
        case_start();
        ReadWatchSpan s = {0x3A0000ull, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(0x3A0);
        check(readwatch_arm_page(0x3A0) == 1 && fake_has(0x3A0),
              "T27: the test backend sets the guard again before the fault");
        check(readwatch_fault(0x3A0010ull, 0, 0, 0x33330001ull) == RW_FAULT_DONE,
              "T27: the fault with the second guard is handled");
        check(!fake_has(0x3A0), "T27: the backend shows no guard after the fault");
        readwatch_written(0x3A0000ull, 0x100ull);
        check(!fake_has(0x3A0), "T27: closing the watch leaves no guard");
    }

    /* T28: a hold inside a runtime bracket of the same page makes no arm before the end; one at the end */
    {
        case_start();
        ReadWatchSpan s = {0x3B0000ull, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(0x3B0);
        check(readwatch_fault(0x3B0010ull, 0, 0, 0x44440001ull) == RW_FAULT_DONE, "T28: the guest read opens the page");
        readwatch_runtime_begin(s.addr, s.size);
        const unsigned arms0 = g_arm_calls;
        readwatch_hold(&s, 1);
        check(g_arm_calls == arms0 && !fake_has(0x3B0), "T28: the hold inside the runtime bracket makes no arm call");
        readwatch_runtime_end(s.addr, s.size);
        check(g_arm_calls == arms0 + 1 && fake_has(0x3B0), "T28: the runtime end guards the page once");
    }

    /* T29 (T-a): HOST, STEP and POOL each add only their own count; blind is their sum */
    {
        case_start();
        ReadWatchSpan s = {0x400000ull, 0x100ull};
        readwatch_hold(&s, 1);
        const int span = readwatch_host_begin(0x400800ull, 1, 0, "blind-host");
        ReadWatchCounts c = get_counts();
        check(c.blind_host == 1 && c.blind_step == 0 && c.blind_pool == 0 && c.blind == 1,
              "T29: a host blind event adds only blind_host");
        readwatch_host_end(span);
    }
    {
        case_start();
        ReadWatchSpan s = {0x410000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (unsigned i = 0; i < READWATCH_STEPS_PER_PAGE; i++) {
            fake_fault(0x410);
            check(readwatch_fault(0x410800ull, 0, 0, 0x51000000ull) == RW_FAULT_STEP,
                  "T29: a page under its step limit asks for a step");
            check(readwatch_step() == 1 && fake_has(0x410), "T29: the step arms the page");
        }
        fake_fault(0x410);
        check(readwatch_fault(0x410800ull, 0, 0, 0x51000000ull) == RW_FAULT_DONE,
              "T29: past the page step limit returns done");
        ReadWatchCounts c = get_counts();
        check(c.blind_step == 1 && c.blind_host == 0 && c.blind_pool == 0 && c.blind == 1,
              "T29: a page step limit adds only blind_step");
    }
    {
        case_start();
        for (unsigned i = 0; i < READWATCH_STEP_PAGES; i++) {
            const uint64_t page = 0x420u + i;
            ReadWatchSpan s = {page << 12, 0x100ull};
            readwatch_hold(&s, 1);
            fake_fault(page);
            check(readwatch_fault((page << 12) | 0x800ull, 0, 0, 0x52000000ull + i) == RW_FAULT_STEP,
                  "T29: a pending page asks for a step");
        }
        const uint64_t page = 0x420u + READWATCH_STEP_PAGES;
        ReadWatchSpan s = {page << 12, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(page);
        check(readwatch_fault((page << 12) | 0x800ull, 0, 0, 0x53000000ull) == RW_FAULT_DONE,
              "T29: the 17th pending page returns done");
        ReadWatchCounts c = get_counts();
        check(c.blind_pool == 1 && c.blind_host == 0 && c.blind_step == 0 && c.blind == 1,
              "T29: a full pending pool adds only blind_pool");
    }

    /* T30 (T-b): blind sites keep cause, write, rip or name, first address and count */
    {
        case_start();
        ReadWatchSpan s = {0x440000ull, 0x100ull};
        readwatch_hold(&s, 1);
        const char* const name = "host-blind";
        int tok = readwatch_host_begin(0x440800ull, 1, 0, name);
        readwatch_host_end(tok);
        tok = readwatch_host_begin(0x440900ull, 1, 0, name);
        readwatch_host_end(tok);
        tok = readwatch_host_begin(0x440800ull, 1, 0, "host-other");
        readwatch_host_end(tok);
        ReadWatchBlindSite info[READWATCH_BLIND_SITES];
        const unsigned n = readwatch_blind_sites(info, READWATCH_BLIND_SITES);
        check(n == 2, "T30: two host call names give two entries");
        check(info[0].cause == READWATCH_BLIND_HOST && info[0].is_write == 0 && info[0].rip == 0 &&
                  info[0].site && strcmp(info[0].site, name) == 0 && info[0].first_addr == 0x440800ull &&
                  info[0].count == 2,
              "T30: the host site holds the name, address and count two");
        check(info[1].cause == READWATCH_BLIND_HOST && info[1].site &&
                  strcmp(info[1].site, "host-other") == 0 && info[1].count == 1,
              "T30: another host call name gives another entry");
    }
    {
        case_start();
        ReadWatchSpan s = {0x450000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (unsigned i = 0; i < READWATCH_STEPS_PER_PAGE; i++) {
            fake_fault(0x450);
            check(readwatch_fault(0x450800ull, 0, 0, 0x61000000ull) == RW_FAULT_STEP,
                  "T30: a page under its step limit asks for a step");
            check(readwatch_step() == 1 && fake_has(0x450), "T30: the step arms the page");
        }
        fake_fault(0x450);
        check(readwatch_fault(0x450800ull, 1, 0, 0x62000000ull) == RW_FAULT_DONE, "T30: step blind event one");
        check(readwatch_fault(0x450900ull, 1, 0, 0x62000000ull) == RW_FAULT_DONE, "T30: step blind event two");
        ReadWatchBlindSite info[READWATCH_BLIND_SITES];
        const unsigned n = readwatch_blind_sites(info, READWATCH_BLIND_SITES);
        check(n == 1 && info[0].cause == READWATCH_BLIND_STEP && info[0].is_write == 1 &&
                  info[0].rip == 0x62000000ull && info[0].site == NULL && info[0].first_addr == 0x450800ull &&
                  info[0].count == 2,
              "T30: a step blind site joins both events of the same key");
    }
    {
        case_start();
        for (unsigned i = 0; i < READWATCH_STEP_PAGES; i++) {
            const uint64_t page = 0x460u + i;
            ReadWatchSpan s = {page << 12, 0x100ull};
            readwatch_hold(&s, 1);
            fake_fault(page);
            check(readwatch_fault((page << 12) | 0x800ull, 0, 0, 0x63000000ull + i) == RW_FAULT_STEP,
                  "T30: a pending page asks for a step");
        }
        const uint64_t page = 0x460u + READWATCH_STEP_PAGES;
        ReadWatchSpan s = {page << 12, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(page);
        const uint64_t addr = (page << 12) | 0x800ull;
        const uint64_t next_addr = (page << 12) | 0x900ull;
        check(readwatch_fault(addr, 0, 0, 0x64000000ull) == RW_FAULT_DONE, "T30: pool blind event one");
        check(readwatch_fault(next_addr, 0, 0, 0x64000000ull) == RW_FAULT_DONE, "T30: pool blind event two");
        ReadWatchBlindSite info[READWATCH_BLIND_SITES];
        const unsigned n = readwatch_blind_sites(info, READWATCH_BLIND_SITES);
        check(n == 1 && info[0].cause == READWATCH_BLIND_POOL && info[0].is_write == 0 &&
                  info[0].rip == 0x64000000ull && info[0].site == NULL && info[0].first_addr == addr &&
                  info[0].count == 2,
              "T30: a pool blind site joins both events of the same key");
    }
    {
        case_start();
        ReadWatchSpan s = {0x470000ull, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(0x470);
        check(readwatch_fault(0x470800ull, 1, 1, 0x65000000ull) == RW_FAULT_DONE, "T30: runtime blind event one");
        check(readwatch_fault(0x470900ull, 1, 1, 0x65000000ull) == RW_FAULT_DONE, "T30: runtime blind event two");
        check(readwatch_fault(0x470800ull, 1, 1, 0x65000010ull) == RW_FAULT_DONE,
              "T30: a runtime blind event with another rip");
        ReadWatchBlindSite info[READWATCH_BLIND_SITES];
        const unsigned n = readwatch_blind_sites(info, READWATCH_BLIND_SITES);
        check(n == 2, "T30: a different rip gives a second blind entry");
        check(info[0].cause == READWATCH_BLIND_RT && info[0].is_write == 1 && info[0].rip == 0x65000000ull &&
                  info[0].site == NULL && info[0].first_addr == 0x470800ull && info[0].count == 2,
              "T30: a runtime blind site joins both events of the same key");
        check(info[1].cause == READWATCH_BLIND_RT && info[1].rip == 0x65000010ull && info[1].count == 1,
              "T30: the second runtime rip has its own blind entry");
    }

    /* T31 (T-c): a runtime fault in a range gives an rt site and an RT blind site; outside gives RT only */
    {
        case_start();
        ReadWatchSpan s = {0x480000ull, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(0x480);
        check(readwatch_fault(0x480010ull, 0, 1, 0x71000000ull) == RW_FAULT_DONE,
              "T31: an inside runtime fault is handled");
        ReadWatchSiteInfo sites[READWATCH_SITES];
        ReadWatchBlindSite blinds[READWATCH_BLIND_SITES];
        const unsigned ns = readwatch_sites(sites, READWATCH_SITES);
        const unsigned nb = readwatch_blind_sites(blinds, READWATCH_BLIND_SITES);
        check(ns == 1 && sites[0].runtime == 1 && sites[0].rip == 0x71000000ull && sites[0].count == 1,
              "T31: an inside runtime fault keeps its rt site");
        check(nb == 1 && blinds[0].cause == READWATCH_BLIND_RT && blinds[0].rip == 0x71000000ull &&
                  blinds[0].count == 1,
              "T31: an inside runtime fault gets its RT blind site");
    }
    {
        case_start();
        ReadWatchSpan s = {0x490000ull, 0x100ull};
        readwatch_hold(&s, 1);
        fake_fault(0x490);
        check(readwatch_fault(0x490800ull, 0, 1, 0x71000010ull) == RW_FAULT_DONE,
              "T31: an outside runtime fault is handled");
        ReadWatchSiteInfo sites[READWATCH_SITES];
        ReadWatchBlindSite blinds[READWATCH_BLIND_SITES];
        check(readwatch_sites(sites, READWATCH_SITES) == 0, "T31: an outside runtime fault gives no rt site");
        const unsigned nb = readwatch_blind_sites(blinds, READWATCH_BLIND_SITES);
        check(nb == 1 && blinds[0].cause == READWATCH_BLIND_RT && blinds[0].rip == 0x71000010ull,
              "T31: an outside runtime fault gives the RT blind site");
        const ReadWatchCounts c = get_counts();
        check(c.blind_rt == 1 && c.blind == 0, "T31: the RT blind event is blind_rt, not blind");
    }

    /* T32 (T-d): 64 blind sites fill the table; the 65th counts blind_sites_lost; a held read keeps its site */
    {
        case_start();
        ReadWatchSpan s = {0x4A0000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (unsigned i = 0; i < READWATCH_STEPS_PER_PAGE; i++) {
            fake_fault(0x4A0);
            check(readwatch_fault(0x4A0800ull, 0, 0, 0x72000000ull) == RW_FAULT_STEP,
                  "T32: a page under its step limit asks for a step");
            check(readwatch_step() == 1 && fake_has(0x4A0), "T32: the step arms the page");
        }
        fake_fault(0x4A0);
        for (unsigned i = 0; i < READWATCH_BLIND_SITES; i++)
            check(readwatch_fault(0x4A0800ull, 0, 0, 0x73000000ull + (uint64_t)i * 0x10ull) == RW_FAULT_DONE,
                  "T32: a blind site event is handled");
        ReadWatchCounts c = get_counts();
        check(c.blind_step == READWATCH_BLIND_SITES && c.blind_sites_lost == 0 && c.sites_lost == 0,
              "T32: 64 blind sites fill the table with no loss");
        ReadWatchBlindSite blinds[READWATCH_BLIND_SITES];
        check(readwatch_blind_sites(blinds, READWATCH_BLIND_SITES) == READWATCH_BLIND_SITES,
              "T32: 64 blind entries are in the table");
        check(readwatch_fault(0x4A0800ull, 0, 0, 0x74000000ull) == RW_FAULT_DONE,
              "T32: the 65th blind event is handled");
        c = get_counts();
        check(c.blind_sites_lost == 1 && c.sites_lost == 0 && c.sites == 0,
              "T32: the 65th blind site counts blind_sites_lost only");
        readwatch_hold(&s, 1);
        fake_fault(0x4A0);
        check(readwatch_fault(0x4A0010ull, 0, 0, 0x75000000ull) == RW_FAULT_DONE,
              "T32: a held read after the full blind table is handled");
        ReadWatchSiteInfo sites[READWATCH_SITES];
        c = get_counts();
        check(c.sites == 1 && c.sites_lost == 0 && readwatch_sites(sites, READWATCH_SITES) == 1 &&
                  sites[0].rip == 0x75000000ull,
              "T32: a held read still gets its site");
    }

    /* T33 (T-e): level 2 has no page step limit; more than 256 shared faults step with blind 0 */
    {
        readwatch_start(2);
        check(g_readwatch_on == 2, "T33: level 2 sets the level");
        case_start();
        ReadWatchSpan s = {0x4B0000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (unsigned i = 0; i < 3u * 256u; i++) {
            fake_fault(0x4B0);
            check(readwatch_fault(0x4B0800ull, 0, 0, 0x76000000ull) == RW_FAULT_STEP,
                  "T33: level 2 steps past 256 shared faults");
            check(readwatch_step() == 1 && fake_has(0x4B0), "T33: level 2 arms the page after each step");
        }
        ReadWatchCounts c = get_counts();
        check(c.shared == 3u * 256u && c.blind == 0 && c.blind_step == 0 && c.blind_pool == 0,
              "T33: level 2 stays under no page step limit with blind 0");
        readwatch_start(3);
        check(g_readwatch_on == 1, "T33: a nonzero level other than 2 sets level 1");
        readwatch_start(1);
        check(g_readwatch_on == 1, "T33: level 1 is set again");
    }

    /* T34 (T-f): the line has the new fields with their values; the snapshot clears the new counts and table */
    {
        case_start();
        ReadWatchSpan s_step = {0x4C0000ull, 0x100ull};
        readwatch_hold(&s_step, 1);
        for (unsigned i = 0; i < READWATCH_STEPS_PER_PAGE; i++) {
            fake_fault(0x4C0);
            check(readwatch_fault(0x4C0800ull, 0, 0, 0x77000000ull) == RW_FAULT_STEP,
                  "T34: a page under its step limit asks for a step");
            check(readwatch_step() == 1 && fake_has(0x4C0), "T34: the step arms the page");
        }
        fake_fault(0x4C0);
        check(readwatch_fault(0x4C0800ull, 0, 0, 0x77000000ull) == RW_FAULT_DONE, "T34: the step blind event");
        for (unsigned i = 0; i < READWATCH_STEP_PAGES; i++) {
            const uint64_t page = 0x4D0u + i;
            ReadWatchSpan s = {page << 12, 0x100ull};
            readwatch_hold(&s, 1);
            fake_fault(page);
            check(readwatch_fault((page << 12) | 0x800ull, 0, 0, 0x78000000ull + i) == RW_FAULT_STEP,
                  "T34: a pending page asks for a step");
        }
        const uint64_t pool_page = 0x4D0u + READWATCH_STEP_PAGES;
        ReadWatchSpan s_pool = {pool_page << 12, 0x100ull};
        readwatch_hold(&s_pool, 1);
        fake_fault(pool_page);
        check(readwatch_fault((pool_page << 12) | 0x800ull, 0, 0, 0x79000000ull) == RW_FAULT_DONE,
              "T34: the pool blind event");
        ReadWatchSpan s_host = {0x4F0000ull, 0x100ull};
        readwatch_hold(&s_host, 1);
        const int host = readwatch_host_begin(0x4F0800ull, 1, 0, "blind-line");
        readwatch_host_end(host);
        ReadWatchCounts c = get_counts();
        check(c.blind_host == 1 && c.blind_step == 1 && c.blind_pool == 1 && c.blind == 3 &&
                  c.blind_sites_lost == 0,
              "T34: the new counts have their values before the line");
        char line[READWATCH_LINE_SIZE];
        const size_t len = readwatch_line(line, sizeof line);
        check(len > 0 && len < sizeof line && len == strlen(line), "T34: the perf-read line fits the buffer");
        check(strstr(line, " blind=3 blind_rt=0 ") != NULL, "T34: the line keeps blind as the sum");
        check(strstr(line, " blind_host=1 blind_step=1 blind_pool=1 blind_sites_lost=0") != NULL,
              "T34: the line ends with the new fields and their values");
        c = get_counts();
        check(c.blind_host == 0 && c.blind_step == 0 && c.blind_pool == 0 && c.blind == 0 &&
                  c.blind_sites_lost == 0,
              "T34: the snapshot clears the new counts");
        ReadWatchBlindSite blinds[READWATCH_BLIND_SITES];
        check(readwatch_blind_sites(blinds, READWATCH_BLIND_SITES) == 0,
              "T34: the snapshot clears the blind site table");
    }

    /* T35 (R-d): both limits give STEP, a level 2 pool gives POOL, and a host site without a name is "?" */
    {
        case_start();
        ReadWatchSpan s = {0x500000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (unsigned i = 0; i < READWATCH_STEPS_PER_PAGE; i++) {
            fake_fault(0x500);
            check(readwatch_fault(0x500800ull, 0, 0, 0x80000000ull) == RW_FAULT_STEP,
                  "T35: the page reaches its step limit");
            check(readwatch_step() == 1 && fake_has(0x500), "T35: the page arms after each step");
        }
        for (unsigned i = 0; i < READWATCH_STEP_PAGES; i++) {
            const uint64_t page = 0x510u + i;
            ReadWatchSpan p = {page << 12, 0x100ull};
            readwatch_hold(&p, 1);
            fake_fault(page);
            check(readwatch_fault((page << 12) | 0x800ull, 0, 0, 0x81000000ull + i) == RW_FAULT_STEP,
                  "T35: the pool fills with pending steps");
        }
        fake_fault(0x500);
        check(readwatch_fault(0x500800ull, 0, 0, 0x82000000ull) == RW_FAULT_DONE,
              "T35: the page with both limits reached is handled");
        ReadWatchCounts c = get_counts();
        check(c.blind_step == 1 && c.blind_pool == 0, "T35: both limits reached together give STEP");
    }
    {
        readwatch_start(2);
        check(g_readwatch_on == 2, "T35: level 2 is set");
        for (unsigned i = 0; i < READWATCH_STEP_PAGES; i++) {
            const uint64_t page = 0x550u + i;
            ReadWatchSpan p = {page << 12, 0x100ull};
            readwatch_hold(&p, 1);
            fake_fault(page);
            check(readwatch_fault((page << 12) | 0x800ull, 0, 0, 0x83000000ull + i) == RW_FAULT_STEP,
                  "T35: level 2 steps and fills the pool");
        }
        const uint64_t page = 0x550u + READWATCH_STEP_PAGES;
        ReadWatchSpan p = {page << 12, 0x100ull};
        readwatch_hold(&p, 1);
        fake_fault(page);
        check(readwatch_fault((page << 12) | 0x800ull, 0, 0, 0x84000000ull) == RW_FAULT_DONE,
              "T35: level 2 with a full pool is handled");
        ReadWatchCounts c = get_counts();
        check(c.blind_pool == 1 && c.blind_step == 0, "T35: a full pool at level 2 gives POOL");
        readwatch_start(1);
    }
    {
        case_start();
        ReadWatchSpan s = {0x580000ull, 0x100ull};
        readwatch_hold(&s, 1);
        const int tok = readwatch_host_begin(0x580800ull, 1, 0, NULL);
        readwatch_host_end(tok);
        ReadWatchBlindSite info[READWATCH_BLIND_SITES];
        const unsigned n = readwatch_blind_sites(info, READWATCH_BLIND_SITES);
        check(n == 1 && info[0].cause == READWATCH_BLIND_HOST && info[0].site &&
                  strcmp(info[0].site, "?") == 0,
              "T35: a host site with a NULL name is named ?");
    }

    /* T36: raw copy events and the landing rule of paused pages */
    {
        case_start();
        capture_reset();
        ReadWatchSpan s = {0x600000ull, 0x100ull};
        readwatch_hold(&s, 1);
        readwatch_copy_begin(0x600010ull, 0x20ull, 0, "gmem-read");
        ReadWatchCounts c = get_counts();
        check(c.os_r == 1 && c.os_w == 0, "T36: a copy read over held bytes counts os_r = 1 and os_w = 0");
        check(c.blind == 0 && c.blind_rt == 0 && c.blind_host == 0 && c.blind_step == 0 &&
                  c.blind_pool == 0 && c.blind_sites_lost == 0,
              "T36: a copy read over held bytes counts no blind event");
        check(!fake_has(0x600), "T36: the copy read opens the page");
        readwatch_runtime_end(0x600010ull, 0x20ull);
        check(fake_has(0x600), "T36: the page is armed after the copy read end");
        readwatch_print();
        check(strstr(g_capture, "class=os r state=- count=1 at=gmem-read guest=0x600010") != NULL,
              "T36: the copy read records one site with its name");
    }
    {
        case_start();
        capture_reset();
        ReadWatchSpan s = {0x610000ull, 0x100ull};
        readwatch_hold(&s, 1);
        readwatch_copy_begin(0x610010ull, 0x20ull, 1, "gmem-write");
        ReadWatchCounts c = get_counts();
        check(c.os_w == 1 && c.os_r == 0, "T36: a copy write over held bytes counts os_w = 1 and os_r = 0");
        check(c.blind == 0 && c.blind_rt == 0 && c.blind_host == 0 && c.blind_step == 0 &&
                  c.blind_pool == 0 && c.blind_sites_lost == 0,
              "T36: a copy write over held bytes counts no blind event");
        check(!fake_has(0x610), "T36: the copy write opens the page");
        readwatch_runtime_end(0x610010ull, 0x20ull);
        check(fake_has(0x610), "T36: the page is armed after the copy write end");
        readwatch_print();
        check(strstr(g_capture, "class=os w state=- count=1 at=gmem-write guest=0x610010") != NULL,
              "T36: the copy write records one site with its name");
    }
    {
        case_start();
        ReadWatchSpan a = {0x620000ull, 0x100ull};
        ReadWatchSpan b = {0x621800ull, 0x100ull};
        readwatch_hold(&a, 1);
        readwatch_hold(&b, 1);
        readwatch_copy_begin(0x620000ull, 0x2000ull, 0, "gmem-two");
        ReadWatchCounts c = get_counts();
        check(c.os_r == 1 && c.os_w == 0, "T36: a copy over two held pages counts one event");
        check(!fake_has(0x620) && !fake_has(0x621), "T36: both pages are open during the copy");
        readwatch_runtime_end(0x620000ull, 0x2000ull);
        check(fake_has(0x620) && fake_has(0x621), "T36: both pages are armed after the copy end");
    }
    {
        case_start();
        ReadWatchSpan s = {0x630000ull, 0x100ull};
        readwatch_hold(&s, 1);
        for (int w = 0; w < 2; w++) {
            readwatch_copy_begin(0x630800ull, 0x20ull, w, w ? "gmem-beside-write" : "gmem-beside-read");
            ReadWatchCounts c = get_counts();
            check(c.os_r == 0 && c.os_w == 0 && c.blind == 0 && c.blind_rt == 0 && c.blind_host == 0 &&
                      c.blind_step == 0 && c.blind_pool == 0 && c.blind_sites_lost == 0,
                  "T36: a copy beside held bytes counts nothing");
            ReadWatchBlindSite blinds[READWATCH_BLIND_SITES];
            check(readwatch_blind_sites(blinds, READWATCH_BLIND_SITES) == 0,
                  "T36: a copy beside held bytes records no blind site");
            check(!fake_has(0x630) && c.armed == 0, "T36: the page is not armed during the copy beside");
            readwatch_runtime_end(0x630800ull, 0x20ull);
            check(fake_has(0x630) && get_counts().armed == 1, "T36: the page is armed after the copy beside end");
        }
    }
    {
        case_start();
        ReadWatchSpan s = {0x640000ull, 0x100ull};
        readwatch_hold(&s, 1);
        readwatch_runtime_begin(s.addr, s.size);
        check(!fake_has(0x640), "T36: the outer runtime begin opens the page");
        readwatch_copy_begin(0x640010ull, 0x20ull, 0, "gmem-in-runtime");
        ReadWatchCounts c = get_counts();
        check(c.os_r == 0 && c.os_w == 0 && c.blind == 0 && c.blind_rt == 0 && c.blind_host == 0 &&
                  c.blind_step == 0 && c.blind_pool == 0 && c.blind_sites_lost == 0,
              "T36: a copy over held bytes in a landing counts nothing");
        check(!fake_has(0x640), "T36: the page stays open during the copy in a landing");
        readwatch_runtime_end(0x640010ull, 0x20ull);
        check(!fake_has(0x640) && get_counts().armed == 0, "T36: the page stays open after the inner end");
        readwatch_runtime_end(s.addr, s.size);
        check(fake_has(0x640) && get_counts().armed == 1, "T36: the page is armed only after the outer end");
    }
    {
        case_start();
        ReadWatchSpan s = {0x650000ull, 0x100ull};
        readwatch_hold(&s, 1);
        g_readwatch_on = 0;
        const unsigned arms0 = g_arm_calls;
        readwatch_copy_begin(0x650010ull, 0x20ull, 0, "gmem-off");
        ReadWatchCounts c = get_counts();
        check(c.os_r == 0 && c.os_w == 0, "T36: with the probe off a copy counts nothing");
        check(fake_has(0x650) && c.armed == 1 && c.pages == 1 && g_arm_calls == arms0,
              "T36: with the probe off a copy changes no page");
        g_readwatch_on = 1;
    }

    if (failures) return 1;
    printf("readwatch: holds, stale, steps, blind, landings, unmaps, spans, sites and the full table\n");
    return 0;
}
