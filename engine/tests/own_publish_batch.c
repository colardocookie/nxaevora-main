/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include <stdio.h>
#include "nx/gpu/vk/own_publish_batch.h"

int main(void) {
    int bad = 1;
    assert(vk_own_publish_batch_parse(NULL, &bad) == 0 && bad == 0);
    assert(vk_own_publish_batch_parse("", &bad) == 0 && bad == 0);
    assert(vk_own_publish_batch_parse("0", &bad) == 0 && bad == 0);
    assert(vk_own_publish_batch_parse("1", &bad) == 1 && bad == 0);
    assert(vk_own_publish_batch_parse("2", &bad) == 0 && bad == 1);
    assert(vk_own_publish_batch_parse("-1", &bad) == 0 && bad == 1);
    assert(vk_own_publish_batch_parse("yes", &bad) == 0 && bad == 1);
    assert(vk_own_publish_batch_parse("1", NULL) == 1);

    /* Batch only when enabled AND traps == 0 (macOS/Windows). */
    assert(vk_own_publish_should_batch(1, 0) == 1);
    assert(vk_own_publish_should_batch(0, 0) == 0);
    assert(vk_own_publish_should_batch(1, 1) == 0);
    assert(vk_own_publish_should_batch(0, 1) == 0);

    /* Unmapped page gap stepping matches 0x1000 - (gva & 0xFFF), clamped to rem. */
    assert(vk_own_publish_gap(0x10000ull, 0x2000ull) == 0x1000ull);
    assert(vk_own_publish_gap(0x11000ull, 0x2000ull) == 0x1000ull);
    assert(vk_own_publish_gap(0x10100ull, 0x2000ull) == 0x0F00ull);
    assert(vk_own_publish_gap(0x10100ull, 0x0200ull) == 0x0200ull);
    assert(vk_own_publish_gap(0x10FFFull, 0x0100ull) == 1ull);

    puts("own_publish_batch PASS");
    return 0;
}
