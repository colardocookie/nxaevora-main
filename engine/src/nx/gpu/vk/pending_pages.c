/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
#include <stdlib.h>
#include "nx/gpu/vk/pend_bitmap.h"
#include "nx/gpu/vk/pending_pages.h"
#include "nx/hle/services/nvdrv.h"
#include "nx/runtime/platform/log.h"

int g_perf_pend_bitmap;
PendPages g_pend_any;
#define LEAF_PAGES  4096u
#define TABLE_PAGES ((u64)LEAF_PAGES << 16) /* the pages a table's leaves cover: 2^40 bytes, all of the GPU's */
struct PendLeaf {
    u32 count[LEAF_PAGES];      /* the results covering each page */
    u16 group[LEAF_PAGES / 64]; /* each group's pages with a count */
    u32 pages;                  /* the leaf's pages with a count */
};
typedef struct {
    u64 bits[LEAF_PAGES / 64];  /* 512 B at offset 0: bit i set iff count[i] != 0 */
    u32 pages;                  /* 4 B at offset +512: number of nonzero pages in leaf */
    u32 count[LEAF_PAGES];      /* 16,384 B cold: only touched on add/remove/remap */
} PendLeafBit;

/* A table stores either layout through PendLeaf pointers. Never reinterpret existing allocations on a mode change. */
static inline int pend_use_bitmap(PendPages* t) {
    if (!t->mode_set) {
        t->bitmap = (u8)(g_perf_pend_bitmap != 0);
        t->mode_set = 1;
    }
    return t->bitmap;
}

/* the tables that count guest pages, each listed when it first gains one, for pend_remap to redo their GPU pages; and
   SNX_ALIAS_CHECK, which has pend_hit answer the old way too, translating the GPU range, and warn when only that way
   finds a result (-1 until read) */
static struct {
    PendPages* table[8];
    u32 n;
    int check;
} g_pending_pages = {{0}, 0, -1};

/* page p's count, 0 when no leaf holds it */
static u32 leaf_count(const PendPages* t, PendLeaf* const* leaf, u64 p) {
    const PendLeaf* l = leaf[p >> 12];
    if (!l) return 0;
    return t->bitmap ? ((const PendLeafBit*)l)->count[p & (LEAF_PAGES - 1u)]
                     : l->count[p & (LEAF_PAGES - 1u)];
}

