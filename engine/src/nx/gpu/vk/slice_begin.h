/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_slice_begin_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if ((v[0] == '0' || v[0] == '1') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Elapsed nanoseconds since start, clamped to 0 if a non-monotonic clock ever reads earlier. */
static inline uint64_t vk_slice_elapsed_ns(uint64_t now, uint64_t start) {
    return now > start ? now - start : 0u;
}
