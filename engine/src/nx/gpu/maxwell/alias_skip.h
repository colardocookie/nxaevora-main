/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int gpu_alias_skip_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if ((v[0] == '0' || v[0] == '1') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* True iff [gva, gva + size) is non-empty, does not wrap 64-bit, and stays strictly inside 40-bit GMMU VA space. */
static inline int gpu_alias_skip_range_ok(uint64_t gva, uint64_t size) {
    if (!size) return 0;
    const uint64_t end = gva + size - 1u;
    return end >= gva && (end >> 40) == 0u;
}
