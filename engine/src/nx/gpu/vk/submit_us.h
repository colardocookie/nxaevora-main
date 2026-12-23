/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

#define VK_SUBMIT_DEFAULT_NS 1000000ull

/* Zero leaves the original one millisecond recording interval in place. */
static inline uint64_t vk_submit_us_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value || (value[0] == '0' && !value[1])) return VK_SUBMIT_DEFAULT_NS;
    uint32_t us = 0;
    while (*value >= '0' && *value <= '9' && us <= 100000)
        us = us * 10 + (uint32_t)(*value++ - '0');
    if (!*value && us >= 100 && us <= 100000) return us * 1000ull;
    if (bad) *bad = 1;
    return VK_SUBMIT_DEFAULT_NS;
}
