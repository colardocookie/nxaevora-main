// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
/* Pure-C helpers for SNX_ARCEUS_PERF_UPSCALER_FAST (default 1): caches the immutable two-channel motion format
   query, merges the duplicate motion2 barrier, and batches the 4 post-evaluate image barriers into one. */
#ifndef SNX_VK_UPSCALER_FAST_H
#define SNX_VK_UPSCALER_FAST_H
#include <stdint.h>

typedef struct {
    int checked;
    int ok;
    uint32_t max_w;
    uint32_t max_h;
} VkUpscalerFmtCache;

/* Strict fail-closed parser: NULL -> 1, ""/"0" -> 0, "1" -> 1, anything else -> 0 (*bad = 1). */
static inline int vk_upscaler_fast_parse(const char* text, int* bad) {
    if (bad) *bad = 0;
    if (!text) return 1;
    if (!*text) return 0;
    if (text[0] == '0' && text[1] == '\0') return 0;
    if (text[0] == '1' && text[1] == '\0') return 1;
    if (bad) *bad = 1;
    return 0;
}

static inline void vk_upscaler_fmt_cache_store(VkUpscalerFmtCache* c, int ok, uint32_t max_w, uint32_t max_h) {
    c->checked = 1;
    c->ok = ok ? 1 : 0;
    c->max_w = ok ? max_w : 0u;
    c->max_h = ok ? max_h : 0u;
}

static inline int vk_upscaler_fmt_cache_fits(const VkUpscalerFmtCache* c, uint32_t w, uint32_t h, uint32_t max_fb_w,
                                             uint32_t max_fb_h) {
    return c->checked && c->ok && w <= c->max_w && h <= c->max_h && w <= max_fb_w && h <= max_fb_h;
}

/* 1 when upscaler_before() can skip its duplicate motion barrier because motion2 already transitioned to COMPUTE. */
static inline int vk_upscaler_skip_before_motion_barrier(int fast, int two_channel) {
    return fast && two_channel;
}

#endif
