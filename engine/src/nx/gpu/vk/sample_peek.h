/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>
#include <string.h>

#define VK_SAMPLE_TMP_SIZE (2048u + 128u)

static inline int vk_sample_peek_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if ((v[0] == '0' || v[0] == '1') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Copies the exact byte sequence vk_sample_hash() hashes from a contiguous host buffer base[0..len).
   Returns the number of bytes written into tmp (len if len <= VK_SAMPLE_TMP_SIZE, else 2112). */
static inline uint32_t vk_sample_peek_copy(const uint8_t* base, uint64_t len, uint8_t tmp[VK_SAMPLE_TMP_SIZE]) {
    if (len <= VK_SAMPLE_TMP_SIZE) {
        if (len) memcpy(tmp, base, (size_t)len);
        return (uint32_t)len;
    }
    memcpy(tmp, base, 64);
    memcpy(tmp + 64, base + (len - 64), 64);
    uint32_t n = 128;
    const uint64_t step = (len - 32) / 62;
    for (int i = 0; i < 62; i++) {
        memcpy(tmp + n, base + (uint64_t)i * step, 32);
        n += 32;
    }
    return n;
}
