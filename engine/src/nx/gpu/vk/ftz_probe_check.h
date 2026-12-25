/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

/* Strict 0/1 parser for SNX_ARCEUS_PERF_FTZ_UNFUSED_FMA (default 0, fail-closed). */
static inline int vk_ftz_unfused_fma_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] == '0' && !v[1]) return 0;
    if (v[0] == '1' && !v[1]) return 1;
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_ftz_probe_same(uint32_t got, uint32_t want, uint32_t nan_any) {
    if (want == nan_any) return (got & 0x7f800000u) == 0x7f800000u && (got & 0x007fffffu);
    return got == want;
}

/* Row 3 op 2 is fma(+2^-126, 0.5, -2^-126): unfused mul+add with hardware FTZ yields 0x80800000 (-2^-126). */
static inline int vk_ftz_probe_ok(int row, int op, uint32_t got, uint32_t want, uint32_t nan_any,
                                  int allow_unfused_fma) {
    if (vk_ftz_probe_same(got, want, nan_any)) return 1;
    if (allow_unfused_fma && row == 3 && op == 2 && got == 0x80800000u) return 1;
    return 0;
}
