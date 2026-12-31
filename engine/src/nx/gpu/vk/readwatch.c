/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The watch table of held and stale results, its lock, the line and the Windows page guard handler. The guard flag
   of a page record is the truth; the backend only changes the host protection under the table lock. */
#include "nx/gpu/vk/readwatch.h"
#if SNX_ASAGIRI_WATCH
#include "nx/memory/own.h"
#endif
#include "nx/runtime/platform/log.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(SNX_READWATCH_TEST) || defined(SNX_READWATCH_TEST_WIN32)
uint64_t plat_ns(void);
#if defined(__GNUC__)
__attribute__((weak)) uint64_t plat_ns(void) { return 0; }
#endif
#endif

#if !defined(SNX_READWATCH_TEST) && !defined(SNX_READWATCH_TEST_WIN32)
#include "nx/runtime/platform/plat.h"
#include "nx/memory/mem.h"
#endif

#if defined(SNX_READWATCH_TEST_WIN32) || (!defined(SNX_READWATCH_TEST) && defined(_WIN32))
#include <windows.h>
#define RW_REAL_WIN32 1
#else
#define RW_REAL_WIN32 0
#endif

#define RW_PAGE_EMPTY (~0ull)
#define RW_TRAP_FLAG 0x100u /* the x86 trap flag: one instruction, then STATUS_SINGLE_STEP */
#define RW_PATH_CHARS 1024u
#define RW_NAME_CHARS 256u

int g_readwatch_on;

typedef struct RwWatch {
    ReadWatchSpan spans[READWATCH_SPANS];
    uint8_t n;
    uint8_t state;
    uint8_t open;
} RwWatch;

typedef struct RwPage {
    uint64_t page; /* a guest CPU page number, RW_PAGE_EMPTY when free */
    uint16_t entries[READWATCH_PAGE_WATCHES];
    uint16_t refs;
    uint16_t paused; /* the runtime brackets over this page now */
    uint8_t armed;
    uint8_t rearm; /* guard this page when nothing blocks it */
    uint8_t steps; /* the shared steps used since the last hold of this page */
} RwPage;

typedef struct RwSite {
    uint64_t rip;
    uint64_t first_addr;
    uint64_t count;
    uint8_t is_write;
    uint8_t runtime;
    uint8_t state;
    uint8_t used;
} RwSite;

typedef struct RwHostSite {
    const char* site;
    uint64_t first_addr;
    uint64_t count;
    uint8_t is_write;
    uint8_t used;
} RwHostSite;

typedef struct RwBlindSite {
    const char* site;
    uint64_t rip;
    uint64_t first_addr;
    uint64_t count;
    uint8_t cause;
    uint8_t is_write;
    uint8_t used;
} RwBlindSite;

typedef struct RwCounters {
    uint64_t r_held, r_stale, w_held, w_stale;
    uint64_t rt, shared, blind, blind_rt;
    uint64_t blind_host, blind_step, blind_pool;
    uint64_t os_r, os_w;
    uint64_t stray, unmapped, lost, arm_failed, sites_lost, blind_sites_lost;
    uint64_t asked;
} RwCounters;

typedef struct RwHostSpan {
    uint64_t addr, size;
    uint8_t active;
} RwHostSpan;

static RwWatch g_rw_watches[READWATCH_WATCHES];
static RwPage g_rw_pages[READWATCH_PAGES];
static RwSite g_rw_sites[READWATCH_SITES];
static RwHostSite g_rw_os_sites[READWATCH_OS_SITES];
static RwBlindSite g_rw_blind_sites[READWATCH_BLIND_SITES];
static const char* const g_rw_blind_names[READWATCH_BLIND_CAUSES] = {"host", "step", "pool", "rt"};
static RwHostSpan g_rw_host_spans[READWATCH_HOST_SPANS];
static uint32_t g_rw_host_overflow;
static RwCounters g_rw;
static uint32_t g_rw_page_count;
static uint32_t g_rw_watch_hint;
static volatile int g_rw_lock;
static uint64_t g_rw_window_start;
static int g_rw_window_set;

/* the pages this thread re-guards after one instruction: a fault adds them, the single step takes them */
static _Thread_local uint64_t g_step_pages[READWATCH_STEP_PAGES];
static _Thread_local unsigned g_step_count;

static void rw_lock(void) {
    while (__atomic_test_and_set(&g_rw_lock, __ATOMIC_ACQUIRE)) continue;
}
static void rw_unlock(void) { __atomic_clear(&g_rw_lock, __ATOMIC_RELEASE); }

static uint32_t page_hash(uint64_t page) {
    return (uint32_t)((page * 0x9E3779B97F4A7C15ull) >> 50) & (READWATCH_PAGES - 1);
}
static RwPage* page_find(uint64_t page) {
    uint32_t i = page_hash(page);
    for (uint32_t n = 0; n < READWATCH_PAGES; n++) {
        RwPage* p = &g_rw_pages[i];
        if (p->page == page) return p;
        if (p->page == RW_PAGE_EMPTY) return NULL;
        i = (i + 1) & (READWATCH_PAGES - 1);
    }
    return NULL;
}
static RwPage* page_add(uint64_t page) {
    uint32_t i = page_hash(page);
    for (uint32_t n = 0; n < READWATCH_PAGES; n++) {
        RwPage* p = &g_rw_pages[i];
        if (p->page == page) return p;
        if (p->page == RW_PAGE_EMPTY) {
            p->page = page;
            p->refs = 0;
            p->paused = 0;
            p->armed = 0;
            p->rearm = 0;
            p->steps = 0;
            g_rw_page_count++;
            return p;
        }
        i = (i + 1) & (READWATCH_PAGES - 1);
    }
    return NULL;
}
/* Backward-shift deletion: later entries of the probe cluster move into the hole. A full table ends the scan at
   the deleted slot. Caller holds rw_lock. */
static void page_remove_slot(uint32_t deleted) {
    uint32_t hole = deleted;
    uint32_t probe = deleted;
    for (uint32_t n = 0; n < READWATCH_PAGES; n++) {
        probe = (probe + 1) & (READWATCH_PAGES - 1);
        if (probe == deleted) break;
        RwPage* next = &g_rw_pages[probe];
        if (next->page == RW_PAGE_EMPTY) break;
        const uint32_t home = page_hash(next->page);
        int move;
        if (hole <= probe)
            move = home <= hole || home > probe;
        else
            move = home <= hole && home > probe;
        if (move) {
            g_rw_pages[hole] = g_rw_pages[probe];
            hole = probe;
        }
    }
    g_rw_pages[hole].page = RW_PAGE_EMPTY;
    g_rw_pages[hole].refs = 0;
    g_rw_pages[hole].paused = 0;
    g_rw_pages[hole].armed = 0;
    g_rw_pages[hole].rearm = 0;
    g_rw_pages[hole].steps = 0;
    g_rw_page_count--;
}
static void page_remove(uint64_t page) {
    uint32_t i = page_hash(page);
    for (uint32_t n = 0; n < READWATCH_PAGES; n++) {
        if (g_rw_pages[i].page == page) {
            page_remove_slot(i);
            return;
        }
        if (g_rw_pages[i].page == RW_PAGE_EMPTY) return;
        i = (i + 1) & (READWATCH_PAGES - 1);
    }
}

