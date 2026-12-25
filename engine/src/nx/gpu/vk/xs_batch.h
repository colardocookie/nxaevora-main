/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once

static inline int vk_xs_batch_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if ((value[0] == '0' || value[0] == '1') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_xs_batch_keep_open(int enabled, int xs_on, int temporal_skin_copy) {
    return enabled && xs_on && !temporal_skin_copy;
}
