/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Strict 0/1 parser for SNX_ARCEUS_PERF_UMA_OWN (default 0, fail-closed). */
static inline int vk_uma_own_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] == '0' && !v[1]) return 0;
    if (v[0] == '1' && !v[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

/* Integrated UMA device check: discrete GPUs with ReBAR must never match. */
static inline int vk_uma_own_device_ok(int is_integrated_gpu, int bar_heap, int mem_heap, int has_coherent_type) {
    return is_integrated_gpu && bar_heap >= 0 && bar_heap == mem_heap && has_coherent_type;
}

/* Whether make_own_ should try direct CPU memcpy into a coherent UMA allocation. */
static inline int vk_uma_own_should_direct(int enabled, int is_uma, const void* staged, uint64_t len) {
    return enabled && is_uma && staged != NULL && len > 0;
}
