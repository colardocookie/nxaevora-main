/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include <stdio.h>
#include "nx/gpu/vk/uma_own.h"

int main(void) {
    int bad = 1;
    assert(vk_uma_own_parse(NULL, &bad) == 0 && bad == 0);
    assert(vk_uma_own_parse("", &bad) == 0 && bad == 0);
    assert(vk_uma_own_parse("0", &bad) == 0 && bad == 0);
    assert(vk_uma_own_parse("1", &bad) == 1 && bad == 0);
    assert(vk_uma_own_parse("2", &bad) == 2 && bad == 0);
    assert(vk_uma_own_parse("3", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("02", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("-1", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("01", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("true", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("1", NULL) == 1);

    for (int mode = 0; mode <= 2; mode++) {
        for (int uma = 0; uma <= 1; uma++) {
            assert(vk_uma_own_allow_inpass(mode, uma) == (mode == 2 && uma));
            for (int defer = 0; defer <= 3; defer++)
                for (int open = 0; open <= 1; open++)
                    for (unsigned len = 255; len <= 257; len++)
                        assert(vk_uma_own_must_not_split(mode, uma, defer, open, len, 256) ==
                               (mode == 2 && uma && (defer & 1) && open && len == 255));
        }
        for (int own = 0; own <= 1; own++)
            for (unsigned stable = 62; stable <= 64; stable++)
                for (unsigned len = 4095; len <= 4097; len++)
                    assert(vk_uma_own_need_sample_hash(mode, own, stable, len) ==
                           ((mode != 2 || own) && stable >= 63 && len >= 4096));
    }

    /* Integrated UMA with matching heap and coherent type passes. */
    assert(vk_uma_own_device_ok(1, 0, 0, 1) == 1);
    assert(vk_uma_own_device_ok(1, 2, 2, 1) == 1);
    /* Discrete ReBAR GPU (is_integrated_gpu == 0) must never match even when heaps match. */
    assert(vk_uma_own_device_ok(0, 0, 0, 1) == 0);
    /* Missing bar heap, mismatched heaps, or non-coherent type must fail closed. */
    assert(vk_uma_own_device_ok(1, -1, -1, 1) == 0);
    assert(vk_uma_own_device_ok(1, 0, 1, 1) == 0);
    assert(vk_uma_own_device_ok(1, 0, 0, 0) == 0);

    const unsigned char buf[16] = {1};
    assert(vk_uma_own_should_direct(2, 1, buf, sizeof buf) == 1);
    assert(vk_uma_own_should_direct(1, 1, buf, sizeof buf) == 1);
    assert(vk_uma_own_should_direct(0, 1, buf, sizeof buf) == 0);
    assert(vk_uma_own_should_direct(1, 0, buf, sizeof buf) == 0);
    assert(vk_uma_own_should_direct(1, 1, NULL, sizeof buf) == 0);
    assert(vk_uma_own_should_direct(1, 1, buf, 0) == 0);

    puts("uma_own PASS");
    return 0;
}
