/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#ifndef SNX_NVN_ASAGIRI_MEMORY_H
#define SNX_NVN_ASAGIRI_MEMORY_H
#include <stdint.h>
#include <vulkan/vulkan.h>

/* Selects the lowest memory type index with DEVICE_LOCAL set. Returns 0 when a pointer is NULL or none exists. */
static inline int asagiri_select_device_memory(const VkPhysicalDeviceMemoryProperties* mp, uint32_t* out_index) {
    if (!mp || !out_index) return 0;
    for (uint32_t t = 0; t < mp->memoryTypeCount; t++) {
        if (mp->memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
            *out_index = t;
            return 1;
        }
    }
    return 0;
}

#endif
