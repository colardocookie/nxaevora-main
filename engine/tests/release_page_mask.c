/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include "nx/gpu/vk/release_page_mask.h"

static RelPageMask m;

static int candidate(void* ctx, const RelPmEntry* e, uint32_t off, uint32_t end) {
    (void)ctx;
    assert(e->head != REL_PM_NONE && e->count && off < end && end <= 4096);
    return 1;
}

static int hit(uint64_t cpu, uint64_t len) {
    return rel_pm_visit_runs(&m, &cpu, &len, 1, candidate, NULL);
}

static void add(uint16_t slot, uint64_t cpu, uint32_t len) {
    assert(rel_pm_add_slot(&m, slot, slot, 1, cpu, len) == REL_PM_MAPPED);
}

static void drop(uint16_t slot, uint64_t cpu, uint32_t len) {
    rel_pm_remove_slot(&m, slot, REL_PM_MAPPED, cpu, len);
    assert(m.slot_next[slot] == REL_PM_NONE && m.slot_prev[slot] == REL_PM_NONE);
}

static void check_parse(void) {
    const struct {
        const char* value;
        int enabled, bad;
    } cases[] = {{NULL, 0, 0}, {"", 0, 0}, {"0", 0, 0}, {"1", 1, 0}, {"2", 0, 1},
                 {"on", 0, 1}, {"01", 0, 1}, {"10", 0, 1}, {"1 ", 0, 1}, {"-1", 0, 1}};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        int bad = -1;
        assert(vk_release_mask_parse(cases[i].value, &bad) == cases[i].enabled && bad == cases[i].bad);
        assert(vk_release_mask_parse(cases[i].value, NULL) == cases[i].enabled);
    }
}

static void check_bits(void) {
    const uint64_t a = 0x40000;
    assert(rel_pm_add_slot(&m, 0, 0, 1, 0, 4) == REL_PM_UNTRACKED);
    assert(rel_pm_add_slot(&m, 1, 1, 1, a, 0) == REL_PM_UNTRACKED);
    assert(rel_pm_add_slot(&m, 2, 2, 1, a + 4095, 2) == REL_PM_UNTRACKED);
    assert(rel_pm_add_slot(&m, 3, 3, 0, a, 4) == REL_PM_UNTRACKED);
    assert(!m.used && m.total == 4 && m.untracked_count == 4 && m.untracked_max == 4);
    rel_pm_remove_slot(&m, 1, REL_PM_UNTRACKED, a, 0);
    assert(m.slot_next[2] == 0 && m.slot_prev[0] == 2);
    rel_pm_remove_slot(&m, 3, REL_PM_UNTRACKED, a, 4);
    assert(m.untracked_head == 2 && m.slot_prev[2] == REL_PM_NONE);
    rel_pm_remove_slot(&m, 0, REL_PM_UNTRACKED, 0, 4);
    rel_pm_remove_slot(&m, 2, REL_PM_UNTRACKED, a + 4095, 2);
    assert(!m.untracked_count && m.untracked_head == REL_PM_NONE);
    assert(!m.used && !m.total && !hit(a, 1));
    add(0, a + 15, 2);
    add(1, a + 19, 3);
    assert(m.live[0].head == 1 && m.slot_next[1] == 0 && m.slot_prev[0] == 1);
    assert(m.used == 1 && m.total == 2 && m.live[0].mask[0] == 3);
    assert(hit(a, 1) && hit(a + 31, 1) && !hit(a + 32, 1));
    drop(0, a + 15, 2);
    assert(!hit(a, 16) && hit(a + 16, 1) && m.total == 1);
    drop(1, a + 19, 3);
    assert(!m.used && !m.total);

    add(0, a + 1020, 8);
    add(1, a + 4092, 4);
    assert(m.live[0].mask[0] == (UINT64_C(1) << 63) && m.live[0].mask[1] == 1);
    assert(hit(a + 1008, 1) && hit(a + 1039, 1) && hit(a + 4095, 1));
    assert(!hit(a + 1040, 3040) && hit(a + 1040, 3041));
    assert(hit(1, 1u << 20) && !hit(a, 0) && !hit(a + 4096, 1));
    drop(0, a + 1020, 8);
    assert(!hit(a + 1023, 2) && hit(a, 4096));
    drop(1, a + 4092, 4);
    add(0, UINT64_MAX - 3, 4);
    assert(hit(UINT64_MAX, 1) && !hit(UINT64_MAX - 16, 1));
    drop(0, UINT64_MAX - 3, 4);
    assert(!m.used && !m.total);
}

