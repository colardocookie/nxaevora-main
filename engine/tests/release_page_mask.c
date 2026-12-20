/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include "nx/gpu/vk/release_page_mask.h"

static RelPageMask m;

static int hit(uint64_t cpu, uint64_t len) {
    return rel_pm_hit_runs(&m, &cpu, &len, 1);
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
    assert(!rel_pm_add(&m, 0, 4) && !rel_pm_add(&m, a, 0) && !rel_pm_add(&m, a + 4095, 2));
    assert(!m.used && !m.tracked && !hit(a, 1));
    assert(rel_pm_add(&m, a + 15, 2) && rel_pm_add(&m, a + 19, 3));
    assert(m.used == 1 && m.tracked == 2 && m.live[0].mask[0] == 3);
    assert(hit(a, 1) && hit(a + 31, 1) && !hit(a + 32, 1));
    rel_pm_remove(&m, a + 15, 2);
    assert(!hit(a, 16) && hit(a + 16, 1) && m.tracked == 1);
    rel_pm_remove(&m, a + 19, 3);
    assert(!m.used && !m.tracked);

    assert(rel_pm_add(&m, a + 1020, 8) && rel_pm_add(&m, a + 4092, 4));
    assert(m.live[0].mask[0] == (UINT64_C(1) << 63) && m.live[0].mask[1] == 1);
    assert(hit(a + 1008, 1) && hit(a + 1039, 1) && hit(a + 4095, 1));
    assert(!hit(a + 1040, 3040) && hit(a + 1040, 3041));
    assert(hit(1, 1u << 20) && !hit(a, 0) && !hit(a + 4096, 1));
    rel_pm_remove(&m, a + 1020, 8);
    assert(!hit(a + 1023, 2) && hit(a, 4096));
    rel_pm_remove(&m, a + 4092, 4);
    assert(rel_pm_add(&m, UINT64_MAX - 3, 4));
    assert(hit(UINT64_MAX, 1) && !hit(UINT64_MAX - 16, 1));
    rel_pm_remove(&m, UINT64_MAX - 3, 4);
    assert(!m.used && !m.tracked);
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
        if (rel_pm_home(p) != REL_PM_HT_N - 1) continue;
        a[n] = (p << 12) + 16 * n;
        assert(rel_pm_add(&m, a[n], 4));
        n++;
    }
    rel_pm_remove(&m, a[1], 4);
    check_index();
    assert(!hit(a[1], 4) && hit(a[3], 4) && !hit(a[3] - 16, 4));
    rel_pm_remove(&m, a[0], 4);
    check_index();
    assert(hit(a[2], 4) && hit(a[3], 4));
    rel_pm_remove(&m, a[3], 4);
    rel_pm_remove(&m, a[2], 4);
    check_index();
    assert(!m.used && !m.tracked);
}

static void check_capacity(void) {
    for (uint64_t p = 1; p <= REL_PM_SLOTS; p++) assert(rel_pm_add(&m, p << 12, 4));
    const uint64_t extra = (REL_PM_SLOTS + 1u) << 12;
    assert(!rel_pm_add(&m, extra, 4) && m.used == REL_PM_SLOTS && m.tracked == REL_PM_SLOTS);
    assert(rel_pm_add(&m, 4096, 4));
    rel_pm_remove(&m, 4096, 4);
    assert(hit(4096, 1) && !hit(4096 + 16, 4080) && hit(4096 + 16, 4081));
    assert(!hit(extra, 1) && hit(0, 1u << 20) && !hit(extra, 1u << 20));
    rel_pm_remove(&m, 4096, 4);
    assert(rel_pm_add(&m, extra, 4));
    check_index();
    assert(!hit(4096, 4096) && hit(extra, 4));
    const uint64_t cpu[] = {4096, extra + 16, extra}, len[] = {0, 16, 1};
    assert(!rel_pm_hit_runs(&m, cpu, len, 2) && rel_pm_hit_runs(&m, cpu, len, 3));
    assert(!hit(UINT64_MAX - 3, UINT64_MAX));
    for (uint64_t p = 2; p <= REL_PM_SLOTS + 1; p++) {
        rel_pm_remove(&m, p << 12, 4);
        check_index();
    }
    assert(!m.used && !m.tracked);
}

int main(void) {
    check_parse();
    check_bits();
    check_collisions();
    check_capacity();
    return 0;
}
