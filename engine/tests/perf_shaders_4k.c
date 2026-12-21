// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include "nx/gpu/vk/perf_shaders_4k.h"
#include "nx/gpu/vk/ao_math.h"
#include "nx/gpu/vk/vfog_shaft_math.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int g_perf_shaders_4k;

static void modes(void) {
    assert(vk_shaders_4k_parse(NULL) == 15);
    const char* invalid[] = {"", "01", "00", "16", "100", "0xf", "-1", "+2", " 1", "2 ", "3.0", "4x"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i) assert(!vk_shaders_4k_parse(invalid[i]));
    const int bits[] = {PERF_4K_SHAFT, PERF_4K_MAIN, PERF_4K_FILTER, PERF_4K_FRAGMENT};
    for (int i = 0; i <= 15; ++i) {
        char raw[8];
        snprintf(raw, sizeof raw, "%d", i);
        g_perf_shaders_4k = vk_shaders_4k_parse(raw);
        assert(g_perf_shaders_4k == i);
        for (int b = 0; b < 4; ++b) {
            const VkSpecializationInfo* info = vk_shaders_4k(bits[b]);
            if (!(i & (1 << b))) {
                assert(!info);
                continue;
            }
            assert(info && info->mapEntryCount == 1 && info->dataSize == sizeof(uint32_t));
            const VkSpecializationMapEntry* entry = info->pMapEntries;
            assert(entry->constantID == 0 && entry->offset == 0 && entry->size == info->dataSize);
            assert(*(const uint32_t*)info->pData == 1);
        }
    }
}

static int clamp_coord(int x, int size) { return x < 0 ? 0 : x < size ? x : size - 1; }

/* Encode each clamped source pixel by its linear address. Check every lookup against the direct tap,
   including groups with just one live invocation and the two orientations of the separable blur. */
static void tile(int hx, int hy, int width, int height) {
    const int pitch = 16 + 2 * hx;
    const int count = pitch * (16 + 2 * hy);
    assert(count == (hx == 1 ? 324 : 352));
    for (int y = 0; y < height; y += 16) {
        for (int x = 0; x < width; x += 16) {
            int source[352], seen[352] = {0};
            for (int lane = 0; lane < 256; ++lane) {
                for (int k = lane; k < count; k += 256) {
                    ++seen[k];
                    int qx = clamp_coord(x + k % pitch - hx, width);
                    int qy = clamp_coord(y + k / pitch - hy, height);
                    source[k] = qy * width + qx;
                }
            }
            for (int i = 0; i < count; ++i) assert(seen[i] == 1);
            for (int lane = 0; lane < 256; ++lane) {
                int u = lane % 16, v = lane / 16;
                if (x + u >= width || y + v >= height) continue;
                int center = (v + hy) * pitch + u + hx;
                for (int dy = -hy; dy <= hy; ++dy) {
                    for (int dx = -hx; dx <= hx; ++dx) {
                        int px = x + u + dx, py = y + v + dy;
                        int qx = clamp_coord(px, width), qy = clamp_coord(py, height);
                        if (hx != 1 && (px != qx || py != qy)) continue;
                        int slot = center + dy * pitch + dx;
                        assert(slot >= 0 && slot < count && source[slot] == qy * width + qx);
                        if (hx == 1) {
                            int clamped = (qy - y + 1) * 18 + qx - x + 1;
                            assert(clamped >= 0 && clamped < count && source[clamped] == source[slot]);
                        }
                    }
                }
            }
        }
    }
}

static void weights(void) {
    const float w[] = {1.0f, 0.88249690f, 0.60653066f, 0.32465247f};
    for (int i = -3; i <= 3; ++i) assert(fabsf(w[abs(i)] - ao_blur_spatial(i)) < 1e-7f);
    for (int i = 0; i <= 255; ++i) assert(ao_resolve_value(i / 255.0f, AO_FINAL_POWER, 1.0f) == 1.0f);
    assert(ao_resolve_value(0.5f, AO_FINAL_POWER, 1.25f) > 1.0f);
    const float distances[] = {0.0f, 0.03f, 0.04f, 0.4f, 0.79f, 0.8f, 1.2f};
    for (size_t i = 0; i < sizeof distances / sizeof *distances; ++i) {
        float d = distances[i];
        float factor = vfog_shaft_ray_falloff(d) * vfog_shaft_ray_core(d);
        assert((factor == 0.0f) == (d >= VFOG_SHAFT_RAY_REACH || d <= VFOG_SHAFT_RAY_CORE_INNER));
    }
}

int main(void) {
    modes();
    weights();
    const int sizes[][2] = {{1, 1}, {16, 16}, {17, 33}, {37, 19}};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        tile(1, 1, sizes[i][0], sizes[i][1]);
        tile(3, 0, sizes[i][0], sizes[i][1]);
        tile(0, 3, sizes[i][0], sizes[i][1]);
    }
    puts("perf_shaders_4k passed");
    return 0;
}
