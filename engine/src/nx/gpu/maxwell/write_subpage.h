/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int write_subpage_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v || (v[0] == '0' && !v[1])) return 0;
    if ((v[0] == '1' || v[0] == '2') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Inclusive line indices for a nonempty range intersecting this page. A wrapped query extends to the address limit. */
static inline void write_subpage_line_bounds(uint64_t a, uint64_t size, uint64_t page, int wrapped,
                                             uint32_t* k0, uint32_t* k1, int* is_whole) {
    const uint64_t last = a + size - 1;
    const uint32_t lo = page == (a >> 12) ? (uint32_t)(a & 4095u) : 0;
    const uint32_t hi = !wrapped && page == (last >> 12) ? (uint32_t)(last & 4095u) : 4095u;
    *k0 = lo >> 6u;
    *k1 = hi >> 6u;
    *is_whole = !lo && hi == 4095u;
}

static inline int vk_buf_can_reuse_shash(int mode, int own, int changed, int patched, int shash_ok, int sskip) {
    return mode >= 2 && own && !changed && !patched && shash_ok && !sskip;
}
