// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan_core.h>

enum { PERF_4K_SHAFT = 1, PERF_4K_MAIN = 2, PERF_4K_FILTER = 4, PERF_4K_FRAGMENT = 8 };
extern int g_perf_shaders_4k;

static inline int vk_shaders_4k_parse(const char* s) {
    if (!s) return 15;
    if (!*s) return 0;
    if (s[0] >= '0' && s[0] <= '9' && !s[1]) return s[0] - '0';
    if (s[0] == '1' && s[1] >= '0' && s[1] <= '5' && !s[2]) return 10 + s[1] - '0';
    return 0;
}

/* Only the selected stage gets constant 0. All other stages keep their module defaults. */
static inline const VkSpecializationInfo* vk_shaders_4k(int bit) {
    static const uint32_t on = 1;
    static const VkSpecializationMapEntry entry = {0, 0, sizeof on};
    static const VkSpecializationInfo info = {1, &entry, sizeof on, &on};
    return (g_perf_shaders_4k & bit) ? &info : NULL;
}
