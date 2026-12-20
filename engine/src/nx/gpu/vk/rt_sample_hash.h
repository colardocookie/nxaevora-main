/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_rt_sample_hash_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if ((value[0] == '0' || value[0] == '1') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_rt_sample_hash_use(int enabled, uint64_t size) {
    return enabled && size >= 65536;
}