static PendLeafBit* bit_leaf(PendLeaf** slot, int create) {
    PendLeafBit* l = (PendLeafBit*)*slot;
    if (!l && create) {
        if (!(l = calloc(1, sizeof *l))) fatal("vulkan: out of memory for pending result pages");
        *slot = (PendLeaf*)l;
    }
    return l;
}
static void bit_count_set(PendLeafBit* l, u32 i, u32 v) {
    u32 before = l->count[i];
    l->count[i] = v;
    if (!before != !v) {
        if (v) {
            l->bits[i >> 6] |= 1ull << (i & 63u);
            l->pages++;
        } else {
            l->bits[i >> 6] &= ~(1ull << (i & 63u));
            l->pages--;
        }
    }
}
static void leaf_set_bit(PendLeaf** leaf, u64 p, u32 v) {
    PendLeafBit* l = bit_leaf(&leaf[p / LEAF_PAGES], v != 0);
    if (l) bit_count_set(l, (u32)(p % LEAF_PAGES), v);
}
static int leaves_add_bit(PendLeaf** leaf, u64 first, u64 last, int delta) {
    int gained = 0;
    for (u64 p = first; p <= last;) {
        u64 end = p | (LEAF_PAGES - 1u), stop = last < end ? last : end;
        PendLeafBit* l = bit_leaf(&leaf[p / LEAF_PAGES], delta > 0);
        if (l) {
            for (; p <= stop; p++) {
                u32 i = (u32)(p % LEAF_PAGES), prev = l->count[i];
                u32 next = (u32)((i64)prev + delta);
                gained |= delta > 0 && !prev && next;
                bit_count_set(l, i, next);
            }
        }
        p = stop + 1;
    }
    return gained;
}
/* page p's count becomes v, and the leaf's counts of pages with one follow */
static void leaf_set(PendPages* t, PendLeaf** leaf, u64 p, u32 v) {
    if (pend_use_bitmap(t)) {
        leaf_set_bit(leaf, p, v);
        return;
    }
    PendLeaf* l = leaf[p / LEAF_PAGES];
    u32 i = (u32)(p % LEAF_PAGES), before;
    if (!l) {
        if (!v) return;
        if (!(l = leaf[p / LEAF_PAGES] = calloc(1, sizeof *l))) fatal("vulkan: out of memory for pending result pages");
    }
    before = l->count[i];
    l->count[i] = v;
    if (!before != !v) {
        int d = v ? 1 : -1;
        l->group[i / 64] = (u16)(l->group[i / 64] + d);
        l->pages = (u32)((i64)l->pages + d);
    }
}
/* pages [first, last], below TABLE_PAGES, gain delta each */
static int leaves_add(PendPages* t, PendLeaf** leaf, u64 first, u64 last, int delta) {
    if (pend_use_bitmap(t)) return leaves_add_bit(leaf, first, last, delta);
    int gained = 0;
    for (u64 p = first; p <= last; p++) {
        u32 prev = leaf_count(t, leaf, p);
        u32 next = (u32)((i64)prev + delta);
        gained |= delta > 0 && !prev && next;
        leaf_set(t, leaf, p, next);
    }
    return gained;
}
static void gain(PendPages* t) {
    __atomic_store_n(&t->gain_gen, t->gain_gen + 1, __ATOMIC_RELAXED);
}
/* whether a page of [first, last], below TABLE_PAGES, has a count, skipping leaves and groups that have none */
static int leaves_hit_bit(PendLeaf* const* leaf, u64 first, u64 last) {
    for (u64 p = first; p <= last;) {
        u64 li = p >> 12, leaf_end = ((li + 1u) << 12) - 1u, stop = last < leaf_end ? last : leaf_end;
        const PendLeafBit* l = (const PendLeafBit*)leaf[li];
        if (l && l->pages) {
            u32 pi = (u32)(p & (LEAF_PAGES - 1u));
            u32 ei = (u32)(stop & (LEAF_PAGES - 1u));
            u32 g = pi >> 6, gend = ei >> 6;
            if (g == gend) {
                if (l->bits[g] & vk_pend_group_mask(pi & 63u, ei & 63u)) return 1;
            } else {
                if (l->bits[g] & vk_pend_group_mask(pi & 63u, 63u)) return 1;
                for (u32 k = g + 1u; k < gend; k++)
                    if (l->bits[k]) return 1;
                if (l->bits[gend] & vk_pend_group_mask(0u, ei & 63u)) return 1;
            }
        }
        p = stop + 1u;
    }
    return 0;
}
static int leaves_hit(PendLeaf* const* leaf, u64 first, u64 last) {
    for (u64 p = first; p <= last;) {
        u64 li = p / LEAF_PAGES, leaf_end = (li + 1) * LEAF_PAGES - 1, stop = last < leaf_end ? last : leaf_end;
        const PendLeaf* l = leaf[li];
        if (l && l->pages)
            while (p <= stop) {
                u32 i = (u32)(p % LEAF_PAGES);
                u64 gstop = p + (63u - (i & 63u)) < stop ? p + (63u - (i & 63u)) : stop;
                if (!l->group[i / 64]) {
                    p = gstop + 1;
                    continue;
                }
                for (; p <= gstop; p++)
                    if (l->count[p % LEAF_PAGES]) return 1;
            }
        p = stop + 1;
    }
    return 0;
}
/* pages [first, last] of one table gain delta each: those past TABLE_PAGES in its overflow */
static void count_pages(PendPages* t, u64 first, u64 last, int delta) {
    int gained = 0;
    t->total += (last - first + 1) * (u64)(i64)delta;
    if (last >= TABLE_PAGES) {
        t->overflow += (last - (first > TABLE_PAGES ? first : TABLE_PAGES) + 1) * (u64)(i64)delta;
        gained = delta > 0;
        last = TABLE_PAGES - 1;
    }
    if (first < TABLE_PAGES) gained |= leaves_add(t, t->leaf, first, last, delta);
    if (gained) gain(t);
}
/* GPU pages that show guest pages a result gained or lost: they gain or lose it in its table and in the ones counting
   it as well */
typedef struct {
    PendPages* t;
    int delta;
} AliasAdd;
static void alias_add(void* ctx, u64 gva, u64 n) {
    const AliasAdd* a = ctx;
    for (PendPages* t = a->t; t; t = t->also) leaves_add(t, t->gpu, gva >> 12, (gva + n - 1) >> 12, a->delta);
}
/* the guest pages [first, last] gain or lose a result, and so does every GPU page showing one of them: the aliases are
   found here, once for a result, so that pend_hit, asked far more often, needs no translation */
