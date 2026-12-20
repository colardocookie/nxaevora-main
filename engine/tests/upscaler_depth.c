/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/upscaler_depth.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    assert(is_depth_fmt(VK_FORMAT_D24_UNORM_S8_UINT));
    assert(is_depth_fmt(VK_FORMAT_D32_SFLOAT_S8_UINT));
    assert(!is_depth_fmt(VK_FORMAT_D16_UNORM));
    assert(!is_depth_fmt(VK_FORMAT_D32_SFLOAT));
    assert(!is_depth_fmt(VK_FORMAT_R32_SFLOAT));
    const uint32_t words[] = {0, 0x800000, 0xffffff};
    uint32_t packed[3];
    float depth[3];
    upscaler_depth_pack(packed, words, 3, VK_FORMAT_D24_UNORM_S8_UINT);
    assert(!memcmp(packed, words, sizeof words));
    upscaler_depth_pack(depth, words, 3, VK_FORMAT_D32_SFLOAT_S8_UINT);
    assert(depth[0] == 0 && depth[1] > 0.5f && depth[1] < 0.500001f && depth[2] == 1);
    puts("upscaler depth formats passed");
    return 0;
}
