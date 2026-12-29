/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#ifndef SNX_NVN_ASAGIRI_FENCE_MOCKS_H
#define SNX_NVN_ASAGIRI_FENCE_MOCKS_H

static int mock_fences_reset, mock_fences_waited;
static VkResult mock_reset_result;
static VkResult mock_vkResetFences(VkDevice dev, uint32_t count, const VkFence* fences) {
    if (!dev || count != 1 || !fences || !*fences) return VK_ERROR_UNKNOWN;
    mock_fences_reset++;
    return mock_reset_result;
}

static VkResult mock_vkWaitForFences(VkDevice dev, uint32_t count, const VkFence* fences, VkBool32 all,
                                     uint64_t timeout) {
    if (!dev || count != 1 || !fences || !*fences || !all || timeout != UINT64_MAX) return VK_ERROR_UNKNOWN;
    mock_fences_waited++;
    return VK_SUCCESS;
}

PFN_vkResetFences vkResetFences = mock_vkResetFences;
PFN_vkWaitForFences vkWaitForFences = mock_vkWaitForFences;
#endif
