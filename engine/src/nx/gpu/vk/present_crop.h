/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* The presented source rectangle, clamped to the image (x0, y0 inclusive; x1, y1 exclusive). */
typedef struct {
    uint32_t x0, y0, x1, y1;
} PresentCropRect;

/* Clamps a present crop as vkr_present_buffer does: a NULL, invalid or empty crop is the whole image. Pure. */
static inline PresentCropRect present_crop_clamp(const int32_t crop[4], uint32_t w, uint32_t h) {
    PresentCropRect rect = {0, 0, w, h};
    if (!crop) return rect;
    if (!(crop[2] > crop[0] && crop[3] > crop[1] && crop[0] >= 0 && crop[1] >= 0)) return rect;
    rect.x0 = (uint32_t)crop[0] < w ? (uint32_t)crop[0] : 0u;
    rect.y0 = (uint32_t)crop[1] < h ? (uint32_t)crop[1] : 0u;
    rect.x1 = (uint32_t)crop[2] < w ? (uint32_t)crop[2] : w;
    rect.y1 = (uint32_t)crop[3] < h ? (uint32_t)crop[3] : h;
    if (rect.x1 <= rect.x0 || rect.y1 <= rect.y0) return (PresentCropRect){0, 0, w, h};
    return rect;
}

/* The last presented external image crop: the clamped rectangle and the image and size it was clamped against. */
typedef struct {
    PresentCropRect crop;
    uintptr_t image;
    uint32_t w, h;
    int valid;
} PresentCropLast;

/* Remembers the clamped crop of the image (w x h). Pure. */
static inline void present_crop_remember(PresentCropLast* last, uintptr_t image, uint32_t w, uint32_t h,
                                         PresentCropRect crop) {
    last->crop = crop;
    last->image = image;
    last->w = w;
    last->h = h;
    last->valid = 1;
}

/* The remembered crop of the same image (w x h), or NULL when the image or size changed or none was stored. Pure. */
static inline const PresentCropRect* present_crop_reuse(const PresentCropLast* last, uintptr_t image, uint32_t w,
                                                        uint32_t h) {
    if (!last || !last->valid || last->image != image || last->w != w || last->h != h) return NULL;
    return &last->crop;
}