static int add_pages(void* table, u64 first, u64 last, int delta) {
    AliasAdd a;
    for (PendPages* t = table; t; t = t->also) {
        count_pages(t, first, last, delta);
        if (!t->listed) {
            if (g_pending_pages.n == sizeof g_pending_pages.table / sizeof *g_pending_pages.table)
                fatal("vulkan: more tables of pending result pages than pend_remap has room for");
            g_pending_pages.table[g_pending_pages.n++] = t;
            t->listed = 1;
        }
    }
    if (first >= TABLE_PAGES) return 0; /* the overflow answers for them */
    if (last >= TABLE_PAGES) last = TABLE_PAGES - 1;
    a.t = table;
    a.delta = delta;
    gmmu_aliases(first << 12, (last - first + 1) << 12, alias_add, &a);
    return 0;
}
/* calls fn for each run of guest pages behind [gva, gva + size), skipping unmapped GPU pages, until it returns nonzero */
static int each_run(u64 gva, u64 size, int (*fn)(void* t, u64 first, u64 last, int delta), void* t, int delta) {
    u64 a = gva, left = gva && size > 0 - gva ? 0 - gva : size; /* up to the top of the address space */
    while (left) {
        u64 cpu, n = gmmu_run(a, left, &cpu);
        if (!n) { /* an unmapped page: nothing of guest memory behind it */
            n = 0x1000 - (a & 0xFFF);
            if (n >= left) break;
        } else if (fn(t, cpu >> 12, (cpu + n - 1) >> 12, delta))
            return 1;
        a += n;
        left -= n;
    }
    return 0;
}
/* a result added counts in the table it is added to and in the one counting it as well: g_pend_any.adds unchanged is
   then no result of any kind added (tex_resolve and stage_set in render.c keep what they read while it is) */
static void count_add(PendPages* t, int delta) {
    if (delta <= 0) return;
    /* vk_lock serializes writers. Report span checks sample adds without that lock. */
    __atomic_store_n(&t->adds, t->adds + 1, __ATOMIC_RELAXED);
    if (t->also) __atomic_store_n(&t->also->adds, t->also->adds + 1, __ATOMIC_RELAXED);
}
void pend_add(PendPages* t, u64 gva, u64 size, int delta) {
    count_add(t, delta);
    each_run(gva, size, add_pages, t, delta);
}
/* whether a guest page of [first, last] has a count: pend_hit's answer before the GPU pages, for SNX_ALIAS_CHECK */
static int hit_pages(void* table, u64 first, u64 last, int delta) {
    const PendPages* t = table;
    (void)delta;
    if (first >= TABLE_PAGES) return 0;
    if (last >= TABLE_PAGES) last = TABLE_PAGES - 1;
    return t->bitmap ? leaves_hit_bit(t->leaf, first, last) : leaves_hit(t->leaf, first, last);
}
/* the GPU pages of [gva, gva + size), up to the top of the address space, as the GMMU numbers them, dropping the bits
   past its 40 (nvdrv.c): one range, or two where they wrap. Returns how many */
