/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>
#include <vulkan/vulkan_core.h>

static inline int vk_atlas_fresh_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if ((value[0] == '0' || value[0] == '1') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_atlas_fresh_check(int enabled, int cpu_mutated, uint32_t fmt, uint32_t levels,
                                       uint32_t layers, uint32_t type, uint64_t size) {
    return enabled && (cpu_mutated || ((fmt == VK_FORMAT_R8_UNORM || fmt == VK_FORMAT_R8G8_UNORM) &&
                                      levels == 1 && layers == 1 && type == VK_IMAGE_VIEW_TYPE_2D &&
                                      size <= (4u << 20)));
}