/* The next run of mapped pages of [addr, addr + size) that follow each other in guest CPU memory, starting at
   *pos (a byte offset in the range). *pos moves past the span; 1 with a span, 0 at the end. */
int readwatch_next_span(const uint64_t* vmap, unsigned npages, uint64_t addr, uint64_t size, uint64_t* pos,
                        ReadWatchSpan* out) {
    if (!vmap || !npages || !pos || !out || !size) return 0;
    const uint64_t off0 = addr & (READWATCH_PAGE_SIZE - 1);
    while (*pos < size) {
        const uint64_t at = *pos;
        const uint64_t rel = off0 + at;
        const unsigned i = (unsigned)(rel / READWATCH_PAGE_SIZE);
        if (i >= npages) return 0;
        const uint64_t page_off = rel & (READWATCH_PAGE_SIZE - 1);
        uint64_t n = READWATCH_PAGE_SIZE - page_off;
        if (n > size - at) n = size - at;
        const uint64_t first = vmap[i];
        if (first == ~0ull) {
            *pos = at + n;
            continue;
        }
        ReadWatchSpan span = {(first << 12) + page_off, n};
        *pos = at + n;
        uint64_t last = first;
        while (*pos < size) {
            const uint64_t rel2 = off0 + *pos;
            if ((rel2 & (READWATCH_PAGE_SIZE - 1)) != 0) break;
            const unsigned j = (unsigned)(rel2 / READWATCH_PAGE_SIZE);
            if (j >= npages) break;
            const uint64_t next = vmap[j];
            if (next == ~0ull || next != last + 1) break;
            uint64_t m = READWATCH_PAGE_SIZE;
            if (m > size - *pos) m = size - *pos;
            span.size += m;
            *pos += m;
            last = next;
        }
        *out = span;
        return 1;
    }
    return 0;
}

static int span_valid(const ReadWatchSpan* s) {
    return s && s->size != 0 && s->addr + s->size > s->addr;
}
static int spans_valid(const ReadWatchSpan* s, unsigned n) {
    if (!s || n == 0) return 0;
    for (unsigned i = 0; i < n; i++)
        if (!span_valid(&s[i])) return 0;
    return 1;
}
static int page_in_spans_before(const ReadWatchSpan* s, unsigned idx, uint64_t page) {
    for (unsigned j = 0; j < idx; j++) {
        const uint64_t first = s[j].addr >> 12;
        const uint64_t last = (s[j].addr + s[j].size - 1) >> 12;
        if (page >= first && page <= last) return 1;
    }
    return 0;
}
static int span_overlap(const ReadWatchSpan* a, const ReadWatchSpan* b) {
    return a->addr < b->addr + b->size && b->addr < a->addr + a->size;
}
static int watch_overlaps_spans(const RwWatch* w, const ReadWatchSpan* s, unsigned n) {
    for (unsigned i = 0; i < n; i++)
        for (unsigned k = 0; k < w->n; k++)
            if (span_overlap(&w->spans[k], &s[i])) return 1;
    return 0;
}
static int watch_overlaps_range(const RwWatch* w, uint64_t addr, uint64_t end) {
    for (unsigned i = 0; i < w->n; i++) {
        const ReadWatchSpan* s = &w->spans[i];
        if (s->addr < end && addr < s->addr + s->size) return 1;
    }
    return 0;
}
static int watch_covered(const RwWatch* w, uint64_t addr, uint64_t end) {
    if (!watch_overlaps_range(w, addr, end)) return 0;
    for (unsigned i = 0; i < w->n; i++) {
        const ReadWatchSpan* s = &w->spans[i];
        if (s->addr < addr || s->addr + s->size > end) return 0;
    }
    return 1;
}
static int watch_contains(const RwWatch* w, uint64_t addr) {
    for (unsigned i = 0; i < w->n; i++) {
        const ReadWatchSpan* s = &w->spans[i];
        if (addr >= s->addr && addr - s->addr < s->size) return 1;
    }
    return 0;
}
static int span_pages_overlap(const ReadWatchSpan* a, const ReadWatchSpan* b) {
    const uint64_t af = a->addr >> 12;
    const uint64_t al = (a->addr + a->size - 1) >> 12;
    const uint64_t bf = b->addr >> 12;
    const uint64_t bl = (b->addr + b->size - 1) >> 12;
    return af <= bl && bf <= al;
}
static int watch_pages_overlap_spans(const RwWatch* w, const ReadWatchSpan* s, unsigned n) {
    for (unsigned i = 0; i < n; i++)
        for (unsigned k = 0; k < w->n; k++)
            if (span_pages_overlap(&w->spans[k], &s[i])) return 1;
    return 0;
}

static RwWatch* watch_find_equal(const ReadWatchSpan* s, unsigned n) {
    RwPage* p = page_find(s[0].addr >> 12);
    if (!p) return NULL;
    for (uint16_t e = 0; e < p->refs; e++) {
        RwWatch* w = &g_rw_watches[p->entries[e]];
        if (!w->open || w->n != n) continue;
        unsigned k = 0;
        for (; k < n; k++)
            if (w->spans[k].addr != s[k].addr || w->spans[k].size != s[k].size) break;
        if (k == n) return w;
    }
    return NULL;
}
static RwWatch* watch_alloc(void) {
    for (uint32_t i = 0; i < READWATCH_WATCHES; i++) {
        const uint32_t k = (g_rw_watch_hint + i) % READWATCH_WATCHES;
        if (!g_rw_watches[k].open) {
            g_rw_watch_hint = (k + 1) % READWATCH_WATCHES;
            return &g_rw_watches[k];
        }
    }
    return NULL;
}

