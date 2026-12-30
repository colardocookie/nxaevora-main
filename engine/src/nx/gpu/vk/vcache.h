// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#pragma once
#include <stdint.h>

/* SNX_ARCEUS_PERF_VCACHE. Bit 1 alone leaves the cache off. */
enum {
    VK_VCACHE_ON = 1,
    VK_VCACHE_NO_HOST_IMPORT = 2,
};
#define VC_MAX_RANGE (64ull << 20)

typedef struct {
    uint64_t hits, misses, dirty_copies, host_dma_bytes, stage_dma_bytes, war_flushes, uploads;
} VkVcacheStats;
void vk_vcache_get_stats(VkVcacheStats* out);

static inline int vk_vcache_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] >= '0' && v[0] <= '3' && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}
