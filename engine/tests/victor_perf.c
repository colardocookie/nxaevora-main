/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/vk.h"
#include <assert.h>

/* Use a deterministic byte hash to check which ranges the pipeline cache reads. */
u64 vk_hash(const void* p, u64 size) {
    const u8* b = p;
    u64 h = 1;
    while (size--) h = h * 31 + *b++;
    return h;
}

static void check_parse(int (*parse)(const char*, int*)) {
    const char* values[] = {NULL, "", "0", "1", "2", "-1", "on", "true"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        assert(parse(values[i], &bad) == (i == 3));
        assert(bad == (i > 3));
    }
}

int main(void) {
    check_parse(vk_dynamic_vi_parse);
    check_parse(vk_desc_recycle_parse);
    PipeKey live, saved;
    memset(&live, 1, sizeof live);
    memcpy(&saved, &live, sizeof live);
    vk_pipe_key_strip_vi(&saved);
    assert(!vk_pipe_key_eq(&live, &saved, 0));
    assert(vk_pipe_key_hash(&live, 0) == vk_hash(&live, sizeof live));
    assert(vk_pipe_key_hash(&live, 0) != vk_pipe_key_hash(&saved, 0));
    assert(vk_pipe_key_eq(&live, &saved, 1));
    assert(vk_pipe_key_hash(&live, 1) == vk_pipe_key_hash(&saved, 1));
    assert(vk_pf_key_attrs_ok(1, 0, 7) && !vk_pf_key_attrs_ok(0, 0, 7) && vk_pf_key_attrs_ok(0, 7, 7));
    for (size_t i = 0; i < sizeof live; i++) {
        const int vi = i >= offsetof(PipeKey, nattr) && i < offsetof(PipeKey, ncolor);
        assert(((u8*)&saved)[i] == !vi);
        PipeKey other;
        memcpy(&other, &live, sizeof live);
        ((u8*)&other)[i] ^= 1;
        assert(!vk_pipe_key_eq(&other, &live, 0));
        assert(vk_pipe_key_eq(&other, &live, 1) == vi);
        assert((vk_pipe_key_hash(&other, 1) == vk_pipe_key_hash(&live, 1)) == vi);
    }
    return 0;
}
