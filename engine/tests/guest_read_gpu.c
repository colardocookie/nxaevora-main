/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/guest_read_gpu.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    const char* values[] = {NULL, "0", "1", "2", "3", "", "00", "01", "10", "4", "-1", "+1", " 1", "1 ", "1x"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        int mode = vk_guest_read_gpu_parse(values[i], &bad);
        CHECK(mode == (i && i <= 4 ? (int)i - 1 : 0));
        CHECK(bad == (i > 4));
        CHECK(vk_guest_read_gpu_parse(values[i], NULL) == mode);
        CHECK(vk_guest_read_gpu_copy(mode) == (i == 2 || i == 4));
        CHECK(vk_guest_read_gpu_hash(mode) == (i == 3 || i == 4));
    }
    const uint64_t seed = 0x50454e4447465831ull, high = 1ull << 32;
    uint64_t a = vk_guest_read_gpu_hash_step(seed, 1, 2, 3, 0);
    CHECK(a != vk_guest_read_gpu_hash_step(seed, 1, 2, 3, high));
    CHECK(vk_guest_read_gpu_hash_span(a, 0, 0, 4096) != vk_guest_read_gpu_hash_span(a, 0, 4096, 4096));
    CHECK(vk_guest_read_gpu_hash_span(a, 0, 0, 4096) != vk_guest_read_gpu_hash_span(a, 1, 0, 4096));
    CHECK(vk_guest_read_gpu_hash_span(a, 0, 0, 4096) != vk_guest_read_gpu_hash_span(a, 0, 0, 4095));
    uint64_t b = vk_guest_read_gpu_hash_step(seed, 4, 5, 6, 0);
    CHECK(a == snx_fnv_step(snx_fnv_step(snx_fnv_step(snx_fnv_step(seed, 1), 2), 3), 0));
    CHECK(a != vk_guest_read_gpu_hash_step(seed, high + 1, 2, 3, 0));
    CHECK(a != vk_guest_read_gpu_hash_step(seed, 1, high + 2, 3, 0));
    CHECK(a != vk_guest_read_gpu_hash_step(seed, 1, 2, high + 3, 0));
    CHECK(vk_guest_read_gpu_hash_step(a, 4, 5, 6, 0) != vk_guest_read_gpu_hash_step(b, 1, 2, 3, 0));
    return 0;
}
