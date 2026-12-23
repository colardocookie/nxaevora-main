/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <assert.h>
#include <stdint.h>
#include <string.h>

#define REL_PM_RQ_N  1024u
#define REL_PM_SLOTS 1024u
#define REL_PM_HT_N  2048u /* twice the page capacity, indexed by the top 11 hash bits */
#define REL_PM_NONE  0xFFFFu
enum { REL_PM_MAPPED = 1, REL_PM_UNTRACKED = 2 };

typedef struct {
    uint64_t page;
    uint64_t mask[4]; /* one bit per 16-byte granule */
    uint16_t head, count;
} RelPmEntry;

typedef struct {
    RelPmEntry live[REL_PM_SLOTS];
    uint16_t cnt[REL_PM_SLOTS][256]; /* granule references parallel to live[] */
    uint16_t ht[REL_PM_HT_N];        /* 0 = empty, else live index + 1 */
    /* Links name queue slots, so moving a bucket never changes its list. */
    uint16_t slot_next[REL_PM_RQ_N], slot_prev[REL_PM_RQ_N];
    uint64_t slot_seq[REL_PM_RQ_N];
    uint16_t untracked_head, untracked_count;
    uint32_t used, total; /* active pages and all linked payloads, respectively */
    uint32_t pages_max, untracked_max;
    uint64_t stat_miss, stat_hit;
    uint8_t inited;
} RelPageMask;

