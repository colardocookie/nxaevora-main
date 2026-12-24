// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#ifndef SNX_NVN_BIND_DEDUPE_H
#define SNX_NVN_BIND_DEDUPE_H
#include <stdint.h>

#define NVN_BIND_DEDUPE_TEX_STORAGE    (1u << 0)
#define NVN_BIND_DEDUPE_UNIFORM_VERTEX (1u << 1)
#define NVN_BIND_DEDUPE_STATE          (1u << 2)

static inline uint32_t nvn_bind_dedupe_parse(const char* v, int* bad) {
    if (bad) *bad = 0;
    if (!v || !*v) return 0;
    if (v[0] >= '0' && v[0] <= '7' && !v[1]) return (uint32_t)(v[0] - '0');
    if (bad) *bad = 1;
    return 0;
}
static inline int nvn_bind_dedupe_tex_storage(uint32_t m) { return (m & NVN_BIND_DEDUPE_TEX_STORAGE) != 0; }
static inline int nvn_bind_dedupe_uniform_vertex(uint32_t m) { return (m & NVN_BIND_DEDUPE_UNIFORM_VERTEX) != 0; }
static inline int nvn_bind_dedupe_state(uint32_t m) { return (m & NVN_BIND_DEDUPE_STATE) != 0; }

static inline int nvn_bind_tex_same(int sent, int dirty, int bound, uint64_t old_handle, uint64_t handle,
                                    int old_plural, int plural, uint32_t base_sent, uint32_t base) {
    return sent && !dirty && bound && old_handle == handle && old_plural == plural && base && base_sent == base;
}
static inline int nvn_bind_buf_same(int sent, int dirty, uint64_t old_addr, uint64_t addr, uint64_t old_size,
                                    uint64_t size, int old_bound, int bound, int old_plural, int plural) {
    return sent && !dirty && old_addr == addr && old_size == size && old_bound == bound && old_plural == plural;
}
/* A short state bind clears the remaining words in the host table. */
static inline int nvn_bind_state_same(int sent, int dirty, int bound, const uint32_t* old, const uint32_t* w,
                                      uint32_t words, uint32_t capacity) {
    if (!sent || dirty || !bound || words > capacity) return 0;
    for (uint32_t i = 0; i < capacity; ++i)
        if (old[i] != (i < words ? w[i] : 0)) return 0;
    return 1;
}
#endif
