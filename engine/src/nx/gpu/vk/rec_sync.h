/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

enum { VK_REC_SYNC_SPIN = 64 };

/* Strict 0..3 parser for SNX_ARCEUS_PERF_REC_SYNC (default 0, fail-closed). */
static inline int vk_rec_sync_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] >= '0' && v[0] <= '3' && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Command buffer batch growth in vk_cmd(): 1 when unset, 16-slot batches when enabled. */
static inline uint32_t vk_rec_cb_grow(uint32_t ncb, int batched) {
    if (!batched) return 1u;
    return ncb < 16u ? (16u - ncb) : 16u;
}
