/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include <stdio.h>
#include "nx/gpu/vk/ftz_probe_check.h"

#define NAN_ANY 0xFFFFFFFFu

int main(void) {
    int bad = 1;
    assert(vk_ftz_unfused_fma_parse(NULL, &bad) == 0 && bad == 0);
    assert(vk_ftz_unfused_fma_parse("", &bad) == 0 && bad == 0);
    assert(vk_ftz_unfused_fma_parse("0", &bad) == 0 && bad == 0);
    assert(vk_ftz_unfused_fma_parse("1", &bad) == 1 && bad == 0);
    assert(vk_ftz_unfused_fma_parse("2", &bad) == 0 && bad == 1);
    assert(vk_ftz_unfused_fma_parse("-1", &bad) == 0 && bad == 1);
    assert(vk_ftz_unfused_fma_parse("true", &bad) == 0 && bad == 1);
    assert(vk_ftz_unfused_fma_parse("1", NULL) == 1);

    /* Exact match and NaN match work regardless of allow_unfused_fma. */
    assert(vk_ftz_probe_ok(0, 0, 0x00000000u, 0x00000000u, NAN_ANY, 0) == 1);
    assert(vk_ftz_probe_ok(7, 0, 0x7fc00000u, NAN_ANY, NAN_ANY, 0) == 1);
    assert(vk_ftz_probe_ok(7, 0, 0x7f800000u, NAN_ANY, NAN_ANY, 1) == 0); /* +Inf is not NaN */

    /* Row 3 op 2 (fma): 0x80800000 accepted ONLY when allow_unfused_fma == 1. */
    assert(vk_ftz_probe_ok(3, 2, 0x80800000u, 0x80000000u, NAN_ANY, 0) == 0);
    assert(vk_ftz_probe_ok(3, 2, 0x80800000u, 0x80000000u, NAN_ANY, 1) == 1);
    /* Non-FTZ subnormal 0x80400000 must still be rejected even with allow_unfused_fma == 1. */
    assert(vk_ftz_probe_ok(3, 2, 0x80400000u, 0x80000000u, NAN_ANY, 1) == 0);
    /* Every other (row, op) rejects 0x80800000 mismatch even with allow_unfused_fma == 1. */
    for (int row = 0; row < 8; row++) {
        for (int op = 0; op < 3; op++) {
            if (row == 3 && op == 2) continue;
            assert(vk_ftz_probe_ok(row, op, 0x80800000u, 0x80000000u, NAN_ANY, 1) == 0);
        }
    }

    puts("ftz_probe_pure PASS");
    return 0;
}
