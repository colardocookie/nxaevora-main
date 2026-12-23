// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#ifndef NX_GPU_VK_OUT_POOL_H
#define NX_GPU_VK_OUT_POOL_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* SNX_ARCEUS_PERF_OUT_POOL: 8 power-of-two freelist buckets (512 B .. 64 KiB) for GfxOut blocks under vk_lock. */
#define OUT_POOL_MIN_SHIFT 9u
#define OUT_POOL_BUCKETS   8u
#define OUT_POOL_MAX_BLOCK (1u << (OUT_POOL_MIN_SHIFT + OUT_POOL_BUCKETS - 1u)) /* 65536 B */
#define OUT_POOL_MAX_BYTES (8u << 20)                                           /* 8 MiB */

typedef struct OutPoolNode {
    struct OutPoolNode* next;
} OutPoolNode;

typedef struct OutPool {
    OutPoolNode* head[OUT_POOL_BUCKETS];
    size_t bytes;
    uint64_t hits, misses, returns, bypass;
} OutPool;

/* Strict fail-closed switch parser: ""/"0" -> 0, NULL/"1" -> 1, anything else -> -1. */
static inline int out_pool_key(const char* raw) {
    if (!raw) return 1;
    if (!raw[0] || !strcmp(raw, "0")) return 0;
    if (!strcmp(raw, "1")) return 1;
    return -1;
}

static inline size_t out_pool_bucket_cap(int b) { return (size_t)1u << (OUT_POOL_MIN_SHIFT + (unsigned)b); }

/* Smallest bucket index 0..7 whose capacity >= need, or -1 when outside [1, 65536]. */
static inline int out_pool_bucket(size_t need) {
    if (!need || need > OUT_POOL_MAX_BLOCK) return -1;
    for (int b = 0; b < (int)OUT_POOL_BUCKETS; b++)
        if (out_pool_bucket_cap(b) >= need) return b;
    return -1;
}

/* Only the header is initialized. The caller supplies the payload, even on a pool miss. */
static inline void* out_pool_block(size_t size, size_t hdr_size) {
    void* mem = malloc(size);
    if (mem && hdr_size) memset(mem, 0, hdr_size < size ? hdr_size : size);
    return mem;
}
static inline void* out_pool_alloc(OutPool* p, size_t need, size_t hdr_size, uint32_t* out_cap) {
    int b = out_pool_bucket(need);
    if (b < 0) {
        p->bypass++;
        *out_cap = 0;
        return out_pool_block(need, hdr_size);
    }
    size_t cap = out_pool_bucket_cap(b);
    if (p->head[b]) {
        OutPoolNode* n = p->head[b];
        p->head[b] = n->next;
        p->bytes -= cap;
        p->hits++;
        memset(n, 0, hdr_size < cap ? hdr_size : cap);
        *out_cap = (uint32_t)cap;
        return n;
    }
    void* mem = out_pool_block(cap, hdr_size);
    if (!mem) {
        *out_cap = 0;
        return NULL;
    }
    p->misses++;
    *out_cap = (uint32_t)cap;
    return mem;
}

/* Returns a pooled block to its bucket if within OUT_POOL_MAX_BYTES, else frees it. */
static inline void out_pool_free(OutPool* p, void* ptr, uint32_t pool_cap) {
    if (!ptr) return;
    if (pool_cap) {
        int b = out_pool_bucket(pool_cap);
        if (b >= 0 && out_pool_bucket_cap(b) == (size_t)pool_cap && p->bytes + (size_t)pool_cap <= OUT_POOL_MAX_BYTES) {
            OutPoolNode* n = (OutPoolNode*)ptr;
            n->next = p->head[b];
            p->head[b] = n;
            p->bytes += (size_t)pool_cap;
            p->returns++;
            return;
        }
    }
    free(ptr);
}

/* Frees every block currently cached in the pool (for reset/shutdown). */
static inline void out_pool_drain(OutPool* p) {
    for (unsigned b = 0; b < OUT_POOL_BUCKETS; b++) {
        OutPoolNode* n = p->head[b];
        while (n) {
            OutPoolNode* next = n->next;
            free(n);
            n = next;
        }
        p->head[b] = NULL;
    }
    p->bytes = 0;
}

#endif
