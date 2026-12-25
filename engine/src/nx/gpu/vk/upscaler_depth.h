/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#ifndef SNX_UPSCALER_DEPTH_H
#define SNX_UPSCALER_DEPTH_H
#include <vulkan/vulkan_core.h>
#include <string.h>

static inline int is_depth_fmt(VkFormat f) {
    return f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT_S8_UINT;
}

/* Preserve the frozen D24 inputs and their checksums. Only the staging copy changes representation. */
static inline void upscaler_depth_pack(void* dest, const uint32_t* src, size_t pixels, VkFormat format) {
    if (format == VK_FORMAT_D24_UNORM_S8_UINT) {
        memcpy(dest, src, pixels * 4);
        return;
    }
    for (size_t i = 0; i < pixels; i++) {
        const float depth = (float)(src[i] & 0xffffffu) / 16777215.0f;
        memcpy((unsigned char*)dest + 4 * i, &depth, sizeof depth);
    }
}
#endif
