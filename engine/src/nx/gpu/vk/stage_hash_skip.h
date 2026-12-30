/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

/* Strict 0/1 parser for SNX_ARCEUS_PERF_STAGE_HASH_SKIP (invalid input disables it). */
static inline int vk_stage_hash_skip_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] == '0' && !v[1]) return 0;
    if (v[0] == '1' && !v[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

/* Skip vk_hash_copy for 15 frames after 3 consecutive hashed changes on dynamic !own entries. */
static inline int vk_stage_hash_skip_now(int enabled, int is_own, int patch_immediate, uint8_t churn) {
    return enabled && !is_own && !patch_immediate && churn >= 3u && churn < 18u;
}

/* Bounded churn state in [0..18]: 0..2 hash, 3..17 skip (15x), 18 probe -> 3 if changed else 0. */
static inline uint8_t vk_stage_hash_next_churn(uint8_t churn, int skipped, int changed) {
    if (skipped) return (uint8_t)(churn + 1u);
    if (!changed) return 0u;
    return churn < 3u ? (uint8_t)(churn + 1u) : 3u;
}
