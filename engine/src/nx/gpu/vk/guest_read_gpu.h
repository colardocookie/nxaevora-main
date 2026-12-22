/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include "common/utilities/bits.h"

static inline int vk_guest_read_gpu_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if (value[0] >= '0' && value[0] <= '3' && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}
static inline int vk_guest_read_gpu_copy(int mode) { return (mode & 1) != 0; }
static inline int vk_guest_read_gpu_hash(int mode) { return (mode & 2) != 0; }
static inline uint64_t vk_guest_read_gpu_hash_span(uint64_t h, uint64_t at, uint64_t from, uint64_t n) {
    return snx_fnv_step(snx_fnv_step(snx_fnv_step(h, at), n), from);
}
static inline uint64_t vk_guest_read_gpu_hash_step(uint64_t h, uint64_t seq, uint64_t addr, uint64_t size,
                                                   uint64_t write_rev) {
    h = snx_fnv_step(snx_fnv_step(snx_fnv_step(h, seq), addr), size);
    return snx_fnv_step(h, write_rev);
}
