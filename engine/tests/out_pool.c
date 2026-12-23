// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static void* patterned_alloc(size_t size) {
    void* p = malloc(size);
    if (p) memset(p, 0xa5, size);
    return p;
}
#define malloc patterned_alloc
#include "nx/gpu/vk/out_pool.h"
#undef malloc

typedef struct {
    uint64_t a, b, c;
    uint32_t pool_cap;
    void* next;
} FakeHdr;

static void test_key(void) {
    assert(out_pool_key(NULL) == 1);
    assert(out_pool_key("") == 0);
    assert(out_pool_key("0") == 0);
    assert(out_pool_key("1") == 1);
    assert(out_pool_key("2") == -1);
    assert(out_pool_key("-1") == -1);
    assert(out_pool_key("on") == -1);
    assert(out_pool_key("01") == -1);
    assert(out_pool_key("1 ") == -1);
}

static void test_buckets(void) {
    assert(out_pool_bucket(0) == -1);
    assert(out_pool_bucket(1) == 0 && out_pool_bucket_cap(0) == 512u);
    assert(out_pool_bucket(512) == 0);
    assert(out_pool_bucket(513) == 1 && out_pool_bucket_cap(1) == 1024u);
    assert(out_pool_bucket(1024) == 1);
    assert(out_pool_bucket(1025) == 2 && out_pool_bucket_cap(2) == 2048u);
    assert(out_pool_bucket(4096) == 3 && out_pool_bucket_cap(3) == 4096u);
    assert(out_pool_bucket(32768) == 6 && out_pool_bucket_cap(6) == 32768u);
    assert(out_pool_bucket(65536) == 7 && out_pool_bucket_cap(7) == 65536u);
    assert(out_pool_bucket(65537) == -1);
}

static void test_reuse_and_zero_hdr(void) {
    OutPool p = {0};
    uint32_t cap = 0;
    FakeHdr* h1 = out_pool_alloc(&p, 1500, sizeof(FakeHdr), &cap);
    assert(h1 != NULL && cap == 2048u);
    assert(p.misses == 1 && p.hits == 0 && p.bytes == 0);
    /* Cold allocations clear only the header, just like reused blocks. */
    assert(h1->a == 0 && h1->b == 0 && h1->c == 0);
    uint8_t* tail = (uint8_t*)(h1 + 1);
    assert(tail[0] == 0xa5 && tail[100] == 0xa5);

    h1->a = 0x1122334455667788ull;
    h1->b = 0xdeadbeefcafebabeull;
    h1->c = 0xabcdef0123456789ull;
    h1->pool_cap = cap;
    tail[0] = 0x5a;

    out_pool_free(&p, h1, cap);
    assert(p.returns == 1 && p.bytes == 2048u);

    uint32_t cap2 = 0;
    FakeHdr* h2 = out_pool_alloc(&p, 1200, sizeof(FakeHdr), &cap2);
    assert(h2 == h1 && cap2 == 2048u);
    assert(p.hits == 1 && p.misses == 1 && p.bytes == 0);
    /* Reused header must be zeroed; tail is caller-written. */
    assert(h2->a == 0 && h2->b == 0 && h2->c == 0 && h2->pool_cap == 0 && h2->next == NULL);

    out_pool_free(&p, h2, cap2);
    out_pool_drain(&p);
    assert(p.bytes == 0);
    for (unsigned b = 0; b < OUT_POOL_BUCKETS; b++) assert(p.head[b] == NULL);
}

static void test_bypass_and_cap(void) {
    OutPool p = {0};
    uint32_t cap = 99;
    void* big = out_pool_alloc(&p, OUT_POOL_MAX_BLOCK + 1u, sizeof(FakeHdr), &cap);
    assert(big != NULL && cap == 0 && p.bypass == 1);
    for (size_t i = 0; i < sizeof(FakeHdr); ++i) assert(((uint8_t*)big)[i] == 0);
    assert(((uint8_t*)big)[sizeof(FakeHdr)] == 0xa5);
    out_pool_free(&p, big, cap);
    assert(p.bytes == 0 && p.returns == 0);

    /* Non-exact pool_cap must fall back to free() even when pool is empty. */
    void* odd = calloc(1, 600);
    assert(odd != NULL);
    out_pool_free(&p, odd, 600u);
    assert(p.bytes == 0 && p.returns == 0);

    /* Cap enforcement: 130 x 64 KiB = 8.125 MiB > 8 MiB cap (128 blocks). */
    void* ptrs[130];
    uint32_t caps[130];
    for (int i = 0; i < 130; i++) {
        ptrs[i] = out_pool_alloc(&p, 65536u, sizeof(FakeHdr), &caps[i]);
        assert(ptrs[i] != NULL && caps[i] == 65536u);
    }
    for (int i = 0; i < 130; i++) out_pool_free(&p, ptrs[i], caps[i]);
    assert(p.bytes == OUT_POOL_MAX_BYTES);
    assert(p.returns == 128u);

    out_pool_free(&p, NULL, 0);
    out_pool_drain(&p);
    assert(p.bytes == 0);
}

int main(void) {
    test_key();
    test_buckets();
    test_reuse_and_zero_hdr();
    test_bypass_and_cap();
    puts("out_pool: passed");
    return 0;
}
