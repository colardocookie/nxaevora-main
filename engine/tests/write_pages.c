/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* The per-page write generations behind gpu_mem_dirty_since: exact per page, at any distance and any range size */
#include "nx/gpu/maxwell/write_pages.h"
#include <stdio.h>
#include <stdlib.h>

static int failures;
static void check(int ok, const char* what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static void subpage_checks(void) {
    static WritePages table;
    WritePages* t = &table;
    const u64 a = (1ull << 24) - 4096; /* final page of the first leaf */
    write_pages_stamp(t, a, 0, 1);
    check(write_pages_set_subpage(t, 1), "zero length does not freeze layout");
    write_pages_stamp(t, a + 63, 1, 1);
    check(!write_pages_set_subpage(t, 0) && t->subpage, "cannot disable after first stamp");
    check(write_pages_since(t, 0, a, 1) && !write_pages_since(t, 0, a + 64, 1), "byte 63");
    write_pages_stamp(t, a + 64, 1, 2);
    check(write_pages_since(t, 1, a + 64, 1) && !write_pages_since(t, 1, a, 64), "byte 64");
    check(write_pages_since(t, 1, a + 63, 2), "query straddles lines");
    write_pages_stamp(t, a + 63, 2, 3);
    check(write_pages_since(t, 2, a, 1) && write_pages_since(t, 2, a + 127, 1), "stamp straddles lines");
    check(!write_pages_since(t, 2, a + 128, 3968), "disjoint suffix");
    write_pages_stamp(t, a + 4095, 4098, 4);
    check(!write_pages_since(t, 3, a, 4032) && write_pages_since(t, 3, a + 4032, 1), "partial head");
    check(write_pages_since(t, 3, a + 5000, 1), "whole middle across leaf boundary");
    check(write_pages_since(t, 3, a + 8192, 1) && !write_pages_since(t, 3, a + 8256, 1), "partial tail");
    write_pages_stamp(t, a, 4096, 5);
    write_pages_stamp(t, a + 192, 1, 6);
    check(write_pages_since(t, 4, a + 256, 1), "newer partial retains earlier whole-page write");
    check(!write_pages_since(t, 5, a + 256, 1) && write_pages_since(t, 5, a, 4096), "after whole page");
    check(!write_pages_since(t, 6, a + 192, 1), "equal generation");
    check(write_pages_since(t, 5, a + 192, ~0ull), "wrapped query includes starting line");
    write_pages_stamp(t, ~0ull - 8, 10, 7);
    check(write_pages_since(t, 6, 0, 0) && !write_pages_since(t, 7, 0, 0), "overflow before empty check");
    write_pages_stamp(t, 1ull << 40, 1, 8);
    check(write_pages_since(t, 7, 0, 1) && !write_pages_since(t, 8, 0, 1), "address limit");
}

/* Compare the hierarchical search against a flat line table across group and leaf boundaries. */
static void differential(void) {
    static WritePages table;
    static u64 line[16384];
    const u64 base = (1ull << 24) - sizeof line * 4;
    u32 seed = 53;
    write_pages_set_subpage(&table, 1);
    for (u64 g = 1; g <= 20000; g++) {
        for (int read = 0; read <= 1; read++) {
            seed = seed * 1664525u + 1013904223u;
            u32 off = seed % (sizeof line * 8 - 16384);
            seed = seed * 1664525u + 1013904223u;
            u32 n = 1 + (seed >> 18);
            u64 since = g > 100 ? g - ((seed >> 4) % 101) : 0;
            int hit = 0;
            for (u32 i = off >> 6; i <= (off + n - 1) >> 6; i++) {
                if (read) hit |= line[i] > since;
                else line[i] = g;
            }
            if (!read) write_pages_stamp(&table, base + off, n, g);
            else check(write_pages_since(&table, since, base + off, n) == hit, "flat line oracle");
        }
    }
}

#ifndef _WIN32
#include <pthread.h>
static WritePages concurrent;
static u64 published;
enum { STAMPS = 100000 };

static u64 address(u64 gen) {
    return ((gen % 32) << 18) + ((gen * 137) % 4096) * 64;
}

static void* reader(void* unused) {
    (void)unused;
    for (u64 g = 1; g <= STAMPS; g++) {
        while (__atomic_load_n(&published, __ATOMIC_ACQUIRE) < g) {}
        if (!write_pages_since(&concurrent, g - 1, address(g), 1)) return &concurrent;
    }
    return NULL;
}

static void stress(void) {
    pthread_t threads[3];
    write_pages_set_subpage(&concurrent, 1);
    for (unsigned i = 0; i < 3; i++)
        if (pthread_create(&threads[i], NULL, reader, NULL)) exit(1);
    for (u64 g = 1; g <= STAMPS; g++) {
        const u64 a = address(g);
        if (g % 11) write_pages_stamp(&concurrent, a, 1, g);
        else write_pages_stamp(&concurrent, a & ~4095ull, 4096, g);
        __atomic_store_n(&published, g, __ATOMIC_RELEASE);
    }
    for (unsigned i = 0; i < 3; i++) {
        void* missed = NULL;
        check(!pthread_join(threads[i], &missed) && !missed, "published write missed by reader");
    }
}
#endif

int main(void) {
    subpage_checks();
    differential();
#ifndef _WIN32
    stress();
#endif
    /* a table that lasts, as the runtime's: nothing frees the leaves it makes */
    static WritePages table;
    WritePages* t = &table;
    const u64 tex = 0x500000000ull, tex_size = 16u << 20; /* a 16 MiB texture */
    u64 g;
    check(!write_pages_since(t, 0, tex, tex_size), "an empty table has no writes");
    write_pages_stamp(t, 63, 1, 1);
    check(!write_pages_set_subpage(t, 1) && write_pages_since(t, 0, 64, 1), "default stays page granular");
    /* constant buffer updates 256 MiB and 1 GiB away shared the texture's slots in the hashed table */
    write_pages_stamp(t, tex + (256u << 20) + 0x40, 0x100, 1);
    write_pages_stamp(t, tex - (1u << 30), 0x10000, 2);
    for (g = 3; g < 5000; g++) write_pages_stamp(t, 0x100000000ull + (g & 63) * 0x1000, 4, g);
    check(!write_pages_since(t, 0, tex, tex_size), "writes elsewhere leave a large range clean");
    write_pages_stamp(t, tex + tex_size - 4, 4, 5000);
    check(write_pages_since(t, 4999, tex, tex_size), "a write in the last page of a large range is seen");
    check(!write_pages_since(t, 5000, tex, tex_size), "a write before since is not");
    check(!write_pages_since(t, 4999, tex, tex_size - 0x1000), "a range ending before the page is clean");
    write_pages_stamp(t, tex + tex_size - 0x800, 0x1000, 5001); /* across two leaves */
    check(write_pages_since(t, 5000, tex + tex_size, 0x1000), "a write is seen in every page it covers");
    check(write_pages_since(t, 5000, tex, tex_size), "and in the leaf it starts in");
    check(!write_pages_since(t, 5000, tex, 0x1000), "an unwritten page of a written leaf is clean");
    check(!write_pages_since(t, 5001, 0, ~0ull), "the whole address space after the latest write is clean");
    check(write_pages_since(t, 5000, 0, ~0ull), "the whole address space sees the latest write");
    /* Partial first and last groups, with a whole leaf between them. */
    u64 base = tex - 65 * 4096;
    write_pages_stamp(t, base + 4095, (4096 + 130) * 4096ull - 4095, 5002);
    for (int i = -1; i <= 4096 + 130; ++i) {
        u64 page = base + i * 4096;
        check(write_pages_since(t, 5001, page, 1) == (i >= 0 && i < 4096 + 130), "stamp bounds");
        check(!write_pages_since(t, 5002, page, 4096), "equal generation");
    }
    write_pages_stamp(t, ~0ull - 8, 10, 5003);
    check(write_pages_since(t, 5002, 0, 1) && !write_pages_since(t, 5003, 0, 1), "wrapped address");
    write_pages_stamp(t, 1ull << 40, 0x1000, 5004);
    check(write_pages_since(t, 5003, tex, 1), "a write past 2^40 reads as covering every page");
    if (!failures) puts("Write generations are kept per page");
    return failures ? 1 : 0;
}