/* Remove a watch from a page record. The last one removes the guard and the record. Caller holds rw_lock. */
static void page_drop_watch(RwPage* p, uint16_t idx) {
    for (uint16_t i = 0; i < p->refs; i++) {
        if (p->entries[i] != idx) continue;
        p->entries[i] = p->entries[--p->refs];
        if (p->refs) return;
        if (p->paused) return; /* the record stays until the runtime's bracket ends */
        if (p->armed) {
            readwatch_disarm_page(p->page);
            p->armed = 0;
        }
        page_remove(p->page);
        return;
    }
}
static void watch_close(RwWatch* w) {
    if (!w->open) return;
    const uint16_t idx = (uint16_t)(w - g_rw_watches);
    for (unsigned i = 0; i < w->n; i++) {
        const ReadWatchSpan* s = &w->spans[i];
        const uint64_t first = s->addr >> 12;
        const uint64_t last = (s->addr + s->size - 1) >> 12;
        for (uint64_t page = first;; page++) {
            RwPage* p = page_find(page);
            if (p) page_drop_watch(p, idx);
            if (page == last) break;
        }
    }
    w->open = 0;
}

/* Whether an active host call covers the page. Caller holds rw_lock. */
static int page_in_host_spans(uint64_t page) {
    const uint64_t first = page << 12;
    const uint64_t end = first + READWATCH_PAGE_SIZE;
    for (uint32_t i = 0; i < READWATCH_HOST_SPANS; i++) {
        const RwHostSpan* s = &g_rw_host_spans[i];
        if (!s->active) continue;
        if (s->addr < end && first < s->addr + s->size) return 1;
    }
    return 0;
}
/* Guard an open page record once; a failed arm leaves the page open. Caller holds rw_lock. */
static void page_arm(RwPage* p) {
    if (p->armed) return;
    if (p->paused || g_rw_host_overflow || page_in_host_spans(p->page)) {
        p->rearm = 1;
        return;
    }
    p->rearm = 0;
    p->armed = 1;
    if (readwatch_arm_page(p->page)) return;
    p->armed = 0;
    g_rw.arm_failed++;
}
static void page_disarm(RwPage* p) {
    if (!p->armed) return;
    readwatch_disarm_page(p->page);
    p->armed = 0;
}

static int watch_can_add(const ReadWatchSpan* s, unsigned n) {
    uint64_t new_pages = 0;
    uint64_t total = 0;
    for (unsigned i = 0; i < n; i++) {
        const uint64_t first = s[i].addr >> 12;
        const uint64_t last = (s[i].addr + s[i].size - 1) >> 12;
        for (uint64_t page = first;; page++) {
            if (!page_in_spans_before(s, i, page)) {
                total++;
                if (total > READWATCH_PAGES) return 0;
                RwPage* p = page_find(page);
                if (p) {
                    if (p->refs >= READWATCH_PAGE_WATCHES) return 0;
                } else {
                    new_pages++;
                }
            }
            if (page == last) break;
        }
    }
    return new_pages <= (uint64_t)(READWATCH_PAGES - g_rw_page_count);
}
static void hold_arm(RwPage* p, uint64_t* asked) {
    (*asked)++;
    p->steps = 0;
    page_arm(p);
}
static int watch_add_pages(RwWatch* w, uint16_t idx, uint64_t* asked) {
    for (unsigned i = 0; i < w->n; i++) {
        const ReadWatchSpan* s = &w->spans[i];
        const uint64_t first = s->addr >> 12;
        const uint64_t last = (s->addr + s->size - 1) >> 12;
        for (uint64_t page = first;; page++) {
            if (!page_in_spans_before(w->spans, i, page)) {
                RwPage* p = page_add(page);
                if (!p) {
                    watch_close(w);
                    return 0;
                }
                p->entries[p->refs++] = idx;
                hold_arm(p, asked);
            }
            if (page == last) break;
        }
    }
    return 1;
}
static void watch_reset_steps_and_arm(RwWatch* w, uint64_t* asked) {
    for (unsigned i = 0; i < w->n; i++) {
        const ReadWatchSpan* s = &w->spans[i];
        const uint64_t first = s->addr >> 12;
        const uint64_t last = (s->addr + s->size - 1) >> 12;
        for (uint64_t page = first;; page++) {
            if (!page_in_spans_before(w->spans, i, page)) {
                RwPage* p = page_find(page);
                if (p) hold_arm(p, asked);
            }
            if (page == last) break;
        }
    }
}

void readwatch_hold(const ReadWatchSpan* s, unsigned n) {
    if (!g_readwatch_on) return;
    if (n == 0) return;
    if (n > READWATCH_SPANS || !spans_valid(s, n)) {
        rw_lock();
        g_rw.lost++;
        rw_unlock();
        return;
    }
    rw_lock();
    RwWatch* w = watch_find_equal(s, n);
    for (unsigned i = 0; i < n; i++) {
        const uint64_t first = s[i].addr >> 12;
        const uint64_t last = (s[i].addr + s[i].size - 1) >> 12;
        for (uint64_t page = first;; page++) {
            if (!page_in_spans_before(s, i, page)) {
                for (;;) {
                    RwPage* p = page_find(page);
                    if (!p) break;
                    RwWatch* hit = NULL;
                    for (uint16_t k = 0; k < p->refs; k++) {
                        RwWatch* o = &g_rw_watches[p->entries[k]];
                        if (!o->open || o == w || o->state != READWATCH_STALE) continue;
                        if (watch_overlaps_spans(o, s, n)) {
                            hit = o;
                            break;
                        }
                    }
                    if (!hit) break;
                    watch_close(hit);
                }
            }
            if (page == last) break;
        }
    }
    uint64_t asked = 0;
    if (!w) {
        w = watch_alloc();
        if (!w || !watch_can_add(s, n)) {
            g_rw.lost++;
            rw_unlock();
            return;
        }
        memset(w, 0, sizeof *w);
        for (unsigned i = 0; i < n; i++) w->spans[i] = s[i];
        w->n = (uint8_t)n;
        w->state = READWATCH_HELD;
        w->open = 1;
        const uint16_t idx = (uint16_t)(w - g_rw_watches);
        if (!watch_add_pages(w, idx, &asked)) {
            g_rw.lost++;
            rw_unlock();
            return;
        }
    } else {
        w->state = READWATCH_HELD;
        watch_reset_steps_and_arm(w, &asked);
    }
    g_rw.asked += asked;
    rw_unlock();
}

void readwatch_stale(const ReadWatchSpan* s, unsigned n) {
    if (!g_readwatch_on) return;
    if (n == 0 || n > READWATCH_SPANS || !spans_valid(s, n)) return;
    rw_lock();
    RwWatch* w = watch_find_equal(s, n);
    if (w) w->state = READWATCH_STALE;
    rw_unlock();
}

void readwatch_written(uint64_t addr, uint64_t size) {
    if (!g_readwatch_on || !size) return;
    const uint64_t end = addr + size;
    if (end < addr) return;
    const uint64_t first = addr >> 12;
    const uint64_t last = (end - 1) >> 12;
    rw_lock();
    for (uint64_t page = first;; page++) {
        for (;;) {
            RwPage* p = page_find(page);
            if (!p) break;
            RwWatch* hit = NULL;
            for (uint16_t k = 0; k < p->refs; k++) {
                RwWatch* w = &g_rw_watches[p->entries[k]];
                if (w->open && watch_covered(w, addr, end)) {
                    hit = w;
                    break;
                }
            }
            if (!hit) break;
            watch_close(hit);
        }
        if (page == last) break;
    }
    rw_unlock();
}

