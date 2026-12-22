/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include <assert.h>
#include <stddef.h>
#include "nx/gpu/vk/copyable_fast.h"

static void page_checks(void) {
    uint64_t pages[64];
    for (unsigned n = 0; n <= 64; n++) {
        for (unsigned i = 0; i < n; i++) pages[i] = 2 * i + 1;
        for (unsigned key = 0; key <= 2 * n + 1; key++) {
            int expected = (key & 1) && key / 2 < n;
            assert(vk_pages_find(pages, n, key) == (expected ? pages + key / 2 : NULL));
            assert(vk_pages_has(pages, n, key) == expected);
        }
        assert(!vk_pages_has(pages, n, UINT64_MAX));
        if (n) {
            pages[n - 1] = UINT64_MAX;
            assert(vk_pages_find(pages, n, UINT64_MAX) == pages + n - 1);
        }
        if (n >= 3) {
            pages[1] = pages[0];
            const uint64_t* hit = vk_pages_find(pages, n, pages[0]);
            assert(hit == pages || hit == pages + 1);
        }
    }
    assert(vk_single_page_bytes_meet(4, 4, 7, 4, 4, 7));
    assert(vk_single_page_bytes_meet(4, 4, 7, 4096 + 7, 8, 7));
    assert(!vk_single_page_bytes_meet(4, 4, 7, 4096 + 8, 8, 7));
    assert(!vk_single_page_bytes_meet(26, 4, 7, 4096 + 8, 8, 7));
    assert(!vk_single_page_bytes_meet(4, 4, 7, 4096 + 4, 4, 8));
    assert(vk_single_page_bytes_meet(4, 4, UINT64_MAX, 7, 1, UINT64_MAX));
    assert(!vk_single_page_bytes_meet(4, 4, UINT64_MAX, 4096 + 4, 4, UINT64_MAX));
}

int main(void) {
    page_checks();
    const char* values[] = {NULL, "0", "1", "2", "3", "4", "5", "6", "7", "", "01", "8", "07", " 1", "2 ", "-1", "1x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        const int mode = vk_copyable_fast_parse(values[i], &bad);
        assert(mode == (i && i <= 8 ? (int)i - 1 : 0) && bad == (i > 8));
        assert(vk_copyable_fast_range(mode) == !!(mode & 4));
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