static inline int vk_release_mask_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value || !*value || (value[0] == '0' && !value[1])) return 0;
    if (value[0] == '1' && !value[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

static inline uint32_t rel_pm_home(uint64_t page) {
    return (uint32_t)((page * 0x9E3779B97F4A7C15ull) >> 53) & (REL_PM_HT_N - 1u);
}

static inline uint32_t rel_pm_ht_find(const RelPageMask* m, uint64_t page) {
    uint32_t h = rel_pm_home(page);
    while (m->ht[h] && m->live[m->ht[h] - 1u].page != page) h = (h + 1u) & (REL_PM_HT_N - 1u);
    return h;
}

/* Remove page from ht[] via linear-probing backshift BEFORE overwriting live[idx]. */
static inline void rel_pm_ht_remove(RelPageMask* m, uint64_t page) {
    uint32_t i = rel_pm_ht_find(m, page);
    if (!m->ht[i]) return;
    m->ht[i] = 0;
    for (uint32_t j = (i + 1u) & (REL_PM_HT_N - 1u); m->ht[j]; j = (j + 1u) & (REL_PM_HT_N - 1u)) {
        const uint32_t k = rel_pm_home(m->live[m->ht[j] - 1u].page);
        if (i <= j ? i < k && k <= j : i < k || k <= j) continue;
        m->ht[i] = m->ht[j];
        m->ht[j] = 0;
        i = j;
    }
}

/* The index starts in zeroed storage. Initialize its sentinels on first use. */
static inline void rel_pm_init(RelPageMask* m) {
    m->untracked_head = REL_PM_NONE;
    memset(m->slot_next, 0xff, sizeof m->slot_next);
    memset(m->slot_prev, 0xff, sizeof m->slot_prev);
    m->inited = 1;
}

static inline void rel_pm_prepend(RelPageMask* m, uint16_t* head, uint16_t slot) {
    m->slot_next[slot] = *head;
    m->slot_prev[slot] = REL_PM_NONE;
    if (*head != REL_PM_NONE) m->slot_prev[*head] = slot;
    *head = slot;
}

static inline void rel_pm_unlink(RelPageMask* m, uint16_t* head, uint16_t slot) {
    const uint16_t prev = m->slot_prev[slot], next = m->slot_next[slot];
    if (prev == REL_PM_NONE)
        *head = next;
    else
        m->slot_next[prev] = next;
    if (next != REL_PM_NONE) m->slot_prev[next] = prev;
    m->slot_next[slot] = m->slot_prev[slot] = REL_PM_NONE;
}

static inline uint8_t rel_pm_add_slot(RelPageMask* m, uint16_t slot, uint64_t seq, int cpu_valid,
                                      uint64_t cpu, uint32_t len) {
    if (!m->inited) rel_pm_init(m);
    m->slot_seq[slot] = seq;
    m->total++;
    if (!cpu_valid || !cpu || !len || (cpu & 4095u) + len > 4096u || m->used == REL_PM_SLOTS) {
        rel_pm_prepend(m, &m->untracked_head, slot);
        if (++m->untracked_count > m->untracked_max) m->untracked_max = m->untracked_count;
        return REL_PM_UNTRACKED;
    }
    const uint64_t page = cpu >> 12;
    const uint32_t h = rel_pm_ht_find(m, page);
    if (!m->ht[h]) {
        const uint32_t idx = m->used++;
        m->live[idx] = (RelPmEntry){.page = page, .head = REL_PM_NONE, .count = 0};
        memset(m->cnt[idx], 0, sizeof m->cnt[idx]);
        m->ht[h] = (uint16_t)(idx + 1u);
        if (m->used > m->pages_max) m->pages_max = m->used;
    }
    const uint32_t idx = m->ht[h] - 1u;
    rel_pm_prepend(m, &m->live[idx].head, slot);
    m->live[idx].count++;
    const uint32_t g0 = (uint32_t)(cpu & 4095u) >> 4;
    const uint32_t g1 = (uint32_t)((cpu & 4095u) + len - 1u) >> 4;
    for (uint32_t g = g0; g <= g1; g++) {
        if (m->cnt[idx][g]++ == 0) m->live[idx].mask[g >> 6] |= 1ull << (g & 63u);
    }
    return REL_PM_MAPPED;
}

static inline void rel_pm_remove_slot(RelPageMask* m, uint16_t slot, uint8_t state, uint64_t cpu, uint32_t len) {
    m->total--;
    if (state == REL_PM_UNTRACKED) {
        rel_pm_unlink(m, &m->untracked_head, slot);
        m->untracked_count--;
        return;
    }
    const uint64_t page = cpu >> 12;
    const uint32_t idx = m->ht[rel_pm_ht_find(m, page)] - 1u;
    rel_pm_unlink(m, &m->live[idx].head, slot);
    const uint32_t g0 = (uint32_t)(cpu & 4095u) >> 4;
    const uint32_t g1 = (uint32_t)((cpu & 4095u) + len - 1u) >> 4;
    for (uint32_t g = g0; g <= g1; g++) {
        if (--m->cnt[idx][g] == 0) m->live[idx].mask[g >> 6] &= ~(1ull << (g & 63u));
    }
    if (--m->live[idx].count == 0) {
        assert(m->live[idx].head == REL_PM_NONE);
        assert(!(m->live[idx].mask[0] | m->live[idx].mask[1] | m->live[idx].mask[2] | m->live[idx].mask[3]));
        const uint32_t last = m->used - 1u;
        rel_pm_ht_remove(m, page);
        if (idx != last) {
            m->live[idx] = m->live[last];
            memcpy(m->cnt[idx], m->cnt[last], sizeof m->cnt[0]);
            const uint32_t hlast = rel_pm_ht_find(m, m->live[idx].page);
            m->ht[hlast] = (uint16_t)(idx + 1u);
        }
        m->used--;
    }
}

/* Nonzero if byte span [off, end) (0 <= off < end <= 4096) overlaps any set 16B granule bit in e. */
static inline int rel_pm_hit_page_range(const RelPmEntry* e, uint32_t off, uint32_t end) {
    const uint32_t g0 = off >> 4, g1 = (end - 1u) >> 4;
    const uint32_t w0 = g0 >> 6, w1 = g1 >> 6;
    for (uint32_t w = w0; w <= w1; w++) {
        const uint32_t lo = w == w0 ? (g0 & 63u) : 0u;
        const uint32_t hi = w == w1 ? (g1 & 63u) : 63u;
        const uint64_t bits = (~0ull >> (63u - (hi - lo))) << lo;
        if (e->mask[w] & bits) return 1;
    }
    return 0;
}

/* Visit only candidate page ranges. A nonzero callback result ends the search
   when any overlap suffices. A newest-match search can keep visiting pages. */
typedef int (*RelPmVisit)(void* ctx, const RelPmEntry* e, uint32_t off, uint32_t end);

static inline int rel_pm_visit_runs(const RelPageMask* m, const uint64_t* run_cpu, const uint64_t* run_len,
                                    uint32_t nruns, RelPmVisit visit, void* ctx) {
    if (!m->used || !nruns) return 0;
    if (m->used > 16u) {
        uint64_t qpages = 0;
        for (uint32_t k = 0; k < nruns; k++) {
            if (!run_len[k]) continue;
            if (run_len[k] - 1u > UINT64_MAX - run_cpu[k]) {
                qpages = m->used + 1u; /* use the subtraction-based scan at the address limit */
                break;
            }
            const uint64_t first = run_cpu[k] >> 12;
            const uint64_t last = (run_cpu[k] + run_len[k] - 1u) >> 12;
            qpages += last - first + 1u;
            if (qpages > m->used) break;
        }
        if (qpages <= m->used) {
            for (uint32_t k = 0; k < nruns; k++) {
                uint64_t at = run_cpu[k], rem = run_len[k];
                while (rem) {
                    const uint32_t off = (uint32_t)(at & 4095u);
                    uint32_t chunk = 4096u - off;
                    if ((uint64_t)chunk > rem) chunk = (uint32_t)rem;
                    const uint32_t h = rel_pm_ht_find(m, at >> 12);
                    if (m->ht[h]) {
                        const RelPmEntry* e = &m->live[m->ht[h] - 1u];
                        if (rel_pm_hit_page_range(e, off, off + chunk) && visit(ctx, e, off, off + chunk)) return 1;
                    }
                    at += chunk;
                    rem -= chunk;
                }
            }
            return 0;
        }
    }
    for (uint32_t p = 0; p < m->used; p++) {
        const RelPmEntry* e = &m->live[p];
        const uint64_t pbase = e->page << 12;
        for (uint32_t k = 0; k < nruns; k++) {
            const uint64_t r0 = run_cpu[k], rlen = run_len[k];
            if (!rlen) continue;
            if (r0 >= pbase ? r0 - pbase >= 4096ull : pbase - r0 >= rlen) continue;
            const uint32_t off = r0 > pbase ? (uint32_t)(r0 - pbase) : 0u;
            const uint64_t avail = r0 > pbase ? rlen : rlen - (pbase - r0);
            const uint32_t end = avail >= 4096ull - off ? 4096u : off + (uint32_t)avail;
            if (rel_pm_hit_page_range(e, off, end) && visit(ctx, e, off, end)) return 1;
        }
    }
    return 0;
}