void readwatch_unmap(const ReadWatchSpan* s, unsigned n) {
    if (!g_readwatch_on) return;
    rw_lock();
    if (n == 0 || n > READWATCH_SPANS || !spans_valid(s, n)) {
        for (uint32_t i = 0; i < READWATCH_PAGES; i++) {
            RwPage* p = &g_rw_pages[i];
            if (p->page == RW_PAGE_EMPTY) continue;
            page_disarm(p);
            p->page = RW_PAGE_EMPTY;
            p->refs = 0;
            p->paused = 0;
            p->rearm = 0;
            p->steps = 0;
        }
        g_rw_page_count = 0;
        for (uint32_t i = 0; i < READWATCH_WATCHES; i++) g_rw_watches[i].open = 0;
        rw_unlock();
        return;
    }
    for (uint32_t i = 0; i < READWATCH_WATCHES; i++) {
        RwWatch* w = &g_rw_watches[i];
        if (!w->open) continue;
        if (watch_pages_overlap_spans(w, s, n)) watch_close(w);
    }
    rw_unlock();
}

static void os_site_add(const char* site, int is_write, uint64_t addr) {
    const char* const name = site ? site : "?";
    for (uint32_t i = 0; i < READWATCH_OS_SITES; i++) {
        RwHostSite* h = &g_rw_os_sites[i];
        if (h->used && h->is_write == (uint8_t)is_write && strcmp(h->site, name) == 0) {
            h->count++;
            return;
        }
    }
    for (uint32_t i = 0; i < READWATCH_OS_SITES; i++) {
        RwHostSite* h = &g_rw_os_sites[i];
        if (h->used) continue;
        h->used = 1;
        h->site = name;
        h->is_write = (uint8_t)is_write;
        h->first_addr = addr;
        h->count = 1;
        return;
    }
}

/* Add one blind event to its cause and to the blind sum. Caller holds rw_lock. */
static void blind_add(unsigned cause) {
    if (cause == READWATCH_BLIND_HOST)
        g_rw.blind_host++;
    else if (cause == READWATCH_BLIND_STEP)
        g_rw.blind_step++;
    else if (cause == READWATCH_BLIND_POOL)
        g_rw.blind_pool++;
    else
        return;
    g_rw.blind++;
}

/* Add one blind event to the blind site table. Caller holds rw_lock. */
static void blind_site_add(unsigned cause, int is_write, uint64_t rip, const char* site, uint64_t addr) {
    const char* const name = cause == READWATCH_BLIND_HOST ? (site ? site : "?") : NULL;
    for (uint32_t i = 0; i < READWATCH_BLIND_SITES; i++) {
        RwBlindSite* b = &g_rw_blind_sites[i];
        if (!b->used) continue;
        if (b->cause != (uint8_t)cause || b->is_write != (uint8_t)is_write || b->rip != rip) continue;
        if (name) {
            if (!b->site || strcmp(b->site, name) != 0) continue;
        } else if (b->site) {
            continue;
        }
        b->count++;
        return;
    }
    for (uint32_t i = 0; i < READWATCH_BLIND_SITES; i++) {
        RwBlindSite* b = &g_rw_blind_sites[i];
        if (b->used) continue;
        b->used = 1;
        b->cause = (uint8_t)cause;
        b->is_write = (uint8_t)is_write;
        b->rip = rip;
        b->site = name;
        b->first_addr = addr;
        b->count = 1;
        return;
    }
    g_rw.blind_sites_lost++;
}

int readwatch_host_begin(uint64_t addr, uint64_t size, int is_write, const char* site) {
#if SNX_ASAGIRI_WATCH
    /* A host write (for example recv) may fill only a prefix. */
    own_watch_acquire(addr, size);
#endif
    if (!g_readwatch_on || !size) return 0;
    const uint64_t end = addr + size;
    if (end < addr) return 0;
    rw_lock();
    int token = 0;
    uint32_t free_slot = READWATCH_HOST_SPANS;
    for (uint32_t i = 0; i < READWATCH_HOST_SPANS; i++)
        if (!g_rw_host_spans[i].active) {
            free_slot = i;
            break;
        }
    if (free_slot < READWATCH_HOST_SPANS) {
        g_rw_host_spans[free_slot].addr = addr;
        g_rw_host_spans[free_slot].size = size;
        g_rw_host_spans[free_slot].active = 1;
        token = (int)free_slot + 1;
    } else {
        g_rw_host_overflow++;
        token = -1;
    }
    const uint64_t first = addr >> 12;
    const uint64_t last = (end - 1) >> 12;
    int overlap = 0;
    for (uint64_t page = first;; page++) {
        RwPage* p = page_find(page);
        if (p) {
            int page_overlap = 0;
            for (uint16_t k = 0; k < p->refs; k++) {
                RwWatch* w = &g_rw_watches[p->entries[k]];
                if (w->open && watch_overlaps_range(w, addr, end)) {
                    page_overlap = 1;
                    break;
                }
            }
            if (page_overlap) overlap = 1;
            if (p->armed) {
                if (page_overlap)
                    p->rearm = 0;
                else {
                    blind_add(READWATCH_BLIND_HOST);
                    blind_site_add(READWATCH_BLIND_HOST, is_write, 0, site, addr);
                    p->rearm = 1;
                }
            }
            page_disarm(p);
        }
        if (page == last) break;
    }
    if (overlap) {
        if (is_write)
            g_rw.os_w++;
        else
            g_rw.os_r++;
        os_site_add(site, is_write, addr);
    }
    rw_unlock();
    return token;
}

void readwatch_host_end(int token) {
    if (!token) return;
    const int saved_errno = errno;
#if RW_REAL_WIN32
    const DWORD saved_last_error = GetLastError();
#endif
    uint64_t addr = 0, size = 0;
    int active = 0;
    rw_lock();
    if (token == -1) {
        if (g_rw_host_overflow) g_rw_host_overflow--;
    } else if (token > 0 && token <= (int)READWATCH_HOST_SPANS) {
        RwHostSpan* s = &g_rw_host_spans[token - 1];
        if (s->active) {
            addr = s->addr;
            size = s->size;
            s->addr = 0;
            s->size = 0;
            s->active = 0;
            active = 1;
        }
    }
    if (active && g_readwatch_on) {
        const uint64_t end = addr + size;
        const uint64_t first = addr >> 12;
        const uint64_t last = (end - 1) >> 12;
        for (uint64_t page = first;; page++) {
            RwPage* p = page_find(page);
            if (p && p->refs && p->rearm) page_arm(p);
            if (page == last) break;
        }
    }
    rw_unlock();
    errno = saved_errno;
#if RW_REAL_WIN32
    SetLastError(saved_last_error);
#endif
}

