/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include <stddef.h>
#include "nx/gpu/vk/copyable_fast.h"

int main(void) {
    const char* values[] = {NULL, "0", "1", "2", "3", "", "01", "4", " 1", "2 ", "-1", "1x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        const int mode = vk_copyable_fast_parse(values[i], &bad);
        assert(mode == (i && i <= 4 ? (int)i - 1 : 0) && bad == (i > 4));
        assert(vk_copyable_fast_check(mode) == (mode & 1));
        assert(vk_copyable_fast_blit(mode) == !!(mode & 2));
    }
    for (int bl = 0; bl <= 1; bl++)
        for (unsigned i = 0; i < 128; ++i) {
            int full = vk_blit_full_overwrite(!(i & 1), bl, i & 2, i & 4, i & 8 ? 60 : 64, i & 16 ? 7 : 8,
                                              bl ? 64 : 32, bl ? 32 : 64, 8, i & 32, i & 64 ? 511 : 512, 512);
            assert(full == !(i & (bl ? 127 : 31)));
        }
    assert(!vk_blit_full_overwrite(1, 0, 0, 0, 64, 8, 64, 64, 8, 0, 512, 513));
    assert(!vk_blit_full_overwrite(1, 0, 0, 0, 65536, 65536, 0, 65536, 65536, 0, 0, 0));
    assert(vk_blit_no_padding(64, 8, 0, 0, 0));
    assert(vk_blit_no_padding(128, 32, 2, 0, 0));
    assert(!vk_blit_no_padding(60, 8, 0, 0, 0));
    assert(!vk_blit_no_padding(64, 8, 1, 0, 0));
    assert(!vk_blit_no_padding(64, 8, 0, 1, 0));
    assert(!vk_blit_no_padding(64, 8, 0, 0, 1));
    assert(!vk_blit_no_padding(64, 8, 32, 0, 0));
    assert(vk_blit_full_gob_bytes(7680, 1080, 4, 0, 0, 7680 * 1152) == 7680 * 1024);
    assert(vk_blit_full_gob_bytes(5120, 720, 4, 0, 0, 5120 * 768) == 5120 * 640);
    assert(vk_blit_full_gob_bytes(4096, 1024, 4, 0, 0, 4194304) == 4194304);
    assert(!vk_blit_full_gob_bytes(4096, 1024, 4, 0, 0, 4194303));
    assert(!vk_blit_full_gob_bytes(63, 128, 4, 0, 0, 8192));
    assert(!vk_blit_full_gob_bytes(64, 128, 4, 1, 0, 8192));
    assert(!vk_blit_full_gob_bytes(64, 128, 4, 0, 1, 8192));
    assert(!vk_blit_full_gob_bytes(64, 128, 29, 0, 0, UINT64_MAX));
    assert(!vk_blit_full_gob_bytes(65536, 65544, 0, 0, 0, UINT32_MAX));
}