static void check_index(void) {
    unsigned entries = 0;
    for (unsigned h = 0; h < REL_PM_HT_N; h++) {
        if (!m.ht[h]) continue;
        assert(m.ht[h] <= m.used);
        assert(rel_pm_ht_find(&m, m.live[m.ht[h] - 1].page) == h);
        entries++;
    }
    assert(entries == m.used);
}

static void check_collisions(void) {
    /* A cluster starting in the final bucket wraps around zero. */
    uint64_t a[4];
    for (uint64_t p = 1, n = 0; n < 4; p++) {
        assert(p < 100000);
        if (rel_pm_home(p) != REL_PM_HT_N - 1) continue;
        a[n] = (p << 12) + 16 * n;
        add((uint16_t)n, a[n], 4);
        n++;
    }
    add(4, a[3], 4);
    drop(1, a[1], 4); /* moves the two-reference bucket */
    check_index();
    assert(!hit(a[1], 4) && hit(a[3], 4) && !hit(a[3] - 16, 4));
    drop(0, a[0], 4);
    check_index();
    assert(hit(a[2], 4) && hit(a[3], 4));
    drop(3, a[3], 4);
    const uint32_t idx = m.ht[rel_pm_ht_find(&m, a[3] >> 12)] - 1u;
    assert(idx < m.used && m.live[idx].head == 4 && m.live[idx].count == 1);
    assert(m.cnt[idx][3] == 1 && hit(a[3], 4));
    drop(4, a[3], 4);
    drop(2, a[2], 4);
    check_index();
    assert(!m.used && !m.total);
}

static void check_capacity(void) {
    for (uint16_t s = 0; s < REL_PM_RQ_N; s++) add(s, (uint64_t)(s + 1) << 12, 4);
    assert(m.used == 1024 && m.pages_max == 1024 && m.total == 1024 && !m.untracked_count);
    assert(hit(4096, 1) && !hit(4096 + 16, 4080) && hit(4096 + 16, 4081));
    const uint64_t extra = (REL_PM_SLOTS + 1u) << 12;
    assert(!hit(extra, 1) && hit(0, 1u << 24) && !hit(extra, 1u << 24));
    assert(!hit(UINT64_MAX - 3, UINT64_MAX));
    for (uint16_t s = 0; s < REL_PM_RQ_N; s++) {
        const uint32_t h = rel_pm_ht_find(&m, s + 1);
        assert(m.ht[h] && m.live[m.ht[h] - 1].head == s);
        assert(hit((uint64_t)(s + 1) << 12, 4));
    }
    /* Remove middle slots first, then retire the surviving slots in FIFO order. */
    for (uint16_t s = 1; s < REL_PM_RQ_N; s += 3) {
        drop(s, (uint64_t)(s + 1) << 12, 4);
        check_index();
    }
    for (uint16_t s = 0; s < REL_PM_RQ_N; s++) {
        if (s % 3 == 1) continue;
        drop(s, (uint64_t)(s + 1) << 12, 4);
        check_index();
    }
    assert(!m.used && !m.total && !m.untracked_count);
    /* Force the defensive capacity check without linking a ring slot twice. */
    m.used = REL_PM_SLOTS;
    assert(rel_pm_add_slot(&m, 0, REL_PM_RQ_N, 1, extra, 4) == REL_PM_UNTRACKED);
    rel_pm_remove_slot(&m, 0, REL_PM_UNTRACKED, extra, 4);
    m.used = 0;
}

int main(void) {
    check_parse();
    check_bits();
    check_collisions();
    check_capacity();
    return 0;
}