void readwatch_unmapped(unsigned pages) {
    if (!g_readwatch_on) return;
    rw_lock();
    g_rw.unmapped += pages;
    rw_unlock();
}

/* Gives the pages of [first, last] to a landing. Caller holds rw_lock. */
static void rw_pause_pages(uint64_t first, uint64_t last) {
    for (uint64_t page = first;; page++) {
        RwPage* p = page_find(page);
        if (p) {
            if (!p->paused && p->armed) {
                page_disarm(p);
                p->rearm = 1;
            }
            p->paused++;
        }
        if (page == last) break;
    }
}

/* Whether an unpaused page of [first, last] holds an open watch over [addr, end). Caller holds rw_lock. */
static int rw_copy_overlaps(uint64_t addr, uint64_t end, uint64_t first, uint64_t last) {
    for (uint64_t page = first;; page++) {
        RwPage* p = page_find(page);
        if (p && !p->paused) {
            for (uint16_t k = 0; k < p->refs; k++) {
                RwWatch* w = &g_rw_watches[p->entries[k]];
                if (w->open && watch_overlaps_range(w, addr, end)) return 1;
            }
        }
        if (page == last) break;
    }
    return 0;
}

void readwatch_copy_begin(uint64_t addr, uint64_t size, int is_write, const char* site) {
#if SNX_ASAGIRI_WATCH
    own_watch_acquire(addr, size);
#endif
    if (!g_readwatch_on || !size) return;
    const uint64_t end = addr + size;
    if (end < addr) return;
    const uint64_t first = addr >> 12;
    const uint64_t last = (end - 1) >> 12;
    rw_lock();
    if (rw_copy_overlaps(addr, end, first, last)) {
        if (is_write)
            g_rw.os_w++;
        else
            g_rw.os_r++;
        os_site_add(site, is_write, addr);
    }
    rw_pause_pages(first, last);
    rw_unlock();
}

void readwatch_runtime_begin(uint64_t addr, uint64_t size) {
#if SNX_ASAGIRI_WATCH
    own_watch_acquire(addr, size);
#endif
    if (!g_readwatch_on || !size) return;
    const uint64_t end = addr + size;
    if (end < addr) return;
    const uint64_t first = addr >> 12;
    const uint64_t last = (end - 1) >> 12;
    rw_lock();
    rw_pause_pages(first, last);
    rw_unlock();
}

void readwatch_runtime_end(uint64_t addr, uint64_t size) {
    if (!g_readwatch_on || !size) return;
    const uint64_t end = addr + size;
    if (end < addr) return;
    const uint64_t first = addr >> 12;
    const uint64_t last = (end - 1) >> 12;
    int bad = 0;
    uint64_t bad_page = 0;
    rw_lock();
    for (uint64_t page = first;; page++) {
        RwPage* p = page_find(page);
        if (p) {
            if (!p->paused) {
                if (!bad) {
                    bad = 1;
                    bad_page = page;
                }
            } else if (--p->paused == 0) {
                if (!p->refs) {
                    page_disarm(p);
                    page_remove(page);
                } else if (p->rearm) {
                    page_arm(p);
                }
            }
        }
        if (page == last) break;
    }
    rw_unlock();
    if (bad) LOG("perf-read: runtime end of page %llu has no begin\n", (unsigned long long)bad_page);
}

static void site_add(uint64_t rip, int is_write, int state, int runtime, uint64_t addr) {
    for (uint32_t i = 0; i < READWATCH_SITES; i++) {
        RwSite* s = &g_rw_sites[i];
        if (!s->used) continue;
        if (s->rip == rip && s->is_write == (uint8_t)is_write && s->state == (uint8_t)state &&
            s->runtime == (uint8_t)runtime) {
            s->count++;
            return;
        }
    }
    if (runtime) {
        unsigned used = 0;
        for (uint32_t i = 0; i < READWATCH_SITES; i++)
            if (g_rw_sites[i].used && g_rw_sites[i].runtime) used++;
        if (used >= READWATCH_RT_SITES) {
            g_rw.sites_lost++;
            return;
        }
    }
    for (uint32_t i = 0; i < READWATCH_SITES; i++) {
        RwSite* s = &g_rw_sites[i];
        if (s->used) continue;
        s->used = 1;
        s->rip = rip;
        s->first_addr = addr;
        s->count = 1;
        s->is_write = (uint8_t)is_write;
        s->runtime = (uint8_t)runtime;
        s->state = (uint8_t)state;
        return;
    }
    g_rw.sites_lost++;
}

/* Ask for a single step that re-guards a shared page after the faulting instruction. Caller holds rw_lock. */
static ReadWatchFault step_request(RwPage* p, uint64_t page, uint64_t addr, int is_write, uint64_t rip) {
    const int step_limited = g_readwatch_on != 2; /* level 2 has no page step limit */
    if ((!step_limited || p->steps < READWATCH_STEPS_PER_PAGE) && g_step_count < READWATCH_STEP_PAGES) {
        if (step_limited) p->steps++;
        g_step_pages[g_step_count++] = page;
        return RW_FAULT_STEP;
    }
    const unsigned cause =
        step_limited && p->steps >= READWATCH_STEPS_PER_PAGE ? READWATCH_BLIND_STEP : READWATCH_BLIND_POOL;
    blind_add(cause);
    blind_site_add(cause, is_write, rip, NULL, addr);
    return RW_FAULT_DONE;
}

ReadWatchFault readwatch_fault(uint64_t addr, int is_write, int runtime, uint64_t rip) {
    if (!g_readwatch_on) return RW_FAULT_NOT_OURS;
    const uint64_t page = addr >> 12;
    rw_lock();
    RwPage* p = page_find(page);
    if (!p) {
        g_rw.stray++;
        rw_unlock();
        return RW_FAULT_DONE;
    }
    if (p->armed) {
        readwatch_disarm_page(page);
        p->armed = 0;
    }
    p->rearm = 0;
    RwWatch* holder = NULL;
    for (uint16_t k = 0; k < p->refs; k++) {
        RwWatch* w = &g_rw_watches[p->entries[k]];
        if (w->open && watch_contains(w, addr)) {
            holder = w;
            break;
        }
    }
    if (runtime) {
        g_rw.rt++;
        g_rw.blind_rt++;
        blind_site_add(READWATCH_BLIND_RT, is_write, rip, NULL, addr);
        if (holder) site_add(rip, is_write, holder->state, 1, addr);
        rw_unlock();
        return RW_FAULT_DONE;
    }
    if (holder) {
        if (is_write) {
            if (holder->state == READWATCH_STALE)
                g_rw.w_stale++;
            else
                g_rw.w_held++;
        } else {
            if (holder->state == READWATCH_STALE)
                g_rw.r_stale++;
            else
                g_rw.r_held++;
        }
        site_add(rip, is_write, holder->state, 0, addr);
        rw_unlock();
        return RW_FAULT_DONE;
    }
    g_rw.shared++;
    const ReadWatchFault fault = step_request(p, page, addr, is_write, rip);
    rw_unlock();
    return fault;
}

