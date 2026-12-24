/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include <stdio.h>
#include "nx/gpu/vk/rec_sync.h"

int main(void) {
    int bad = 1;
    assert(vk_rec_sync_parse(NULL, &bad) == 0 && bad == 0);
    assert(vk_rec_sync_parse("", &bad) == 0 && bad == 0);
    assert(vk_rec_sync_parse("0", &bad) == 0 && bad == 0);
    assert(vk_rec_sync_parse("1", &bad) == 1 && bad == 0);
    assert(vk_rec_sync_parse("2", &bad) == 2 && bad == 0);
    assert(vk_rec_sync_parse("3", &bad) == 3 && bad == 0);
    assert(vk_rec_sync_parse("4", &bad) == 0 && bad == 1);
    assert(vk_rec_sync_parse("-1", &bad) == 0 && bad == 1);
    assert(vk_rec_sync_parse("01", &bad) == 0 && bad == 1);
    assert(vk_rec_sync_parse("on", &bad) == 0 && bad == 1);
    assert(vk_rec_sync_parse("3", NULL) == 3);

    /* Unset/batched=0 always grows by 1; batched=1 grows to 16 then in 16-CB chunks. */
    assert(vk_rec_cb_grow(0, 0) == 1u);
    assert(vk_rec_cb_grow(5, 0) == 1u);
    assert(vk_rec_cb_grow(16, 0) == 1u);
    assert(vk_rec_cb_grow(0, 1) == 16u);
    assert(vk_rec_cb_grow(1, 1) == 15u);
    assert(vk_rec_cb_grow(15, 1) == 1u);
    assert(vk_rec_cb_grow(16, 1) == 16u);
    assert(vk_rec_cb_grow(32, 1) == 16u);

    puts("rec_sync PASS");
    return 0;
}
