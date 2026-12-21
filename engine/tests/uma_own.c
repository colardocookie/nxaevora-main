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
    assert(vk_uma_own_parse("2", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("-1", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("01", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("true", &bad) == 0 && bad == 1);
    assert(vk_uma_own_parse("1", NULL) == 1);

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
    assert(vk_uma_own_should_direct(1, 1, buf, sizeof buf) == 1);
    assert(vk_uma_own_should_direct(0, 1, buf, sizeof buf) == 0);
    assert(vk_uma_own_should_direct(1, 0, buf, sizeof buf) == 0);
    assert(vk_uma_own_should_direct(1, 1, NULL, sizeof buf) == 0);
    assert(vk_uma_own_should_direct(1, 1, buf, 0) == 0);

    puts("uma_own PASS");
    return 0;
}