int readwatch_step(void) {
    if (!g_readwatch_on || !g_step_count) return 0;
    rw_lock();
    const unsigned count = g_step_count;
    for (unsigned i = 0; i < count; i++) {
        RwPage* p = page_find(g_step_pages[i]);
        if (!p || !p->refs) continue;
        page_arm(p);
    }
    g_step_count = 0;
    rw_unlock();
    return 1;
}

typedef struct RwSnapshot {
    ReadWatchCounts c;
    RwSite sites[READWATCH_SITES];
    unsigned nsites;
    RwHostSite hosts[READWATCH_OS_SITES];
    unsigned nhosts;
    RwBlindSite blinds[READWATCH_BLIND_SITES];
    unsigned nblinds;
} RwSnapshot;

static void rw_fill_counts(ReadWatchCounts* out) {
    out->r_held = g_rw.r_held;
    out->r_stale = g_rw.r_stale;
    out->w_held = g_rw.w_held;
    out->w_stale = g_rw.w_stale;
    out->rt = g_rw.rt;
    out->shared = g_rw.shared;
    out->blind = g_rw.blind;
    out->blind_rt = g_rw.blind_rt;
    out->blind_host = g_rw.blind_host;
    out->blind_step = g_rw.blind_step;
    out->blind_pool = g_rw.blind_pool;
    out->os_r = g_rw.os_r;
    out->os_w = g_rw.os_w;
    out->stray = g_rw.stray;
    out->unmapped = g_rw.unmapped;
    out->lost = g_rw.lost;
    out->arm_failed = g_rw.arm_failed;
    out->sites_lost = g_rw.sites_lost;
    out->blind_sites_lost = g_rw.blind_sites_lost;
    out->asked = g_rw.asked;
    for (uint32_t i = 0; i < READWATCH_WATCHES; i++) {
        if (!g_rw_watches[i].open) continue;
        if (g_rw_watches[i].state == READWATCH_STALE)
            out->watches_stale++;
        else
            out->watches_held++;
    }
    for (uint32_t i = 0; i < READWATCH_PAGES; i++) {
        const RwPage* p = &g_rw_pages[i];
        if (p->page == RW_PAGE_EMPTY) continue;
        out->pages++;
        if (p->armed) out->armed++;
    }
    for (uint32_t i = 0; i < READWATCH_SITES; i++)
        if (g_rw_sites[i].used) out->sites++;
}

static void rw_snapshot(RwSnapshot* snap) {
    memset(snap, 0, sizeof *snap);
    rw_lock();
    rw_fill_counts(&snap->c);
    for (uint32_t i = 0; i < READWATCH_SITES; i++) {
        const RwSite* s = &g_rw_sites[i];
        if (!s->used) continue;
        if (s->count) snap->sites[snap->nsites++] = *s;
    }
    for (uint32_t i = 0; i < READWATCH_OS_SITES; i++) {
        const RwHostSite* h = &g_rw_os_sites[i];
        if (!h->used) continue;
        if (h->count) snap->hosts[snap->nhosts++] = *h;
    }
    for (uint32_t i = 0; i < READWATCH_BLIND_SITES; i++) {
        const RwBlindSite* b = &g_rw_blind_sites[i];
        if (!b->used) continue;
        if (b->count) snap->blinds[snap->nblinds++] = *b;
    }
    memset(g_rw_sites, 0, sizeof g_rw_sites);
    memset(g_rw_os_sites, 0, sizeof g_rw_os_sites);
    memset(g_rw_blind_sites, 0, sizeof g_rw_blind_sites);
    memset(&g_rw, 0, sizeof g_rw);
    rw_unlock();
}

void readwatch_counts(ReadWatchCounts* out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    rw_lock();
    rw_fill_counts(out);
    rw_unlock();
}

unsigned readwatch_sites(ReadWatchSiteInfo* out, unsigned max) {
    if (!out || !max) return 0;
    unsigned n = 0;
    rw_lock();
    for (uint32_t i = 0; i < READWATCH_SITES && n < max; i++) {
        const RwSite* s = &g_rw_sites[i];
        if (!s->used) continue;
        out[n].rip = s->rip;
        out[n].first_addr = s->first_addr;
        out[n].count = s->count;
        out[n].is_write = s->is_write;
        out[n].runtime = s->runtime;
        out[n].state = s->state;
        n++;
    }
    rw_unlock();
    return n;
}

unsigned readwatch_blind_sites(ReadWatchBlindSite* out, unsigned max) {
    if (!out || !max) return 0;
    unsigned n = 0;
    rw_lock();
    for (uint32_t i = 0; i < READWATCH_BLIND_SITES && n < max; i++) {
        const RwBlindSite* b = &g_rw_blind_sites[i];
        if (!b->used) continue;
        out[n].rip = b->rip;
        out[n].first_addr = b->first_addr;
        out[n].count = b->count;
        out[n].cause = b->cause;
        out[n].is_write = b->is_write;
        out[n].site = b->site;
        n++;
    }
    rw_unlock();
    return n;
}

void readwatch_reset(void) {
    rw_lock();
    for (uint32_t i = 0; i < READWATCH_PAGES; i++) {
        RwPage* p = &g_rw_pages[i];
        if (p->page != RW_PAGE_EMPTY) page_disarm(p);
        p->page = RW_PAGE_EMPTY;
        p->refs = 0;
        p->paused = 0;
        p->armed = 0;
        p->rearm = 0;
        p->steps = 0;
    }
    memset(g_rw_watches, 0, sizeof g_rw_watches);
    memset(g_rw_sites, 0, sizeof g_rw_sites);
    memset(g_rw_os_sites, 0, sizeof g_rw_os_sites);
    memset(g_rw_blind_sites, 0, sizeof g_rw_blind_sites);
    memset(g_rw_host_spans, 0, sizeof g_rw_host_spans);
    g_rw_host_overflow = 0;
    memset(&g_rw, 0, sizeof g_rw);
    g_rw_page_count = 0;
    g_rw_watch_hint = 0;
    g_rw_window_start = 0;
    g_rw_window_set = 0;
    g_step_count = 0;
    rw_unlock();
}

