/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Strict 0..2 parser for SNX_ARCEUS_PERF_UMA_OWN (default 0, fail-closed). */
static inline int vk_uma_own_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v || (v[0] == '0' && !v[1])) return 0;
    if ((v[0] == '1' || v[0] == '2') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Mode 2 allows in-pass promotion on UMA when direct coherent memcpy avoids splitting the open pass. */
static inline int vk_uma_own_allow_inpass(int mode, int is_uma) {
    return mode >= 2 && is_uma;
}

/* When promotion was only permitted mid-pass because UMA direct copy was expected, abort rather than
   falling back to vk_render_end() + rec_CmdCopyBuffer(). */
static inline int vk_uma_own_must_not_split(int mode, int is_uma, int own_defer_mode, int rp_open,
                                            uint64_t len, uint64_t patch_min) {
    return vk_uma_own_allow_inpass(mode, is_uma) && (own_defer_mode & 1) && rp_open && len < patch_min;
}

/* Only an owned buffer can take the sample-based reuse shortcut. */
static inline int vk_uma_own_need_sample_hash(int mode, int is_own, uint32_t stable, uint64_t len) {
    if (stable < 63u || len < 4096u) return 0;
    return mode >= 2 ? is_own : 1;
}

/* Integrated UMA device check: discrete GPUs with ReBAR must never match. */
static inline int vk_uma_own_device_ok(int is_integrated_gpu, int bar_heap, int mem_heap, int has_coherent_type) {
    return is_integrated_gpu && bar_heap >= 0 && bar_heap == mem_heap && has_coherent_type;
}

/* Whether make_own_ should try direct CPU memcpy into a coherent UMA allocation. */
static inline int vk_uma_own_should_direct(int enabled, int is_uma, const void* staged, uint64_t len) {
    return enabled && is_uma && staged != NULL && len > 0;
}
