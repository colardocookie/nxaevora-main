/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include "nx/gpu/vk/dyn_ubo.h"
#include <stdint.h>
#include <string.h>

/* A set and its draw outputs live together. Only the current submission can use its buffers and descriptor pool. */
typedef struct {
    uint64_t release_head, submit, gw, cs_adds, gfx_adds, pending_adds, gfx_gain_gen, pending_gain_gen;
    uint32_t epoch, ww_epoch, surf_epoch, present, map_gen;
} VkStageMemoClock;

typedef struct {
    VkStageMemoClock clock;
    uint64_t shader_ptr, channel, surf_gen, tic_base, tsc_base, zt_ptr, rt_ptrs[8];
    uint32_t shift_bits, aniso;
    uint32_t tic_limit, tsc_limit, linked_tsc, tcb, cbuf_mask, tex_cb_mask, zt_writes_mask, nrt;
    uint64_t cbind[18];
    uint32_t cbind_size[18], dyn_cb_mask;
    int gain_enabled;
} VkStageMemoKey;

typedef struct {
    int valid, zt_ro, disjoint;
    uint64_t dyn_buf[VK_DYN_UBO_MAX_PER_STAGE], dyn_base[VK_DYN_UBO_MAX_PER_STAGE];
    uint32_t dyn_range[VK_DYN_UBO_MAX_PER_STAGE];
    VkStageMemoKey key;
    uint64_t set_handle, scaled, aspect;
    uint32_t fb, dyn_offs[VK_DYN_UBO_MAX_PER_STAGE];
} VkStageMemo;

static inline int vk_stage_memo_parse(const char* v, int* bad) {
    *bad = 0;
    if (v && !strcmp(v, "2")) return 2;
    *bad = v && *v && strcmp(v, "0") && strcmp(v, "1");
    return v && !strcmp(v, "1");
}

static inline int vk_stage_memo_eligible(int enabled, int indexed, int ngbuf, int nimg, int temporal_on, int rtgi_on,
                                         int pg_draw, int spatial, int bls_lit, int wpending) {
    return enabled && !indexed && !ngbuf && !nimg && !temporal_on && !rtgi_on && !pg_draw && !spatial && !bls_lit &&
           !wpending;
}

static inline int vk_stage_memo_unsafe(int rt, int crop, uint32_t w, uint32_t h, uint32_t sw, uint32_t sh) {
    return rt || crop || w != sw || h != sh;
}

static inline uint32_t vk_stage_static_mask(const VkStageMemoKey* k) {
    return (k->cbuf_mask & ~k->dyn_cb_mask) | k->tex_cb_mask;
}

static inline int vk_stage_memo_stable_mode(const VkStageMemoClock* a, const VkStageMemoClock* b, int use_gain) {
    if (use_gain) {
        if (a->gfx_gain_gen != b->gfx_gain_gen || a->pending_gain_gen != b->pending_gain_gen) return 0;
    } else if (a->gfx_adds != b->gfx_adds || a->pending_adds != b->pending_adds) {
        return 0;
    }
    if (a->release_head != b->release_head) return 0;
    return a->submit == b->submit && a->gw == b->gw && a->cs_adds == b->cs_adds && a->map_gen == b->map_gen &&
           a->epoch == b->epoch && a->ww_epoch == b->ww_epoch && a->surf_epoch == b->surf_epoch &&
           a->present == b->present;
}

static inline int vk_stage_memo_stable(const VkStageMemoClock* a, const VkStageMemoClock* b) {
    return vk_stage_memo_stable_mode(a, b, 0);
}

static inline int vk_stage_memo_hit(const VkStageMemo* m, const VkStageMemoKey* k) {
    const VkStageMemoKey* a = &m->key;
    if (!m->valid || a->shader_ptr != k->shader_ptr || a->channel != k->channel || a->surf_gen != k->surf_gen ||
        a->shift_bits != k->shift_bits || a->aniso != k->aniso ||
        a->dyn_cb_mask != k->dyn_cb_mask || a->gain_enabled != k->gain_enabled ||
        !vk_stage_memo_stable_mode(&a->clock, &k->clock, k->gain_enabled && m->disjoint) ||
        a->tic_base != k->tic_base || a->tsc_base != k->tsc_base ||
        a->tic_limit != k->tic_limit || a->tsc_limit != k->tsc_limit || a->linked_tsc != k->linked_tsc ||
        a->tcb != k->tcb || a->cbuf_mask != k->cbuf_mask || a->tex_cb_mask != k->tex_cb_mask ||
        a->zt_ptr != k->zt_ptr || a->zt_writes_mask != k->zt_writes_mask || a->nrt != k->nrt ||
        memcmp(a->rt_ptrs, k->rt_ptrs, sizeof k->rt_ptrs))
        return 0;
    for (uint32_t mask = vk_stage_static_mask(k); mask; mask &= mask - 1) {
        unsigned i = __builtin_ctz(mask);
        if (i >= 18 || a->cbind[i] != k->cbind[i] || a->cbind_size[i] != k->cbind_size[i]) return 0;
    }
    return 1;
}

static inline void vk_stage_memo_store(VkStageMemo* m, const VkStageMemoKey* k, const VkStageMemoClock* after,
                                      int wpending, uint64_t surf_gen, uint64_t set_handle, int unsafe, int zt_ro,
                                      uint32_t fb, uint64_t scaled, uint64_t aspect, const uint32_t* dyn, unsigned nd) {
    m->valid = 0;
    if (nd > VK_DYN_UBO_MAX_PER_STAGE) return;
    if (!set_handle || unsafe || fb || wpending ||
        !vk_stage_memo_stable_mode(&k->clock, after, k->gain_enabled && m->disjoint)) return;
    m->key = *k;
    m->key.surf_gen = surf_gen; /* the stage may have transitioned its own inputs */
    m->set_handle = set_handle;
    m->zt_ro = zt_ro;
    m->fb = fb;
    m->scaled = scaled;
    m->aspect = aspect;
    if (dyn && nd) memcpy(m->dyn_offs, dyn, nd * sizeof *dyn);
    m->valid = 1;
}

static inline void vk_stage_memo_restore(const VkStageMemo* m, int* zt_ro, uint64_t* scaled, uint64_t* aspect,
                                        uint32_t* dyn, unsigned nd) {
    if (zt_ro) *zt_ro |= m->zt_ro;
    if (scaled) *scaled = m->scaled;
    if (aspect) *aspect = m->aspect;
    if (dyn && nd && nd <= VK_DYN_UBO_MAX_PER_STAGE) memcpy(dyn, m->dyn_offs, nd * sizeof *dyn);
}

static inline void vk_stage_memo_invalidate_all(VkStageMemo m[5]) {
    for (int i = 0; i < 5; i++) m[i].valid = 0;
}
