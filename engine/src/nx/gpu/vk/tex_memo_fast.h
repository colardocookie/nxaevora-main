/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_tex_memo_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if ((v[0] == '0' || v[0] == '1') && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline unsigned vk_tex_memo_index(uint32_t handle, int fast) {
    return (handle * 0x9E3779B1u) >> (fast ? 21 : 22);
}

static inline unsigned vk_tex_memo_way(int match0, int match1, uint8_t* victim) {
    unsigned way = match0 ? 0 : match1 ? 1 : *victim;
    *victim = (uint8_t)(way ^ 1);
    return way;
}

static inline int vk_tex_memo_headers_clean(uint32_t saved, uint32_t current, int ww, const uint8_t* tic,
                                            const uint8_t* tsc, uint32_t ws,
                                            int (*written)(const uint8_t*, uint64_t, uint32_t)) {
    return saved == current && ww > 0 && tic && tsc && !written(tic, 32, ws) && !written(tsc, 32, ws);
}
