/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The pure helpers of the Asagiri engine wave: present_crop_clamp, present_crop_remember and present_crop_reuse
   (gpu/vk/present_crop.h) and
   asagiri_select_device_memory (gpu/nvn/asagiri_memory.h). */
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include "nx/gpu/nvn/asagiri_memory.h"
#include "nx/gpu/vk/present_crop.h"
#include <stdio.h>
#include <string.h>

static unsigned checks, failures;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(c)) {                                                                                                    \
            failures++;                                                                                                \
            fprintf(stderr, "asagiri_wave.c:%d: ", __LINE__);                                                          \
            fprintf(stderr, __VA_ARGS__);                                                                              \
            fputc('\n', stderr);                                                                                       \
        }                                                                                                              \
    } while (0)

static void check_crop_clamp(void) {
    PresentCropRect r = present_crop_clamp(NULL, 1920u, 1080u);
    CHECK(r.x0 == 0u && r.y0 == 0u && r.x1 == 1920u && r.y1 == 1080u, "NULL crop: %u,%u-%u,%u", r.x0, r.y0, r.x1,
          r.y1);

    const int32_t inside[4] = {100, 50, 900, 700};
    r = present_crop_clamp(inside, 1920u, 1080u);
    CHECK(r.x0 == 100u && r.y0 == 50u && r.x1 == 900u && r.y1 == 700u, "inside crop: %u,%u-%u,%u", r.x0, r.y0, r.x1,
          r.y1);

    const int32_t beyond[4] = {100, 50, 2500, 2000};
    r = present_crop_clamp(beyond, 1920u, 1080u);
    CHECK(r.x0 == 100u && r.y0 == 50u && r.x1 == 1920u && r.y1 == 1080u, "clamped crop: %u,%u-%u,%u", r.x0, r.y0, r.x1,
          r.y1);

    const int32_t negative[4] = {-5, 0, 100, 100};
    r = present_crop_clamp(negative, 1920u, 1080u);
    CHECK(r.x0 == 0u && r.y0 == 0u && r.x1 == 1920u && r.y1 == 1080u, "negative origin: %u,%u-%u,%u", r.x0, r.y0,
          r.x1, r.y1);

    const int32_t inverted[4] = {900, 700, 100, 50};
    r = present_crop_clamp(inverted, 1920u, 1080u);
    CHECK(r.x0 == 0u && r.y0 == 0u && r.x1 == 1920u && r.y1 == 1080u, "inverted crop: %u,%u-%u,%u", r.x0, r.y0, r.x1,
          r.y1);

    const int32_t empty[4] = {100, 100, 100, 500};
    r = present_crop_clamp(empty, 1920u, 1080u);
    CHECK(r.x0 == 0u && r.y0 == 0u && r.x1 == 1920u && r.y1 == 1080u, "empty crop: %u,%u-%u,%u", r.x0, r.y0, r.x1,
          r.y1);

    const int32_t outside[4] = {2000, 2000, 2500, 2500};
    r = present_crop_clamp(outside, 1920u, 1080u);
    CHECK(r.x0 == 0u && r.y0 == 0u && r.x1 == 1920u && r.y1 == 1080u, "crop outside: %u,%u-%u,%u", r.x0, r.y0, r.x1,
          r.y1);
}

static void check_crop_last(void) {
    PresentCropLast last;
    memset(&last, 0, sizeof last);
    CHECK(present_crop_reuse(&last, 0x1000u, 1920u, 1080u) == NULL, "reuse with nothing stored");

    const int32_t inside[4] = {100, 50, 900, 700};
    const PresentCropRect r = present_crop_clamp(inside, 1920u, 1080u);
    present_crop_remember(&last, 0x1000u, 1920u, 1080u, r);
    const PresentCropRect* kept = present_crop_reuse(&last, 0x1000u, 1920u, 1080u);
    CHECK(kept && kept->x0 == 100u && kept->y0 == 50u && kept->x1 == 900u && kept->y1 == 700u,
          "stored crop not reused: %u,%u-%u,%u", kept ? kept->x0 : 0u, kept ? kept->y0 : 0u, kept ? kept->x1 : 0u,
          kept ? kept->y1 : 0u);
    CHECK(present_crop_reuse(&last, 0x2000u, 1920u, 1080u) == NULL, "reuse for a different image");
    CHECK(present_crop_reuse(&last, 0x1000u, 1280u, 1080u) == NULL, "reuse for a different width");
    CHECK(present_crop_reuse(&last, 0x1000u, 1920u, 720u) == NULL, "reuse for a different height");
}

static void check_device_memory(void) {
    VkPhysicalDeviceMemoryProperties mp;
    memset(&mp, 0, sizeof mp);
    uint32_t index = 99u;

    mp.memoryTypeCount = 3u;
    mp.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    mp.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    mp.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    CHECK(asagiri_select_device_memory(&mp, &index) == 1, "device-local at 2 not selected (index %u)", index);
    CHECK(index == 2u, "device-local index %u, not 2", index);

    mp.memoryTypeCount = 3u;
    mp.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    mp.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    mp.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    index = 99u;
    CHECK(asagiri_select_device_memory(&mp, &index) == 1, "lowest device-local not selected (index %u)", index);
    CHECK(index == 1u, "lowest device-local index %u, not 1", index);

    mp.memoryTypeCount = 2u;
    mp.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    mp.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    index = 77u;
    CHECK(asagiri_select_device_memory(&mp, &index) == 0, "no device-local returned 1");
    CHECK(index == 77u, "no device-local changed index to %u", index);

    CHECK(asagiri_select_device_memory(NULL, &index) == 0, "NULL properties returned 1");
    CHECK(asagiri_select_device_memory(&mp, NULL) == 0, "NULL out_index returned 1");
}

int main(void) {
    check_crop_clamp();
    check_crop_last();
    check_device_memory();
    if (failures) {
        fprintf(stderr, "%u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("asagiri wave: %u checks passed\n", checks);
    return 0;
}
