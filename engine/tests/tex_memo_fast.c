/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/tex_memo_fast.h"
#include <assert.h>
#include <stddef.h>

static uint8_t headers[64];
static int calls, state;
static int written(const uint8_t* p, uint64_t size, uint32_t ws) {
    assert((p == headers || p == headers + 32) && size == 32 && ws == 7);
    calls++;
    return p == headers + 32 ? state : 0;
}
int main(void) {
    int bad = 1;
    assert(!vk_tex_memo_fast_parse(NULL, &bad) && !bad);
    assert(!vk_tex_memo_fast_parse("0", &bad) && !bad);
    assert(vk_tex_memo_fast_parse("1", &bad) && !bad);
    assert(!vk_tex_memo_fast_parse("-1", &bad) && bad);
    assert(!vk_tex_memo_fast_parse("2", &bad) && bad);
    assert(!vk_tex_memo_fast_parse("01", &bad) && bad);
    uint8_t victim = 0;
    assert(vk_tex_memo_way(0, 0, &victim) == 0);
    assert(vk_tex_memo_way(0, 0, &victim) == 1);
    assert(vk_tex_memo_way(1, 0, &victim) == 0);
    assert(vk_tex_memo_way(0, 0, &victim) == 1);
    assert(vk_tex_memo_way(0, 1, &victim) == 1 && victim == 0);
    for (uint32_t i = 0; i < 4096; i++)
        assert(vk_tex_memo_index(i, 0) == vk_tex_memo_index(i, 1) / 2 && vk_tex_memo_index(i, 1) < 2048);
    assert(!vk_tex_memo_headers_clean(3, 4, 1, headers, headers + 32, 7, written));
    assert(!vk_tex_memo_headers_clean(3, 3, 0, headers, headers + 32, 7, written));
    assert(!vk_tex_memo_headers_clean(3, 3, 1, NULL, headers + 32, 7, written));
    assert(!calls);
    for (state = -1; state <= 1; state++)
        assert(vk_tex_memo_headers_clean(3, 3, 1, headers, headers + 32, 7, written) == !state);
    assert(calls == 6);
}
