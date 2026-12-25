/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

static inline int vk_async_pipelines_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if ((value[0] == '0' || value[0] == '1') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Preserve captures, storage side effects, comparisons and small uninstanced draws
   such as UI quads and fullscreen passes while their pipelines are being built. */
static inline int vk_async_pipelines_allow_skip(int enabled, int xs_on, int xfb_on, int bls_diff,
                                                int has_storage_write, uint32_t count, uint32_t instances) {
    return enabled == 1 && !xs_on && !xfb_on && !bls_diff && !has_storage_write && count &&
           (count > 6 || instances > 1);
}