int readwatch_window_due(uint64_t now_ns) {
    if (!g_rw_window_set) {
        g_rw_window_set = 1;
        g_rw_window_start = now_ns;
        return 0;
    }
    if (now_ns - g_rw_window_start < READWATCH_WINDOW_NS) return 0;
    g_rw_window_start = now_ns;
    return 1;
}

static size_t line_add(char* out, size_t size, size_t used, const char* fmt, ...) {
    if (used + 1 >= size) return used;
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(out + used, size - used, fmt, ap);
    va_end(ap);
    if (n < 0) return used;
    if ((size_t)n >= size - used) return size - 1;
    return used + (size_t)n;
}

static size_t format_main(char* out, size_t size, const ReadWatchCounts* c) {
    if (!out || size < 1) return 0;
    out[0] = 0;
    size_t used = 0;
    used = line_add(out, size, used,
                    "perf-read: watches=%llu/%llu pages=%llu armed=%llu asked=%llu arm_failed=%llu r=%llu/%llu "
                    "w=%llu/%llu rt=%llu shared=%llu blind=%llu blind_rt=%llu os_r=%llu os_w=%llu stray=%llu "
                    "unmapped=%llu lost=%llu sites_lost=%llu blind_host=%llu blind_step=%llu blind_pool=%llu "
                    "blind_sites_lost=%llu",
                    (unsigned long long)c->watches_held, (unsigned long long)c->watches_stale,
                    (unsigned long long)c->pages, (unsigned long long)c->armed, (unsigned long long)c->asked,
                    (unsigned long long)c->arm_failed, (unsigned long long)c->r_held, (unsigned long long)c->r_stale,
                    (unsigned long long)c->w_held, (unsigned long long)c->w_stale, (unsigned long long)c->rt,
                    (unsigned long long)c->shared, (unsigned long long)c->blind, (unsigned long long)c->blind_rt,
                    (unsigned long long)c->os_r, (unsigned long long)c->os_w, (unsigned long long)c->stray,
                    (unsigned long long)c->unmapped, (unsigned long long)c->lost,
                    (unsigned long long)c->sites_lost, (unsigned long long)c->blind_host,
                    (unsigned long long)c->blind_step, (unsigned long long)c->blind_pool,
                    (unsigned long long)c->blind_sites_lost);
    return used;
}

size_t readwatch_line(char* out, size_t size) {
    if (!out || size < 1) return 0;
    RwSnapshot snap;
    rw_snapshot(&snap);
    return format_main(out, size, &snap.c);
}

#if RW_REAL_WIN32
/* Site names are resolved at the print only, outside the lock: module file name and offset from the raw RIP. */
static int rw_resolve_site(uint64_t rip, char* name, size_t name_size, uint64_t* offset) {
    HMODULE module = NULL;
    wchar_t path[RW_PATH_CHARS];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(void*)(uintptr_t)rip, &module) ||
        !module)
        return 0;
    const DWORD n = GetModuleFileNameW(module, path, (DWORD)(sizeof path / sizeof path[0]));
    if (!n || n >= (DWORD)(sizeof path / sizeof path[0])) return 0;
    DWORD i = n;
    while (i > 0 && path[i - 1] != L'\\' && path[i - 1] != L'/') i--;
    if (WideCharToMultiByte(CP_UTF8, 0, path + i, -1, name, (int)name_size, NULL, NULL) <= 0) return 0;
    *offset = rip - (uint64_t)(uintptr_t)module;
    return 1;
}
#else
static int rw_resolve_site(uint64_t rip, char* name, size_t name_size, uint64_t* offset) {
    (void)rip;
    (void)name;
    (void)name_size;
    (void)offset;
    return 0;
}
#endif

/* The place of one site line: the host call name or the module and offset of the raw RIP. */
static void rw_format_place(uint64_t rip, const char* host_site, char* place, size_t size) {
    if (!place || !size) return;
    if (host_site) {
        snprintf(place, size, "%s", host_site);
        return;
    }
    char module[RW_NAME_CHARS];
    uint64_t offset = 0;
    if (rw_resolve_site(rip, module, sizeof module, &offset))
        snprintf(place, size, "%s+0x%llx", module, (unsigned long long)offset);
    else
        snprintf(place, size, "?0x%llx", (unsigned long long)rip);
}

void readwatch_print(void) {
    RwSnapshot snap;
    rw_snapshot(&snap);
    char line[READWATCH_LINE_SIZE];
    format_main(line, sizeof line, &snap.c);
    LOG("%s\n", line);
    for (unsigned i = 0; i < snap.nsites; i++) {
        const RwSite* s = &snap.sites[i];
        char place[READWATCH_SITE_LINE_SIZE];
        rw_format_place(s->rip, NULL, place, sizeof place);
        LOG("perf-read-site: class=%s %c state=%s count=%llu at=%s guest=0x%llx\n", s->runtime ? "rt" : "guest",
            s->is_write ? 'w' : 'r', s->state == READWATCH_STALE ? "STALE" : "HELD",
            (unsigned long long)s->count, place, (unsigned long long)s->first_addr);
    }
    for (unsigned i = 0; i < snap.nhosts; i++) {
        const RwHostSite* h = &snap.hosts[i];
        LOG("perf-read-site: class=os %c state=- count=%llu at=%s guest=0x%llx\n", h->is_write ? 'w' : 'r',
            (unsigned long long)h->count, h->site, (unsigned long long)h->first_addr);
    }
    for (unsigned i = 0; i < snap.nblinds; i++) {
        const RwBlindSite* b = &snap.blinds[i];
        char place[READWATCH_SITE_LINE_SIZE];
        rw_format_place(b->rip, b->cause == READWATCH_BLIND_HOST ? b->site : NULL, place, sizeof place);
        LOG("perf-read-blind: cause=%s %c count=%llu at=%s guest=0x%llx\n", g_rw_blind_names[b->cause],
            b->is_write ? 'w' : 'r', (unsigned long long)b->count, place, (unsigned long long)b->first_addr);
    }
}

void readwatch_present(void) {
    if (!g_readwatch_on) return;
    if (!readwatch_window_due(plat_ns())) return;
    readwatch_print();
}

void readwatch_exit(void) {
    if (!g_readwatch_on) return;
    readwatch_print();
}

