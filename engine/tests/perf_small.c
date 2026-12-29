/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/perf_small.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
typedef unsigned u32;
typedef uint64_t u64;
typedef struct WalkRef WalkRef;
typedef struct {
    u64 addr, pages[2];
    u32 npages, exact_solo;
    WalkRef* hrefs;
} GfxOut;
struct WalkRef {
    GfxOut* o;
    u64 page;
    WalkRef *next, **pprev, *own;
};
int g_perf_small = PSM_HELD_EXACT;
static WalkRef* g_walk_free;
static WalkRef* walk_node(void) {
    WalkRef* r = g_walk_free;
    if (r) g_walk_free = r->own;
    return r ? r : malloc(sizeof *r);
}
#define LOG_LIMIT(...) ((void)0)
#include "index.h"

int main(void) {
    int bad;
    assert(!vk_perf_small_parse(NULL, &bad) && !bad);
    for (int i = 0; i <= 15; ++i) {
        char str[16];
        snprintf(str, sizeof str, "%d", i);
        assert(vk_perf_small_parse(str, &bad) == i && !bad);
        assert(vk_perf_small_mode(i, 1) == i && vk_perf_small_mode(i, 2) == (i & ~4));
    }
    const char* invalid[] = {"16", "-1", "01"};
    for (int i = 0; i < 3; ++i) assert(!vk_perf_small_parse(invalid[i], &bad) && bad);

    GfxOut a[64] = {0};
    u32 seed = 17;
    for (int step = 0; step < 10000; ++step) {
        seed = seed * 1664525u + 1013904223u;
        GfxOut* o = &a[seed >> 26];
        if (o->hrefs) held_index_remove(o);
        if (seed & 1) {
            const u64 page = (seed >> 8) & 127;
            *o = (GfxOut){.addr = ((seed >> 16) & 127) * 4096ull, .npages = 2, .pages = {page, page + 1}};
            held_index_add(o);
            assert(g_held_exact[held_exact_slot(o->addr)] == o);
            int solo = 1;
            for (int i = 0; i < 64; ++i)
                if (a + i != o && a[i].hrefs && a[i].pages[0] <= page + 1 && a[i].pages[1] >= page) {
                    assert(!a[i].exact_solo);
                    solo = 0;
                }
            assert(o->exact_solo == solo);
        }
        for (int i = 0; i < 2048; ++i)
            if (g_held_exact[i]) assert(g_held_exact[i]->hrefs && held_exact_slot(g_held_exact[i]->addr) == i);
    }
    for (int i = 0; i < 64; ++i) held_index_remove(a + i);
    for (int i = 0; i < 2048; ++i) assert(!g_held_exact[i]);
    while (g_walk_free) {
        WalkRef* r = g_walk_free;
        g_walk_free = r->own;
        free(r);
    }
}
