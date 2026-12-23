/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_blit_async_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value || (value[0] == '0' && !value[1])) return 0;
    if (value[0] == '1' && !value[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_blit_async_ok(int enabled, int traps, uint64_t span, uint64_t cap) {
    return enabled == 1 && !traps && span && span <= UINT32_MAX && span <= cap;
}
