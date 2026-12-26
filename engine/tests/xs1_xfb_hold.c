/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/xfb_store.h"
#include "nx/gpu/perf_times.h"
#include "common/utilities/endian.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

/* Maxwell AST.128 to position or generic 0, followed by EXIT. */
static void capture(u32 word, u32 n, u32 stride, int expected, const char* path) {
    const u64 sched = 0x001f8000fc0007e0ull;
    u64 program[18] = {0};
    program[10] = program[14] = sched;
    for (u32 i = 0; i < 4; i++)
        program[11 + i + (i == 3)] = 0x0100000000071000ull | ((u64)0x3f800000 << 20) | i;
    program[16] = 0xeff000000007ff00ull | ((u64)word * 4 << 20) | (3ull << 47);
    program[17] = 0xe30000000007000full;
    u8 guest[sizeof program];
    for (size_t i = 0; i < 18; i++) snx_st_le64(guest + i * 8, program[i]);
    ShaderInfo si = {0};
    si.stage_key.clip_enable = SNX_SH_XFB_STORE;
    si.xfb.count[0] = (u8)n;
    si.xfb.stride[0] = (u16)stride;
    for (u32 i = 0; i < n; i++) si.xfb.layout[0][i] = (u8)(word + i);
    size_t words = 0;
    u32* spv = shader_to_spirv(guest, sizeof guest, ST_VS, &si, &words, 0, 1, 1, 1);
    assert(spv && words > 5);
    for (size_t i = 5; i < words; i += spv[i] >> 16) {
        u32 op = spv[i] & 65535, width = spv[i] >> 16;
        assert(width && i + width <= words);
        assert(op != 17 || spv[i + 1] != 53); /* TransformFeedback */
        assert(op != 16 || spv[i + 2] != 11); /* Xfb */
        assert(op != 71 || (spv[i + 2] != 36 && spv[i + 2] != 37)); /* XfbBuffer, XfbStride */
    }
    assert(si.xfb_slots[0][0] == (1u << n) - 1);
    assert(perf_xfb_class(0, 0, 4, 0, 3, 1, stride, 3 * stride, 0, si.xfb_slots[0], NULL) == expected);
    if (path) {
        FILE* f = fopen(path, "wb");
        assert(f && fwrite(spv, 4, words, f) == words);
        fclose(f);
    }
    free(spv);
}

int main(int argc, char** argv) {
    capture(28, 4, 16, PXF_WHOLE, argc > 1 ? argv[1] : NULL);
    capture(32, 4, 16, PXF_WHOLE, argc > 2 ? argv[2] : NULL);
    capture(28, 3, 16, PXF_GAP, NULL);
    capture(32, 3, 16, PXF_GAP, NULL);
    ShXfb key = {0};
    key.stride[0] = 16;
    assert(!xs_slots(&key, 0, 48));
    key.count[0] = 4;
    assert(!xs_slots(&key, 0, 15));
    assert(xs_slots(&key, 0, 48) == 3);
    key.count[0] = 5;
    assert(xs_slots(&key, 0, 48) == 2);
    puts("XS-1 capture coverage passed");
    return 0;
}
