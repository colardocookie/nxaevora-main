/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

enum { VK_OWN_PUB_STACK_CAP = 64 };

/* Strict 0/1 parser for SNX_ARCEUS_PERF_OWN_PUBLISH_BATCH (invalid input disables it). */
static inline int vk_own_publish_batch_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] == '0' && !v[1]) return 0;
    if (v[0] == '1' && !v[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

/* Batch only when enabled and host traps are unavailable (macOS/Windows). */
static inline int vk_own_publish_should_batch(int enabled, int traps) {
    return enabled && !traps;
}

/* Next unmapped skip step within a 4 KiB guest page, clamped to remaining bytes. */
static inline uint64_t vk_own_publish_gap(uint64_t gva_at, uint64_t rem) {
    const uint64_t step = 0x1000ull - (gva_at & 0xFFFull);
    return step > rem ? rem : step;
}
