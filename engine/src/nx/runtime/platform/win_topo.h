/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

typedef enum {
    PLAT_ROLE_DEFAULT,
    PLAT_ROLE_GPU,
    PLAT_ROLE_RECORDER,
    PLAT_ROLE_GUEST_0,
    PLAT_ROLE_GUEST_1,
    PLAT_ROLE_GUEST_2,
    PLAT_ROLE_RELEASE,
    PLAT_ROLE_WW_SCANNER,
    PLAT_ROLE_BG,
    PLAT_ROLE_COUNT
} PlatThreadRole;

#define WIN_TOPO_MAX_CORES 128
#define WIN_TOPO_MAX_L3 16

typedef struct {
    uint16_t group;
    uint8_t number;
} WinCpuId;

typedef struct {
    uint16_t group;
    uint64_t mask;
    uint8_t primary_num, smt_count, efficiency_class;
    int8_t l3_domain;
} WinPhysCore;

typedef struct {
    uint16_t group;
    uint64_t mask;
    uint32_t size_bytes;
    uint16_t phys_cores;
} WinL3Domain;

typedef struct {
    WinPhysCore cores[WIN_TOPO_MAX_CORES];
    unsigned ncores;
    WinL3Domain l3[WIN_TOPO_MAX_L3];
    unsigned nl3;
} WinTopo;

typedef struct {
    int valid, dual_ccd, primary_l3;
    uint16_t group, bg_group;
    uint64_t hot_ccd_mask, bg_mask;
    WinCpuId ideal[PLAT_ROLE_COUNT];
} WinAffinityPlan;

static inline int win_affinity_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (*v >= '0' && *v <= '2' && !v[1]) return *v - '0';
    if (bad) *bad = 1;
    return 0;
}

/* The input masks already exclude CPUs outside the process affinity. */
static inline int win_topo_add_core(WinTopo* t, uint16_t group, uint64_t mask, uint8_t efficiency) {
    if (!mask) return 1;
    if (t->ncores >= WIN_TOPO_MAX_CORES) return 0;
    WinPhysCore* c = &t->cores[t->ncores++];
    c->group = group;
    c->mask = mask;
    c->primary_num = (uint8_t)__builtin_ctzll(mask);
    c->smt_count = (uint8_t)__builtin_popcountll(mask);
    c->efficiency_class = efficiency;
    c->l3_domain = -1;
    return 1;
}

static inline int win_topo_add_l3(WinTopo* t, uint16_t group, uint64_t mask, uint32_t bytes) {
    if (!mask) return 1;
    if (t->nl3 >= WIN_TOPO_MAX_L3) return 0;
    WinL3Domain* d = &t->l3[t->nl3];
    d->group = group;
    d->mask = mask;
    d->size_bytes = bytes;
    d->phys_cores = 0;
    for (unsigned i = 0; i < t->ncores; i++) {
        WinPhysCore* c = &t->cores[i];
        if (c->group != group || !(c->mask & mask)) continue;
        if (c->l3_domain >= 0 || (c->mask & mask) != c->mask) return 0;
        c->l3_domain = (int8_t)t->nl3;
        d->phys_cores++;
    }
    if (d->phys_cores) t->nl3++;
    return 1;
}

static inline int win_l3_prefer(const WinL3Domain* a, const WinL3Domain* b) {
    if (a->size_bytes != b->size_bytes) return a->size_bytes > b->size_bytes;
    if (a->phys_cores != b->phys_cores) return a->phys_cores > b->phys_cores;
    if (a->group != b->group) return a->group < b->group;
    return __builtin_ctzll(a->mask) < __builtin_ctzll(b->mask);
}

static inline void win_topo_plan(const WinTopo* t, WinAffinityPlan* out) {
    const WinPhysCore* p[WIN_TOPO_MAX_CORES];
    unsigned k = 0;
    int primary = -1, bg = -1;
    WinAffinityPlan empty = {0};
    *out = empty;
    if (!t || t->ncores < 4 || t->ncores > WIN_TOPO_MAX_CORES || t->nl3 > WIN_TOPO_MAX_L3) return;
    for (unsigned i = 0; i < t->nl3; i++) {
        const WinL3Domain* d = &t->l3[i];
        if (d->phys_cores >= 4 && (primary < 0 || win_l3_prefer(d, &t->l3[primary]))) primary = (int)i;
    }
    if (t->nl3 && primary < 0) return;
    /* With no cache information, use group zero as one virtual domain. */
    out->primary_l3 = primary;
    out->group = primary < 0 ? 0 : t->l3[primary].group;
    for (unsigned i = 0; i < t->ncores; i++) {
        const WinPhysCore* c = &t->cores[i];
        if (c->group != out->group || (primary >= 0 && c->l3_domain != primary)) continue;
        unsigned j = k++;
        while (j && (p[j - 1]->efficiency_class < c->efficiency_class ||
                     (p[j - 1]->efficiency_class == c->efficiency_class && p[j - 1]->primary_num > c->primary_num))) {
            p[j] = p[j - 1];
            j--;
        }
        p[j] = c;
        out->hot_ccd_mask |= c->mask;
    }
    if (k < 4) return;

    /* GPU, recorder, guest 0..2, release and scanner. Leave core zero to the OS when possible. */
    const unsigned slots[] = {0, 1, 2, 3, k == 4 ? 3u : 4u, k < 6 ? 1u : 5u, k - 1};
    for (unsigned r = PLAT_ROLE_GPU; r <= PLAT_ROLE_WW_SCANNER; r++) {
        unsigned slot = k >= 7 ? r % k : slots[r - PLAT_ROLE_GPU];
        out->ideal[r].group = out->group;
        out->ideal[r].number = p[slot]->primary_num;
    }

    for (unsigned i = 0; i < t->nl3; i++)
        if ((int)i != primary && (bg < 0 || win_l3_prefer(&t->l3[i], &t->l3[bg]))) bg = (int)i;
    out->dual_ccd = bg >= 0;
    out->bg_group = bg < 0 ? out->group : t->l3[bg].group;
    if (bg >= 0) {
        for (unsigned i = 0; i < t->nl3; i++)
            if ((int)i != primary && t->l3[i].group == out->bg_group) out->bg_mask |= t->l3[i].mask;
    } else {
        for (unsigned i = 0; i < k; i++)
            if (p[i]->efficiency_class < p[0]->efficiency_class) out->bg_mask |= p[i]->mask;
        if (!out->bg_mask) {
            /* Prefer the reserved core and spare SMT threads on low-duty cores. */
            unsigned end = k >= 8 ? 8 : k;
            if (k >= 8) out->bg_mask = p[0]->mask;
            for (unsigned i = end - 2; i < end; i++)
                if (i >= 3) out->bg_mask |= p[i]->mask & (p[i]->mask - 1);
            if (!out->bg_mask) out->bg_mask = p[k - 1]->mask;
        }
    }
    out->valid = 1;
}