#if RW_REAL_WIN32
static PVOID g_rw_veh;
static int g_rw_veh_tried;
static uint64_t g_rw_image_lo;
static uint64_t g_rw_image_hi;
#if defined(SNX_READWATCH_TEST_WIN32)
static unsigned g_rw_test_veh_adds;
unsigned readwatch_test_veh_adds(void) { return g_rw_test_veh_adds; }
#endif
#if defined(SNX_READWATCH_TEST_WIN32)
extern unsigned char* g_readwatch_test_mem;
extern uint64_t g_readwatch_test_size;
extern __thread int g_readwatch_test_guest;
static void* rw_guest_base(uint64_t* size) {
    *size = g_readwatch_test_size;
    return g_readwatch_test_mem;
}
static int rw_is_runtime(void) { return !g_readwatch_test_guest; }
#else
static void* rw_guest_base(uint64_t* size) {
    *size = AS_SIZE;
    return g_mem;
}
static int rw_is_runtime(void) { return tls_thread == NULL; }
#endif

/* The main program image range, read once from its PE header. */
static void rw_image_range(void) {
    if (g_rw_image_lo) return;
    HMODULE module = GetModuleHandleW(NULL);
    if (!module) return;
    const unsigned char* base = (const unsigned char*)(uintptr_t)module;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    const uint32_t size = nt->OptionalHeader.SizeOfImage;
    if (!size) return;
    g_rw_image_lo = (uint64_t)(uintptr_t)base;
    g_rw_image_hi = g_rw_image_lo + size;
}
/* The first frame in the main image from a copy of a runtime fault's context. */
static uint64_t rw_unwind_rip(const CONTEXT* fault) {
    const uint64_t fault_rip = (uint64_t)fault->Rip;
    if (!g_rw_image_lo || !g_rw_image_hi) return fault_rip;
    CONTEXT ctx = *fault;
    for (unsigned i = 0; i < READWATCH_UNWIND_FRAMES; i++) {
        const uint64_t rip = (uint64_t)ctx.Rip;
        if (!rip) return fault_rip;
        if (rip >= g_rw_image_lo && rip < g_rw_image_hi) return rip;
        if (i + 1 == READWATCH_UNWIND_FRAMES) break;
        DWORD64 image = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry((DWORD64)rip, &image, NULL);
        if (!fn) {
            if (i != 0 || !ctx.Rsp) return fault_rip;
            const uint64_t ret = *(const uint64_t*)(uintptr_t)ctx.Rsp;
            if (!ret) return fault_rip;
            ctx.Rip = (DWORD64)ret;
            ctx.Rsp += sizeof(uint64_t);
            continue;
        }
        PVOID handler_data = NULL;
        DWORD64 frame = 0;
        (void)RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, (DWORD64)rip, fn, &ctx, &handler_data, &frame, NULL);
    }
    return fault_rip;
}

/* The host pointer of one guest CPU page; guest memory is base + the guest CPU address. */
static void* rw_host_page(uint64_t page) {
    uint64_t size = 0;
    unsigned char* const base = (unsigned char*)rw_guest_base(&size);
    (void)size;
    return base + (page << 12);
}

int readwatch_arm_page(uint64_t page) {
    MEMORY_BASIC_INFORMATION mbi;
    void* const host = rw_host_page(page);
    if (VirtualQuery(host, &mbi, sizeof mbi) != sizeof mbi) return 0;
    DWORD old = 0;
    if (!VirtualProtect(host, READWATCH_PAGE_SIZE, mbi.Protect | PAGE_GUARD, &old)) return 0;
    return 1;
}
void readwatch_disarm_page(uint64_t page) {
    MEMORY_BASIC_INFORMATION mbi;
    void* const host = rw_host_page(page);
    if (VirtualQuery(host, &mbi, sizeof mbi) != sizeof mbi) return;
    if (!(mbi.Protect & PAGE_GUARD)) return;
    DWORD old = 0;
    (void)VirtualProtect(host, READWATCH_PAGE_SIZE, mbi.Protect & ~((DWORD)PAGE_GUARD), &old);
}

static LONG CALLBACK readwatch_handler(EXCEPTION_POINTERS* info) {
    if (!info || !info->ExceptionRecord || !info->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (!g_readwatch_on) return EXCEPTION_CONTINUE_SEARCH;
    const EXCEPTION_RECORD* const r = info->ExceptionRecord;
    if (r->ExceptionCode == STATUS_GUARD_PAGE_VIOLATION) {
        if (r->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
        uint64_t size = 0;
        const uint64_t mem = (uint64_t)(uintptr_t)rw_guest_base(&size);
        if (!mem) return EXCEPTION_CONTINUE_SEARCH;
        const uint64_t host = (uint64_t)r->ExceptionInformation[1];
        if (host < mem || host - mem >= size) return EXCEPTION_CONTINUE_SEARCH;
        const int is_write = r->ExceptionInformation[0] == 1;
        const int runtime = rw_is_runtime();
        const uint64_t fault_rip = (uint64_t)info->ContextRecord->Rip;
        const uint64_t rip = runtime ? rw_unwind_rip(info->ContextRecord) : fault_rip;
        const ReadWatchFault fault = readwatch_fault(host - mem, is_write, runtime, rip);
        if (fault == RW_FAULT_NOT_OURS) return EXCEPTION_CONTINUE_SEARCH;
        if (fault == RW_FAULT_STEP) info->ContextRecord->EFlags |= RW_TRAP_FLAG;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (r->ExceptionCode == STATUS_SINGLE_STEP) {
        if (readwatch_step()) {
            info->ContextRecord->EFlags &= ~(DWORD)RW_TRAP_FLAG;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void readwatch_start(int on) {
    if (!on) return;
    readwatch_reset();
    if (!g_rw_veh_tried) {
        g_rw_veh_tried = 1;
        rw_image_range();
        g_rw_veh = AddVectoredExceptionHandler(1, readwatch_handler);
        if (!g_rw_veh) {
            LOG("perf-read: handler registration failed, the probe stays off\n");
        } else {
#if defined(SNX_READWATCH_TEST_WIN32)
            g_rw_test_veh_adds++;
#endif
        }
    }
    g_readwatch_on = g_rw_veh ? (on == 2 ? 2 : 1) : 0;
}
#elif defined(SNX_READWATCH_TEST)
#ifndef SNX_READWATCH_TEST_FAKE /* the host test supplies its own page backend */
int readwatch_arm_page(uint64_t page) {
    (void)page;
    return 1;
}
void readwatch_disarm_page(uint64_t page) { (void)page; }
#endif
void readwatch_start(int on) {
    readwatch_reset();
    g_readwatch_on = on == 2 ? 2 : on ? 1 : 0;
}
#else
int readwatch_arm_page(uint64_t page) {
    (void)page;
    return 1;
}
void readwatch_disarm_page(uint64_t page) { (void)page; }
void readwatch_start(int on) {
    if (on) LOG("perf-read: page guards are not supported on this host, the probe stays off\n");
    g_readwatch_on = 0;
}
#endif
