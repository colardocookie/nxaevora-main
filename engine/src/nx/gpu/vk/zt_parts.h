/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The parts of a depth target's pixels in the byte order of the save state's file: all depth layers, then all
   stencil layers, each a range of full rows of one layer. No Vulkan type, so the save and its test share it. */
#ifndef SNX_VK_ZT_PARTS_H
#define SNX_VK_ZT_PARTS_H
#include <stdint.h>

enum {
    ZT_PART_ASPECT_DEPTH = 0,
    ZT_PART_ASPECT_STENCIL = 1
};

typedef struct {
    int aspect; /* ZT_PART_ASPECT_DEPTH or ZT_PART_ASPECT_STENCIL */
    uint32_t layer;
    uint32_t y;
    uint32_t rows;
    uint64_t bytes;
} ZtPart;

typedef struct {
    uint32_t sw, sh, layers;
    uint32_t depth_bytes;
    int stencil;
    uint64_t limit;
    int aspect;
    uint32_t layer, y;
} ZtParts;

/* Sets the rule: sw x sh, layers, depth_bytes bytes a depth texel, an optional 1-byte stencil and the limit of a
   part. Returns 0, or -1 on invalid input. */
static inline int zt_parts_init(ZtParts* it, uint32_t sw, uint32_t sh, uint32_t layers, uint32_t depth_bytes,
                                int stencil, uint64_t limit) {
    if (!it || !sw || !sh || !layers || !depth_bytes || !limit) return -1;
    it->sw = sw;
    it->sh = sh;
    it->layers = layers;
    it->depth_bytes = depth_bytes;
    it->stencil = stencil != 0;
    it->limit = limit;
    it->aspect = ZT_PART_ASPECT_DEPTH;
    it->layer = 0;
    it->y = 0;
    return 0;
}

/* The next part: 1 with part, 0 at the end, -1 when one row is larger than the limit. */
static inline int zt_parts_next(ZtParts* it, ZtPart* part) {
    uint32_t aspects, remain, rows;
    uint64_t row, fit;
    if (!it || !part) return -1;
    aspects = it->stencil ? 2u : 1u;
    if (it->aspect < 0 || it->aspect >= (int)aspects || it->layer >= it->layers || it->y >= it->sh) return 0;
    row = (uint64_t)it->sw * (it->aspect == ZT_PART_ASPECT_STENCIL ? 1u : it->depth_bytes);
    if (row > it->limit) return -1;
    fit = it->limit / row;
    remain = it->sh - it->y;
    rows = fit < (uint64_t)remain ? (uint32_t)fit : remain;
    if (!rows) return -1;
    part->aspect = it->aspect;
    part->layer = it->layer;
    part->y = it->y;
    part->rows = rows;
    part->bytes = row * rows;
    it->y += rows;
    if (it->y == it->sh) {
        it->y = 0;
        if (++it->layer == it->layers) {
            it->layer = 0;
            it->aspect++;
        }
    }
    return 1;
}

#endif
