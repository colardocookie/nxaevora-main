/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/runtime/platform/win_topo.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void parse(void) {
    const char* values[] = {NULL, "", "0", "1", "2", "3", "-1", "01", "2x", " 1"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1, mode = i == 3 ? 1 : i == 4 ? 2 : 0;
        CHECK(win_affinity_parse(values[i], &bad) == mode && bad == (i >= 5));
        CHECK(win_affinity_parse(values[i], NULL) == mode);
    }
}

/* Deliberately enumerate cores backwards to exercise ordering within an efficiency class. */
static void cores(WinTopo* t, unsigned group, unsigned n, uint64_t allowed) {
    while (n--) CHECK(win_topo_add_core(t, group, (3ull << (2 * n)) & allowed, 0));
}

static void hot(WinAffinityPlan* p, unsigned group, unsigned first, unsigned count) {
    CHECK(p->valid && p->group == group);
    for (unsigned i = 0; i < count; i++) {
        WinCpuId cpu = p->ideal[PLAT_ROLE_GPU + i];
        CHECK(cpu.group == group && cpu.number == first + 2 * i);
        CHECK(p->hot_ccd_mask & (1ull << cpu.number));
    }
}

static void single(void) {
    WinTopo t = {0};
    WinAffinityPlan p;
    cores(&t, 0, 8, UINT64_MAX);
    CHECK(win_topo_add_l3(&t, 0, 0xffff, 96u << 20));
    win_topo_plan(&t, &p);
    hot(&p, 0, 2, 7);
    CHECK(!p.dual_ccd && p.bg_mask == 0xa003 && p.hot_ccd_mask == 0xffff);
}

static void dual(unsigned n, int reverse) {
    WinTopo t = {0};
    WinAffinityPlan p;
    uint64_t a = (1ull << (2 * n)) - 1, b = a << (2 * n);
    cores(&t, 0, n * 2, UINT64_MAX);
    CHECK(win_topo_add_l3(&t, 0, a, (reverse ? 32u : 96u) << 20));
    CHECK(win_topo_add_l3(&t, 0, b, (reverse ? 96u : 32u) << 20));
    win_topo_plan(&t, &p);
    hot(&p, 0, (reverse ? 2 * n : 0) + (n == 8 ? 2 : 0), n == 8 ? 7 : 6);
    CHECK(p.dual_ccd && p.primary_l3 == reverse && p.bg_group == 0);
    CHECK(p.bg_mask == (reverse ? a : b) && p.hot_ccd_mask == (reverse ? b : a));
    if (n == 6) CHECK(p.ideal[PLAT_ROLE_WW_SCANNER].number == p.ideal[PLAT_ROLE_RELEASE].number);
}

static void hybrid(void) {
    WinTopo t = {0};
    WinAffinityPlan p;
    for (unsigned i = 0; i < 16; i++) CHECK(win_topo_add_core(&t, 0, 1ull << i, 0));
    for (unsigned i = 0; i < 8; i++) CHECK(win_topo_add_core(&t, 0, 3ull << (16 + i * 2), 1));
    CHECK(win_topo_add_l3(&t, 0, 0xffffffff, 36u << 20));
    win_topo_plan(&t, &p);
    hot(&p, 0, 18, 7);
    CHECK(!p.dual_ccd && p.bg_mask == 0xffff);
}

static void restricted(void) {
    WinTopo t = {0};
    WinAffinityPlan p;
    cores(&t, 0, 8, 0x0f);
    win_topo_plan(&t, &p);
    CHECK(!p.valid);
    CHECK(win_topo_add_l3(&t, 0, 0xf, 96u << 20));
    cores(&t, 0, 8, 0xf00);
    CHECK(win_topo_add_l3(&t, 0, 0xf00, 32u << 20));
    win_topo_plan(&t, &p);
    CHECK(!p.valid);
    t.l3[0].phys_cores = 4; /* even if the advertised count includes two unavailable cores */
    win_topo_plan(&t, &p);
    CHECK(!p.valid);
    t = (WinTopo){0};
    cores(&t, 0, 8, 0xaa00);
    win_topo_plan(&t, &p);
    hot(&p, 0, 9, 4);
    CHECK(p.hot_ccd_mask == 0xaa00 && p.bg_mask == 0x8000);
    CHECK(p.ideal[PLAT_ROLE_RELEASE].number == 11 && p.ideal[PLAT_ROLE_GUEST_2].number == 15);
    cores(&t, 0, 4, 0x3f);
    CHECK(win_topo_add_l3(&t, 0, 0x3f, 96u << 20));
    CHECK(win_topo_add_l3(&t, 0, 0xaa00, 32u << 20));
    win_topo_plan(&t, &p);
    hot(&p, 0, 9, 4);
    CHECK(p.bg_mask == 0x3f);
    for (unsigned n = 4; n <= 7; n++) {
        t = (WinTopo){0};
        cores(&t, 0, n, UINT64_MAX);
        win_topo_plan(&t, &p);
        hot(&p, 0, n == 7 ? 2 : 0, n == 7 ? 6 : n);
        CHECK(!(p.bg_mask & 0x3f));
        CHECK(p.ideal[PLAT_ROLE_WW_SCANNER].number == (n == 7 ? 0 : 2 * n - 2));
    }
}

static void groups(void) {
    WinTopo t = {0};
    WinAffinityPlan p;
    for (int g = 1; g >= 0; g--) {
        cores(&t, g, 32, UINT64_MAX);
        CHECK(win_topo_add_l3(&t, g, UINT64_MAX, (g ? 96u : 32u) << 20));
    }
    win_topo_plan(&t, &p);
    hot(&p, 1, 2, 7);
    CHECK(p.dual_ccd && !p.bg_group && p.bg_mask == UINT64_MAX && p.hot_ccd_mask == UINT64_MAX);
    t.l3[0].size_bytes = t.l3[1].size_bytes;
    win_topo_plan(&t, &p);
    hot(&p, 0, 2, 7);
    CHECK(p.bg_group == 1);
}

int main(void) {
    parse();
    single();
    for (int reverse = 0; reverse < 2; reverse++) {
        dual(6, reverse);
        dual(8, reverse);
    }
    hybrid();
    restricted();
    groups();
    return 0;
}
