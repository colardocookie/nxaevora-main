// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#ifndef NX_GPU_VK_TEX_BIND_FAST_H
#define NX_GPU_VK_TEX_BIND_FAST_H

#include <stdint.h>

/* SNX_ARCEUS_PERF_TEX_BIND_FAST selects independent texture binding shortcuts. */
#define VK_TEX_BIND_FAST_VIEW    (1u << 0)
#define VK_TEX_BIND_FAST_SAMPLER (1u << 1)
#define VK_TEX_BIND_FAST_RECHECK (1u << 2)
#define VK_TEX_BIND_FAST_MASK    7u

static inline uint32_t vk_tex_bind_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0u;
    if (v[0] >= '0' && v[0] <= '7' && !v[1]) return (uint32_t)(v[0] - '0');
    if (bad) *bad = 1;
    return 0u;
}

static inline int vk_tex_bind_fast_view(uint32_t mask) {
    return (mask & VK_TEX_BIND_FAST_VIEW) != 0u;
}

static inline int vk_tex_bind_fast_sampler(uint32_t mask) {
    return (mask & VK_TEX_BIND_FAST_SAMPLER) != 0u;
}

static inline int vk_tex_bind_fast_recheck(uint32_t mask) {
    return (mask & VK_TEX_BIND_FAST_RECHECK) != 0u;
}

static inline int vk_tex_view_memo_hit(int have_view, int same_surf, int cached_want, int want,
                                       int cached_num, int num) {
    return have_view && same_surf && cached_want == want && cached_num == num;
}

static inline int vk_tex_smp_memo_hit(int have_smp, int same_surf, int cached_want, int want,
                                      int cached_num, int num, int cached_shadow, int shadow,
                                      int cached_aniso, int aniso, uint32_t cached_shift_bits,
                                      uint32_t shift_bits) {
    return have_smp && same_surf && cached_want == want && cached_num == num &&
           cached_shadow == shadow && cached_aniso == aniso &&
           cached_shift_bits == shift_bits;
}

static inline int vk_tex_recheck_clean(int cs_any, int upload_valid, uint64_t tex_gw, uint64_t gw,
                                       uint32_t checked, uint32_t present, uint32_t tex_ww_epoch,
                                       uint32_t ww_epoch, int drawn_clean, uint64_t drawn_adds,
                                       uint64_t cur_drawn_adds) {
    return !cs_any && upload_valid && tex_gw == gw && checked == present &&
           tex_ww_epoch == ww_epoch && drawn_clean && drawn_adds == cur_drawn_adds;
}

#endif
