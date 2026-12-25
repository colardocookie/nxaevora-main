/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include <stdio.h>
#include "nx/gpu/vk/stage_hash_skip.h"

int main(void) {
    int bad = 1;
    assert(vk_stage_hash_skip_parse(NULL, &bad) == 0 && bad == 0);
    assert(vk_stage_hash_skip_parse("", &bad) == 0 && bad == 0);
    assert(vk_stage_hash_skip_parse("0", &bad) == 0 && bad == 0);
    assert(vk_stage_hash_skip_parse("1", &bad) == 1 && bad == 0);
    assert(vk_stage_hash_skip_parse("2", &bad) == 0 && bad == 1);
    assert(vk_stage_hash_skip_parse("-1", &bad) == 0 && bad == 1);
    assert(vk_stage_hash_skip_parse("true", &bad) == 0 && bad == 1);
    assert(vk_stage_hash_skip_parse("1", NULL) == 1);

    /* Never skip when disabled, owned, or immediate PATCH_MIN promotion. */
    assert(vk_stage_hash_skip_now(0, 0, 0, 3) == 0);
    assert(vk_stage_hash_skip_now(1, 1, 0, 3) == 0);
    assert(vk_stage_hash_skip_now(1, 0, 1, 3) == 0);

    /* Full dynamic cycle: 3 hashed changes, 15 skips, 1 probe -> back to 3 if changed. */
    uint8_t churn = 0;
    for (int f = 0; f < 3; f++) {
        assert(vk_stage_hash_skip_now(1, 0, 0, churn) == 0);
        churn = vk_stage_hash_next_churn(churn, 0, 1);
    }
    assert(churn == 3u);
    for (int f = 0; f < 15; f++) {
        assert(vk_stage_hash_skip_now(1, 0, 0, churn) == 1);
        churn = vk_stage_hash_next_churn(churn, 1, 1);
    }
    assert(churn == 18u);
    assert(vk_stage_hash_skip_now(1, 0, 0, churn) == 0); /* probe frame */
    churn = vk_stage_hash_next_churn(churn, 0, 1);
    assert(churn == 3u); /* still changing -> re-enters 15-frame skip window */

    /* Recovery when a probe sees unchanged bytes: churn resets to 0 immediately. */
    for (int f = 0; f < 15; f++) churn = vk_stage_hash_next_churn(churn, 1, 1);
    assert(churn == 18u);
    churn = vk_stage_hash_next_churn(churn, 0, 0);
    assert(churn == 0u);
    assert(vk_stage_hash_skip_now(1, 0, 0, churn) == 0);

    puts("stage_hash_skip PASS");
    return 0;
}
