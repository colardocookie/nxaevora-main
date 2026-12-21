// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include "nx/gpu/vk/perf_cpu_fast.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    assert(vk_perf_cpu_fast_parse(NULL) == 3);
    const char* invalid[] = {"", "0", "4", "-1", "abc", "01", "3 ", " 2", "0x3"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; i++) assert(!vk_perf_cpu_fast_parse(invalid[i]));
    for (int mode = 0; mode < 4; mode++) {
        char value[] = {(char)('0' + mode), 0};
        assert(vk_perf_cpu_fast_parse(value) == mode);
        for (int own = 0; own <= 1; own++)
            for (int gpu = 0; gpu <= 1; gpu++)
                for (int ww = -1; ww <= 1; ww++)
                    for (int next = 0; next <= 1; next++) {
                        uint64_t frame = 7 + ((uint64_t)next << 32);
                        assert(vk_staged_frame_can_reuse(mode, own, gpu, ww, 7, frame) ==
                               ((mode & 1) && !own && !gpu && ww == 1 && !next));
                    }
        for (int check = 0; check <= 1; check++) {
            int fast = vk_dyn_fast(mode, check);
            assert(fast == (mode >= 2 && !check));
            for (unsigned mask = 0; mask < 128; mask++) {
                int fresh = mask & 1, valid = !(mask & 2);
                unsigned dirty = (mask & 4) << 7;
                int need = !fast || (mask & 7);
                assert(vk_dyn_vpsc_need(fast, fresh, valid, dirty, 1, mask & 8 ? 16 : 1, 800, 600,
                                        mask & 16 ? 801 : 800, mask & 32 ? 601 : 600, 0, !!(mask & 64)) ==
                       (need || (mask & 120)));
                assert(vk_dyn_rast_need(fast, fresh, valid, dirty, 1, mask & 8 ? 2 : 1) == (need || (mask & 8)));
                assert(vk_dyn_stencil_need(fast, fresh, valid, dirty, 1, !(mask & 8)) == (need || (mask & 8)));
            }
        }
    }
    puts("perf_cpu_fast PASS");
    return 0;
}
