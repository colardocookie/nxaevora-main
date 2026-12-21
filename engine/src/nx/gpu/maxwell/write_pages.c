/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
#include "nx/gpu/maxwell/write_pages.h"
#include "nx/gpu/maxwell/write_subpage.h"
#include <stdlib.h>

#define LEAF_PAGES 4096u
#define GROUP_PAGES 64u
struct WritePageLeaf {
    u64 max;
    u64 group_max[LEAF_PAGES / GROUP_PAGES];
    u64 gen[LEAF_PAGES];
};

#define SUB_LINES 64u
typedef struct {
    u64 line[GROUP_PAGES][SUB_LINES];
} WriteSubGroup;

typedef struct {
    WritePageLeaf base;
    u64 whole_gen[LEAF_PAGES];
    WriteSubGroup* sub[LEAF_PAGES / GROUP_PAGES];
} WritePageLeafSub;

int write_pages_set_subpage(WritePages* t, int on) {
    if (t->stamped) return 0;
    t->subpage = !!on;
    return 1;
}

/* The serialized writer publishes a new group's initialized lines once. Subsequent writes to shared lines
   are atomic. Publishing the page generation last makes the corresponding line or whole-page stamp visible. */
static void stamp_subpage(WritePageLeafSub* ls, u64 a, u64 size, u64 page, u64 gen) {
    const u32 qi = page & (LEAF_PAGES - 1), gi = qi / GROUP_PAGES;
    u32 k0, k1;
    int whole;
    write_subpage_line_bounds(a, size, page, 0, &k0, &k1, &whole);
    if (!whole) {
        WriteSubGroup* sg = __atomic_load_n(&ls->sub[gi], __ATOMIC_RELAXED);
        if (sg) {
            for (u32 k = k0; k <= k1; k++)
                __atomic_store_n(&sg->line[qi % GROUP_PAGES][k], gen, __ATOMIC_RELAXED);
        } else if ((sg = calloc(1, sizeof *sg))) {
            for (u32 k = k0; k <= k1; k++) sg->line[qi % GROUP_PAGES][k] = gen;
            __atomic_store_n(&ls->sub[gi], sg, __ATOMIC_RELEASE);
        } else
            whole = 1; /* no line storage: conservatively mark just this page */
    }
    if (whole) __atomic_store_n(&ls->whole_gen[qi], gen, __ATOMIC_RELAXED);
    __atomic_store_n(&ls->base.gen[qi], gen, __ATOMIC_RELEASE);
}

static int subpage_since(const WritePageLeafSub* ls, u64 since, u64 a, u64 size, u64 page, int wrapped) {
    const u32 qi = page & (LEAF_PAGES - 1);
    u32 k0, k1;
    int whole;
    write_subpage_line_bounds(a, size, page, wrapped, &k0, &k1, &whole);
    if (whole) return __atomic_load_n(&ls->base.gen[qi], __ATOMIC_RELAXED) > since;
    if (__atomic_load_n(&ls->base.gen[qi], __ATOMIC_ACQUIRE) <= since) return 0;
    if (__atomic_load_n(&ls->whole_gen[qi], __ATOMIC_RELAXED) > since) return 1;
    const WriteSubGroup* sg = __atomic_load_n(&ls->sub[qi / GROUP_PAGES], __ATOMIC_ACQUIRE);
    if (!sg) return 1;
    for (u32 k = k0; k <= k1; k++)
        if (__atomic_load_n(&sg->line[qi % GROUP_PAGES][k], __ATOMIC_RELAXED) > since) return 1;
    return 0;
}

/* Stamps are taken by one writer at a time (the caller's lock) and read without one: a leaf is published with a
   release store once made, and a page's stamp is stored before its group's and the leaf's newest, so a reader that
   finds the leaf's or the group's newest after since finds the page's too */
void write_pages_stamp(WritePages* t, u64 a, u64 size, u64 gen) {
    u64 p, e;
    if (!size) return;
    t->stamped = 1;
    if (a + size - 1 < a) {
        __atomic_store_n(&t->overflow, gen, __ATOMIC_RELEASE);
        return;
    }
    for (p = a >> 12, e = (a + size - 1) >> 12; p <= e;) {
        u64 end = (p | (LEAF_PAGES - 1)) < e ? p | (LEAF_PAGES - 1) : e;
        WritePageLeaf** slot = &t->leaf[(p >> 12) & 0xFFFF];
        WritePageLeaf* l = p >> 28 ? NULL : __atomic_load_n(slot, __ATOMIC_ACQUIRE);
        if (!l && !(p >> 28)) {
            l = calloc(1, t->subpage ? sizeof(WritePageLeafSub) : sizeof(WritePageLeaf));
            if (l) __atomic_store_n(slot, l, __ATOMIC_RELEASE);
        }
        if (!l) {
            __atomic_store_n(&t->overflow, gen, __ATOMIC_RELEASE);
            return;
        }
        for (u64 group = p; group <= end;) {
            u64 last = (group | (GROUP_PAGES - 1)) < end ? group | (GROUP_PAGES - 1) : end;
            if (t->subpage) {
                for (u64 q = group; q <= last; q++) stamp_subpage((WritePageLeafSub*)l, a, size, q, gen);
            } else {
                for (u64 q = group; q <= last; q++)
                    __atomic_store_n(&l->gen[q & (LEAF_PAGES - 1)], gen, __ATOMIC_RELAXED);
            }
            __atomic_store_n(&l->group_max[(group & (LEAF_PAGES - 1)) / GROUP_PAGES], gen, __ATOMIC_RELEASE);
            group = last + 1;
        }
        __atomic_store_n(&l->max, gen, __ATOMIC_RELEASE);
        p = end + 1;
    }
}
int write_pages_since(const WritePages* t, u64 since, u64 a, u64 size) {
    u64 p, e;
    if (__atomic_load_n(&t->overflow, __ATOMIC_ACQUIRE) > since) return 1;
    if (!size) return 0;
    const int wrapped = a + size - 1 < a;
    e = wrapped ? ~0ull >> 12 : (a + size - 1) >> 12; /* pages past 2^40 were only ever stamped as overflow */
    for (p = a >> 12; p <= e && !(p >> 28);) {
        u64 end = (p | (LEAF_PAGES - 1)) < e ? p | (LEAF_PAGES - 1) : e;
        const WritePageLeaf* l = __atomic_load_n(&t->leaf[p >> 12], __ATOMIC_ACQUIRE);
        if (l && __atomic_load_n(&l->max, __ATOMIC_ACQUIRE) > since)
            for (u64 group = p; group <= end;) {
                u64 group_end = (group | (GROUP_PAGES - 1)) < end ? group | (GROUP_PAGES - 1) : end;
                const u32 gi = (group & (LEAF_PAGES - 1)) / GROUP_PAGES;
                if (__atomic_load_n(&l->group_max[gi], __ATOMIC_ACQUIRE) > since) {
                    if (t->subpage) {
                        for (u64 q = group; q <= group_end; q++)
                            if (subpage_since((const WritePageLeafSub*)l, since, a, size, q, wrapped)) return 1;
                    } else {
                        for (u64 q = group; q <= group_end; q++)
                            if (__atomic_load_n(&l->gen[q & (LEAF_PAGES - 1)], __ATOMIC_RELAXED) > since) return 1;
                    }
                }
                group = group_end + 1;
            }
        p = end + 1;
    }
    return 0;
}
