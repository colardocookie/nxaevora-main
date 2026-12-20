/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

enum { VK_FRAMES_DEFAULT = 2u, VK_FRAMES_MAX = 3u };

/* Set once at startup before creating the device and its frame resources. */
extern uint32_t g_vk_frames;
extern int g_vk_recycle_prewait;

/* Explicit 2 and 3 enable the unlocked wait. Unset and 0 keep the original two-slot path. */
static inline uint32_t vk_frames_parse(const char* value, int* prewait, int* bad) {
    if (bad) *bad = 0;
    if (prewait) *prewait = 0;
    if (!value) return VK_FRAMES_DEFAULT;
    if (value[0] == '0' && !value[1]) return VK_FRAMES_DEFAULT;
    if ((value[0] == '2' || value[0] == '3') && !value[1]) {
        if (prewait) *prewait = 1;
        return (uint32_t)(value[0] - '0');
    }
    if (bad) *bad = 1;
    return VK_FRAMES_DEFAULT;
}

static inline uint32_t vk_frame_next_slot(uint32_t cur, uint32_t frames) {
    return (cur + 1u) % frames;
}

static inline uint32_t vk_frame_slot_age(uint32_t cur, uint32_t age, uint32_t frames) {
    return (cur + frames - age) % frames;
}

static inline uint32_t vk_temporal_stats_spacing(uint32_t frames) {
    return 4u * frames; /* 8 at default frames=2 (unchanged), 12 at frames=3 (2*12 < 61) */
}

static inline uint64_t vk_frame_done_value(int fresh, uint64_t last, uint64_t hold) {
    if (!fresh) return 0;
    return last > hold ? last : hold;
}
