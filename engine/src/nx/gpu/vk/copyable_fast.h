/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stddef.h>
#include <stdint.h>

static inline int vk_copyable_fast_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value) return 0;
    if (value[0] >= '0' && value[0] <= '7' && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}
static inline int vk_copyable_fast_check(int mode) { return mode & 1; }
static inline int vk_copyable_fast_blit(int mode) { return (mode & 2) != 0; }
static inline int vk_copyable_fast_range(int mode) { return (mode & 4) != 0; }

/* Sorted uint64_t array membership (replaces libc bsearch + indirect callback). */
static inline const uint64_t* vk_pages_find(const uint64_t* pages, uint32_t n, uint64_t key) {
    if (n <= 8u) {
        for (uint32_t i = 0; i < n; i++) {
            if (pages[i] == key) return pages + i;
            if (pages[i] > key) return NULL;
        }
        return NULL;
    }
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        uint64_t v = pages[mid];
        if (v == key) return pages + mid;
        if (v < key) lo = mid + 1u;
        else hi = mid;
    }
    return NULL;
}

static inline int vk_pages_has(const uint64_t* pages, uint32_t n, uint64_t key) {
    return vk_pages_find(pages, n, key) != NULL;
}

/* Exact byte-level overlap when both [gva, gva+len) and [oaddr, oaddr+osize) each lie inside a single 4 KiB page.
   Preconditions: len > 0, osize > 0, (gva & 4095) + len <= 4096, (oaddr & 4095) + osize <= 4096. */
static inline int vk_single_page_bytes_meet(uint64_t gva, uint64_t len, uint64_t rpage,
                                            uint64_t oaddr, uint64_t osize, uint64_t opage) {
    if (rpage != opage) return 0;
    if (rpage == ~0ull) return gva < oaddr + osize && oaddr < gva + len;
    const uint64_t ra = gva & 4095ull, rb = ra + len;
    const uint64_t oa = oaddr & 4095ull, ob = oa + osize;
    return ra < ob && oa < rb;
}

/* Covering every pixel avoids reading the old rows. The backing can still contain padding. */
static inline int vk_blit_full_overwrite(int enabled, int bl, uint32_t x0, uint32_t y0, uint32_t nb, uint32_t rows,
                                         uint32_t wb, uint32_t pitch, uint32_t h, uint64_t dlo, uint64_t dhi,
                                         uint64_t span) {
    return enabled && !x0 && !y0 && rows == h &&
           (bl ? nb == wb && !dlo && dhi == span : nb == pitch && (uint64_t)pitch * rows == span);
}
static inline int vk_blit_no_padding(uint32_t wb, uint32_t h, uint32_t bh, uint32_t bd, uint32_t z) {
    return !(wb & 63) && bh < 29 && !(h & ((8u << bh) - 1)) && !bd && !z;
}
/* Only complete block rows are padding-free in a single slice with whole GOBs across. */
static inline uint64_t vk_blit_full_gob_bytes(uint32_t wb, uint32_t h, uint32_t bh, uint32_t bd, uint32_t z,
                                              uint64_t span) {
    if ((wb & 63u) || bh >= 29 || bd || z) return 0;
    uint64_t bytes = (uint64_t)wb * (h & ~((8u << bh) - 1));
    return bytes <= span ? bytes : 0;
}
