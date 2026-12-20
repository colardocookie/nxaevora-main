/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>
#include <string.h>

#define REL_PM_SLOTS 128u /* max distinct active 4 KiB guest pages tracked */
#define REL_PM_HT_N  256u /* open-addressing table (>= 2 * REL_PM_SLOTS, power of 2) */

typedef struct {
    uint64_t page;    /* guest CPU page number (cpu >> 12) */
    uint64_t mask[4]; /* bit g (0..255) set iff any tracked payload covers [g*16, g*16+15] */
} RelPmEntry;

typedef struct {
    RelPmEntry live[REL_PM_SLOTS];   /* compact active pages [0..used): hot lookup scans this */
    uint16_t cnt[REL_PM_SLOTS][256]; /* per-16B-granule refcounts parallel to live[] (RQ_N=1024 << 65535) */
    uint16_t ht[REL_PM_HT_N];        /* 0 = empty, else (live index + 1) */
    uint32_t used;                   /* active page count in live[0..used) */
    uint32_t tracked;                /* active payloads currently represented in live[] */
} RelPageMask;

static inline int vk_release_mask_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value || !*value || (value[0] == '0' && !value[1])) return 0;
    if (value[0] == '1' && !value[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

static inline uint32_t rel_pm_home(uint64_t page) {
    return (uint32_t)((page * 0x9E3779B97F4A7C15ull) >> 56) & (REL_PM_HT_N - 1u);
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

/* Track a single-page mapped payload [cpu, cpu + len). Returns 1 if tracked, 0 on overflow/ineligible. */
static inline int rel_pm_add(RelPageMask* m, uint64_t cpu, uint32_t len) {
    if (!cpu || !len || (cpu & 4095u) + len > 4096u) return 0;
    const uint64_t page = cpu >> 12;
    const uint32_t h = rel_pm_ht_find(m, page);
    uint32_t idx;
    if (m->ht[h]) {
        idx = (uint32_t)m->ht[h] - 1u;
    } else {
        if (m->used == REL_PM_SLOTS) return 0;
        idx = m->used++;
        m->live[idx].page = page;
        memset(m->live[idx].mask, 0, sizeof m->live[idx].mask);
        memset(m->cnt[idx], 0, sizeof m->cnt[idx]);
        m->ht[h] = (uint16_t)(idx + 1u);
    }
    const uint32_t g0 = (uint32_t)(cpu & 4095u) >> 4;
    const uint32_t g1 = (uint32_t)((cpu & 4095u) + len - 1u) >> 4;
    for (uint32_t g = g0; g <= g1; g++) {
        if (m->cnt[idx][g]++ == 0) m->live[idx].mask[g >> 6] |= 1ull << (g & 63u);
    }
    m->tracked++;
    return 1;
}

/* Untrack a previously tracked payload [cpu, cpu + len). */
static inline void rel_pm_remove(RelPageMask* m, uint64_t cpu, uint32_t len) {
    const uint64_t page = cpu >> 12;
    const uint32_t h = rel_pm_ht_find(m, page);
    if (!m->ht[h]) return;
    const uint32_t idx = (uint32_t)m->ht[h] - 1u;
    const uint32_t g0 = (uint32_t)(cpu & 4095u) >> 4;
    const uint32_t g1 = (uint32_t)((cpu & 4095u) + len - 1u) >> 4;
    for (uint32_t g = g0; g <= g1; g++) {
        if (m->cnt[idx][g] && --m->cnt[idx][g] == 0) m->live[idx].mask[g >> 6] &= ~(1ull << (g & 63u));
    }
    m->tracked--;
    if ((m->live[idx].mask[0] | m->live[idx].mask[1] | m->live[idx].mask[2] | m->live[idx].mask[3]) == 0) {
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

/* Nonzero if any run [run_cpu[k], run_cpu[k] + run_len[k]) hits a tracked 16B granule.
   O(min(active_pages, query_pages)) across both tiny 32B probes and 1 MB VBOs. */
static inline int rel_pm_hit_runs(const RelPageMask* m, const uint64_t* run_cpu, const uint64_t* run_len,
                                  uint32_t nruns) {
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
                    if (m->ht[h] && rel_pm_hit_page_range(&m->live[m->ht[h] - 1u], off, off + chunk)) return 1;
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
            if (rel_pm_hit_page_range(e, off, end)) return 1;
        }
    }
    return 0;
}
