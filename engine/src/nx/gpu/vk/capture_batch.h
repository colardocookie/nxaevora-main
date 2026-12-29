/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>
#include <string.h>

enum { VK_XFB_COUNTER_SLOTS = 512u, VK_XFB_BATCH_RANGES = 1024u };

typedef struct {
    uint64_t buf, off, size;
} VkXfbRange;

typedef struct {
    VkXfbRange r[VK_XFB_BATCH_RANGES];
    uint32_t n;
} VkXfbBatch;

typedef struct {
    uint16_t pin_count[VK_XFB_COUNTER_SLOTS];
    uint32_t cursor;
} VkXfbCounterRing;

typedef struct {
    uint16_t slot[4];
    uint8_t valid;
} VkXfbChannel;

static inline int vk_xfb_batch_parse(const char* v, int* bad) {
    *bad = 0;
    if (!v) return 0;
    if (!strcmp(v, "2")) return 2;
    if (!strcmp(v, "1")) return 1;
    if (*v && strcmp(v, "0")) *bad = 1;
    return 0;
}

static inline int vk_xfb_batch_can_keep_open(int mode, int temporal_skin_copy, int rtgi_on) {
    return mode > 0 && !temporal_skin_copy && (!rtgi_on || mode >= 2);
}

static inline int vk_xfb_batch_overlaps(const VkXfbBatch* b, uint64_t buf, uint64_t off, uint64_t size) {
    if (!size) return 0;
    if (off > UINT64_MAX - size || b->n >= VK_XFB_BATCH_RANGES) return 1;
    for (uint32_t i = 0; i < b->n; i++) {
        const VkXfbRange* r = &b->r[i];
        if (r->buf == buf && off < r->off + r->size && r->off < off + size) return 1;
    }
    return 0;
}

static inline void vk_xfb_batch_record(VkXfbBatch* b, uint64_t buf, uint64_t off, uint64_t size) {
    if (!size || b->n >= VK_XFB_BATCH_RANGES) return;
    if (off > UINT64_MAX - size) {
        b->n = VK_XFB_BATCH_RANGES; /* force the following draw to flush too */
        return;
    }
    b->r[b->n++] = (VkXfbRange){buf, off, size};
}

static inline void vk_xfb_batch_reset(VkXfbBatch* b) { b->n = 0; }

static inline int vk_xfb_batch_conflict(const VkXfbBatch* b, const VkXfbRange out[4], uint32_t bound) {
    uint32_t n = b->n;
    for (unsigned i = 0; i < 4; i++) {
        if (!(bound >> i & 1)) continue;
        if (vk_xfb_batch_overlaps(b, out[i].buf, out[i].off, out[i].size)) return 1;
        if (out[i].size && ++n > VK_XFB_BATCH_RANGES) return 1;
    }
    return 0;
}

static inline void vk_xfb_ring_release_buf(VkXfbCounterRing* ring, uint8_t* valid, const uint16_t slot[4], unsigned i) {
    if (*valid >> i & 1) {
        ring->pin_count[slot[i]]--;
        *valid &= (uint8_t)~(1u << i);
    }
}

/* A slot remains live across submissions until all channels' references have been replaced or dropped. */
static inline uint32_t vk_xfb_ring_alloc(VkXfbCounterRing* ring, int* wrap) {
    *wrap = 0;
    for (unsigned i = 0; i < VK_XFB_COUNTER_SLOTS; i++) {
        if (ring->cursor == VK_XFB_COUNTER_SLOTS) {
            ring->cursor = 0;
            *wrap = 1;
        }
        uint32_t s = ring->cursor++;
        if (!ring->pin_count[s]) return s;
    }
    ring->cursor = VK_XFB_COUNTER_SLOTS; /* before any later reuse of the fallback slot */
    *wrap = 1;
    return UINT32_MAX;
}

static inline uint32_t vk_xfb_draw_slot(VkXfbCounterRing* ring, const VkXfbChannel* ch, uint32_t bound, int* wrap) {
    uint32_t s = vk_xfb_ring_alloc(ring, wrap);
    if (s != UINT32_MAX) return s;
    /* At most 128 channels x 4 pins. With every slot pinned, every lane owns a distinct slot.
       Reuse one being replaced after the wrap barrier. Slot zero may belong to another channel. */
    for (unsigned i = 0; i < 4; i++)
        if (bound >> i & 1) return ch->slot[i];
    return 0;
}

static inline void vk_xfb_batch_finish(VkXfbBatch* b, VkXfbCounterRing* ring, VkXfbChannel* ch,
                                       const VkXfbRange out[4], uint32_t bound, uint32_t s) {
    for (unsigned i = 0; i < 4; i++) {
        if (!(bound >> i & 1)) continue;
        vk_xfb_ring_release_buf(ring, &ch->valid, ch->slot, i);
        ch->slot[i] = (uint16_t)s;
        ch->valid |= (uint8_t)(1u << i);
        ring->pin_count[s]++;
        vk_xfb_batch_record(b, out[i].buf, out[i].off, out[i].size);
    }
}

typedef struct {
    uint32_t from, end;
    int read, write;
} VkXfbCounter;

static inline VkXfbCounter vk_xfb_counter(const VkXfbChannel* ch, uint32_t bound, uint32_t resume,
                                          uint32_t slot, unsigned i) {
    const int read = resume >> i & 1;
    if (!ch) return (VkXfbCounter){i * 4, i * 4, read, 1}; /* stock, including gaps */
    const int write = bound >> i & 1;
    return (VkXfbCounter){read ? ch->slot[i] * 16u + i * 4 : 0, write ? slot * 16u + i * 4 : 0, read, write};
}
