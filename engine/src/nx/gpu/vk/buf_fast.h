/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

#define VK_BUF_FAST_EXACT_FUSED  (1u << 0) /* fuse vk_buf_pending + vk_buf_get_input on exact streams */
#define VK_BUF_FAST_TOP_MEMO     (1u << 1) /* gain_gen + dirty/ww validation on g_top_memo + release_head fast-skip */
#define VK_BUF_FAST_OWN_PAGEHASH (1u << 2) /* per-4KiB-page dirty-only hash verification for multi-page own_same */
#define VK_BUF_FAST_MASK         7u

static inline int vk_buf_fast_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] >= '0' && v[0] <= '7' && !v[1]) return v[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* Decide whether a multi-page own buffer qualifies for per-page dirty-only hash check. */
static inline int vk_own_pagehash_eligible(int mode, int is_own, int patched, uint64_t host_off, uint64_t len,
                                           uint64_t patch_min, int ww_on) {
    if (!((unsigned)mode & VK_BUF_FAST_OWN_PAGEHASH) || !is_own || patched || !ww_on || !len || len >= patch_min ||
        len > UINT64_MAX - host_off)
        return 0;
    uint64_t first = host_off >> 12;
    uint64_t last = (host_off + len - 1) >> 12;
    return last > first; /* >= 2 4 KiB pages; single-page buffers hash the whole range in one call */
}

static inline uint32_t vk_own_pagehash_count(uint64_t host_off, uint64_t len) {
    if (!len || len > UINT64_MAX - host_off) return 0;
    return (uint32_t)(((host_off + len - 1) >> 12) - (host_off >> 12) + 1);
}

/* Byte slice [off_out, off_out + len_out) of a buffer at host_off..host_off+len intersecting 4 KiB page idx. */
static inline void vk_own_pagehash_slice(uint64_t host_off, uint64_t len, uint32_t idx, uint64_t* off_out,
                                         uint64_t* len_out) {
    uint64_t page_base = ((host_off >> 12) + idx) << 12;
    uint64_t lo = page_base > host_off ? page_base : host_off;
    uint64_t hi = host_off + len - page_base > 4096 ? page_base + 4096 : host_off + len;
    *off_out = lo - host_off;
    *len_out = hi - lo;
}
