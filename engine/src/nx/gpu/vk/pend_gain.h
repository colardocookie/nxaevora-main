// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#pragma once
#include <stdint.h>
#include <string.h>

static inline int vk_pend_gain_parse(const char* raw) {
    if (!raw) return 3;
    return raw[0] >= '1' && raw[0] <= '3' && !raw[1] ? raw[0] - '0' : 0;
}

/* TIC and TSC are independent snapshots. A later handle can replace the same memo slot during this draw. */
static inline void vk_pend_copy_header(int mode, uint32_t dst[8], const uint32_t src[8]) {
    if (mode & 2) {
        for (int k = 0; k < 8; k++) dst[k] = src[k];
    } else {
        memcpy(dst, src, 8 * sizeof *dst);
    }
}