static int gpu_ranges(u64 gva, u64 size, u64 r[4]) {
    u64 first = gva >> 12, last = (gva + size - 1 < gva ? ~0ull : gva + size - 1) >> 12;
    if (last - first >= TABLE_PAGES - 1) {
        r[0] = 0;
        r[1] = TABLE_PAGES - 1;
        return 1;
    }
    first &= TABLE_PAGES - 1;
    last &= TABLE_PAGES - 1;
    r[0] = first;
    r[1] = first <= last ? last : TABLE_PAGES - 1;
    r[2] = 0;
    r[3] = last;
    return first <= last ? 1 : 2;
}
static int alias_check_on(void) {
    if (g_pending_pages.check < 0) {
        const char* e = getenv("SNX_ALIAS_CHECK");
        g_pending_pages.check = e && *e && *e != '0';
        if (g_pending_pages.check) LOG("vulkan: SNX_ALIAS_CHECK: pending results are checked through the GMMU too\n");
    }
    return g_pending_pages.check;
}
int pend_hit(const PendPages* t, u64 gva, u64 size) {
    u64 r[4];
    int n, i;
    if (!t->total || !size) return 0;
    if (t->overflow) return 1;
    if (t->bitmap) {
        const u64 end = gva + size - 1u;
        if (end >= gva && (end >> 40) == 0u) {
            const u64 first = gva >> 12, last = end >> 12;
            if ((first >> 6) == (last >> 6)) {
                const PendLeafBit* l = (const PendLeafBit*)t->gpu[first >> 12];
                if (l && (l->bits[(first >> 6) & 63u] & vk_pend_group_mask((u32)(first & 63u), (u32)(last & 63u))))
                    return 1;
            } else if (leaves_hit_bit(t->gpu, first, last)) {
                return 1;
            }
            if (g_pending_pages.check == 0) return 0;
        } else {
            for (i = 0, n = gpu_ranges(gva, size, r); i < n; i++)
                if (leaves_hit_bit(t->gpu, r[2 * i], r[2 * i + 1])) return 1;
        }
    } else {
        for (i = 0, n = gpu_ranges(gva, size, r); i < n; i++)
            if (leaves_hit(t->gpu, r[2 * i], r[2 * i + 1])) return 1;
    }
    if (alias_check_on() && each_run(gva, size, hit_pages, (void*)t, 0)) {
        WARN_LIMIT(16, "vulkan: a result is pending behind GPU range %llx+%llx, but not counted at its GPU pages\n",
                   (unsigned long long)gva, (unsigned long long)size);
        return 1;
    }
    return 0;
}
/* GPU pages from gva on show guest pages from cpu on now: each takes their count */
typedef struct {
    PendPages* t;
    int gained;
} Remap;
static void remap_piece(void* ctx, u64 gva, u64 cpu, u64 n) {
    Remap* remap = ctx;
    PendPages* t = remap->t;
    for (u64 k = 0; k < n >> 12; k++) {
        u64 c = (cpu >> 12) + k;
        u32 v = c < TABLE_PAGES ? leaf_count(t, t->leaf, c) : 0;
        if (v) {
            leaf_set(t, t->gpu, (gva >> 12) + k, v);
            remap->gained = 1;
        }
    }
}
void pend_remap(u64 gva, u64 size) {
    u64 r[4];
    int n, i;
    if (!size) return;
    n = gpu_ranges(gva, size, r);
    for (u32 k = 0; k < g_pending_pages.n; k++) {
        PendPages* t = g_pending_pages.table[k];
        if (!t->total) continue; /* no guest page counted, so no GPU page either */
        Remap remap = {t, 0};
        for (i = 0; i < n; i++) {
            u64 first = r[2 * i], last = r[2 * i + 1];
            for (u64 p = first; p <= last; p++) {
                const PendLeaf* l = t->gpu[p >> 12];
                const u32 pages = !l ? 0u : (t->bitmap ? ((const PendLeafBit*)l)->pages : l->pages);
                if (!pages) {
                    p |= LEAF_PAGES - 1u;
                    continue;
                }
                if (t->bitmap) {
                    const PendLeafBit* lb = (const PendLeafBit*)l;
                    const u32 pi = (u32)(p & (LEAF_PAGES - 1u));
                    if (!lb->bits[pi >> 6]) {
                        p |= 63u;
                        continue;
                    }
                    if ((lb->bits[pi >> 6] >> (pi & 63u)) & 1u) leaf_set_bit(t->gpu, p, 0);
                } else {
                    leaf_set(t, t->gpu, p, 0);
                }
            }
            gmmu_pieces(first << 12, (last - first + 1) << 12, remap_piece, &remap);
        }
        if (remap.gained) gain(t);
    }
}
void pend_add_pages(PendPages* t, u64 first, u64 last, int delta) {
    count_add(t, delta);
    add_pages(t, first, last, delta);
}
void pend_add_va(PendPages* t, u64 gva, u64 size, int delta) {
    count_add(t, delta);
    if (!size) return;
    for (PendPages* u = t; u; u = u->also)
        count_pages(u, gva >> 12, (gva + size - 1 < gva ? ~0ull : gva + size - 1) >> 12, delta);
}
int pend_hit_va(const PendPages* t, u64 gva, u64 size) {
    u64 first = gva >> 12, last = (gva + size - 1 < gva ? ~0ull : gva + size - 1) >> 12;
    if (!t->total) return 0;
    if (t->overflow) return 1;
    if (!size || first >= TABLE_PAGES) return 0;
    if (last >= TABLE_PAGES) last = TABLE_PAGES - 1;
    return t->bitmap ? leaves_hit_bit(t->leaf, first, last) : leaves_hit(t->leaf, first, last);
}
int pend_empty(const PendPages* t) { return !t->total; }
