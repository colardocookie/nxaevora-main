// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nx/gpu/vk/hold_walk.h"

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;

static size_t g_alloc_calls;
static size_t g_free_calls;
static int g_fail_alloc;

static void* t_malloc(size_t n) {
    if (g_fail_alloc) return NULL;
    g_alloc_calls++;
    return malloc(n);
}
static void* t_realloc(void* p, size_t n) {
    if (g_fail_alloc) return NULL;
    g_alloc_calls++;
    return realloc(p, n);
}
static void t_free(void* p) {
    if (p) g_free_calls++;
    free(p);
}

typedef struct {
    u64 seq;
    u64 hmark;
    u64 hmark_closure;
    u64 addr, size;
    int held;
} FakeOut;

typedef struct {
    FakeOut* o;
    u8 need;
} HeldPick;

typedef struct {
    HeldPick* v;
    u32 n, cap, direct;
    u64 mark;
    u8 closure;
    HeldPick local[VK_HOLD_WALK_INLINE_CAP];
} HeldSet;

static u32 g_perf_hold_walk;
static u64 g_held_mark;

static u64* held_set_mark(FakeOut* o, const HeldSet* s) {
    return s->closure ? &o->hmark_closure : &o->hmark;
}

static void held_set_init(HeldSet* s, int closure) {
    if (vk_hold_walk_inline_set(g_perf_hold_walk)) {
        s->v = s->local;
        s->cap = VK_HOLD_WALK_INLINE_CAP;
    } else {
        s->v = NULL;
        s->cap = 0;
    }
    s->n = s->direct = 0;
    s->closure = closure != 0;
    s->mark = ++g_held_mark;
    if (!s->mark) s->mark = g_held_mark = 1;
}

static void held_set_free(HeldSet* s) {
    if (s->v && s->v != s->local) t_free(s->v);
    s->v = NULL;
    s->n = s->cap = s->direct = 0;
}

static int held_pick_cmp(const void* a, const void* b) {
    const u64 x = ((const HeldPick*)a)->o->seq, y = ((const HeldPick*)b)->o->seq;
    return (x > y) - (x < y);
}

static void held_set_sort(HeldSet* s) {
    if (s->n <= 1) return;
    if (vk_hold_walk_inline_set(g_perf_hold_walk) && s->n <= VK_HOLD_WALK_INLINE_CAP) {
        for (u32 i = 1; i < s->n; i++) {
            const HeldPick key = s->v[i];
            const u64 seq = key.o->seq;
            u32 j = i;
            while (j > 0 && s->v[j - 1].o->seq > seq) {
                s->v[j] = s->v[j - 1];
                j--;
            }
            s->v[j] = key;
        }
        return;
    }
    qsort(s->v, s->n, sizeof *s->v, held_pick_cmp);
}

static int held_set_push_unique(HeldSet* s, FakeOut* o, int need) {
    if (s->n == s->cap) {
        const u32 cap = s->cap ? s->cap * 2 : 16u;
        HeldPick* v;
        if (s->v == s->local) {
            v = t_malloc((size_t)cap * sizeof *v);
            if (!v) return 0;
            memcpy(v, s->local, (size_t)s->n * sizeof *v);
        } else {
            v = t_realloc(s->v, (size_t)cap * sizeof *v);
            if (!v) return 0;
        }
        s->v = v;
        s->cap = cap;
    }
    s->v[s->n++] = (HeldPick){o, need ? 1 : 0};
    if (need) s->direct++;
    return 1;
}

static int held_set_add(HeldSet* s, FakeOut* o, int need) {
    if (!o || *held_set_mark(o, s) == s->mark) return 1;
    if (!held_set_push_unique(s, o, need)) return 0;
    *held_set_mark(o, s) = s->mark;
    return 1;
}

static void test_parse(void) {
    int bad = -1;
    assert(vk_hold_walk_parse(NULL, &bad) == 7u && bad == 0);
    assert(vk_hold_walk_parse("", &bad) == 0u && bad == 0);
    for (int i = 0; i <= 7; i++) {
        char buf[2] = {(char)('0' + i), '\0'};
        assert(vk_hold_walk_parse(buf, &bad) == (u32)i && bad == 0);
    }
    const char* invalids[] = {"8", "9", "-1", "00", "01", "1x", " 1", "0x7", "true", "on"};
    for (size_t i = 0; i < sizeof invalids / sizeof invalids[0]; i++) {
        assert(vk_hold_walk_parse(invalids[i], &bad) == 0u && bad == 1);
    }
    assert(vk_hold_walk_parse("7", NULL) == 7u);
    assert(vk_hold_walk_parse("9", NULL) == 0u);

    assert(!vk_hold_walk_inline_set(0u));
    assert(!vk_hold_walk_skip_disjoint(0u));
    assert(!vk_hold_walk_shared_map(0u));
    assert(vk_hold_walk_inline_set(1u) && !vk_hold_walk_skip_disjoint(1u) && !vk_hold_walk_shared_map(1u));
    assert(!vk_hold_walk_inline_set(2u) && vk_hold_walk_skip_disjoint(2u) && !vk_hold_walk_shared_map(2u));
    assert(!vk_hold_walk_inline_set(4u) && !vk_hold_walk_skip_disjoint(4u) && vk_hold_walk_shared_map(4u));
    assert(vk_hold_walk_inline_set(7u) && vk_hold_walk_skip_disjoint(7u) && vk_hold_walk_shared_map(7u));

    assert(vk_hold_walk_need_side(0, 0) == 0);
    assert(vk_hold_walk_need_side(1, 0) == 1);
    assert(vk_hold_walk_need_side(0, 1) == 1);
    assert(vk_hold_walk_need_side(1, 1) == 1);
}

static void test_inline_set_and_spill(void) {
    FakeOut items[40];
    memset(items, 0, sizeof items);
    for (u32 i = 0; i < 40; i++) items[i].seq = 1000u - i * 7u;

    /* Bit 0 ON: <= 16 items must do 0 heap allocations. */
    g_perf_hold_walk = VK_HOLD_WALK_INLINE_SET;
    g_alloc_calls = g_free_calls = 0;
    g_fail_alloc = 0;
    HeldSet s;
    held_set_init(&s, 0);
    for (u32 i = 0; i < VK_HOLD_WALK_INLINE_CAP; i++) {
        assert(held_set_add(&s, &items[i], (i & 1) != 0) == 1);
        /* Duplicate add must be ignored. */
        assert(held_set_add(&s, &items[i], 1) == 1);
    }
    assert(s.n == VK_HOLD_WALK_INLINE_CAP && s.direct == VK_HOLD_WALK_INLINE_CAP / 2);
    assert(s.v == s.local && g_alloc_calls == 0);
    held_set_sort(&s);
    for (u32 i = 1; i < s.n; i++) assert(s.v[i - 1].o->seq < s.v[i].o->seq);
    held_set_free(&s);
    assert(g_alloc_calls == 0 && g_free_calls == 0);

    /* Bit 0 ON: spilling past 16 items copies local -> heap and frees cleanly. */
    held_set_init(&s, 0);
    for (u32 i = 0; i < 40; i++) assert(held_set_add(&s, &items[i], 0) == 1);
    assert(s.n == 40 && s.v != s.local && g_alloc_calls >= 2);
    held_set_sort(&s);
    for (u32 i = 1; i < s.n; i++) assert(s.v[i - 1].o->seq < s.v[i].o->seq);
    held_set_free(&s);
    assert(g_free_calls == 1);

    /* Bit 0 ON: OOM on spill leaves local intact and frees without UB. */
    g_alloc_calls = g_free_calls = 0;
    held_set_init(&s, 0);
    for (u32 i = 0; i < VK_HOLD_WALK_INLINE_CAP; i++) assert(held_set_add(&s, &items[i], 0) == 1);
    g_fail_alloc = 1;
    assert(held_set_add(&s, &items[VK_HOLD_WALK_INLINE_CAP], 0) == 0);
    assert(s.n == VK_HOLD_WALK_INLINE_CAP && s.v == s.local);
    g_fail_alloc = 0;
    held_set_free(&s);
    assert(g_free_calls == 0);

    /* Bit 0 disabled: even 1 item allocates on heap. */
    g_perf_hold_walk = 0u;
    g_alloc_calls = g_free_calls = 0;
    held_set_init(&s, 0);
    assert(s.v == NULL && s.cap == 0);
    assert(held_set_add(&s, &items[0], 1) == 1);
    assert(s.v != NULL && s.v != s.local && g_alloc_calls == 1);
    held_set_free(&s);
    assert(g_free_calls == 1);

    /* Wraparound safety on g_held_mark. */
    g_held_mark = ~0ull;
    g_perf_hold_walk = VK_HOLD_WALK_INLINE_SET;
    held_set_init(&s, 0);
    assert(s.mark == 1 && g_held_mark == 1);
    held_set_free(&s);
}

static void test_sort_parity(void) {
    FakeOut items[32];
    memset(items, 0, sizeof items);
    u32 rng = 0x12345678u;
    const u32 counts[] = {0, 1, 2, 3, 7, 15, 16, 17, 32};
    for (size_t c = 0; c < sizeof counts / sizeof counts[0]; c++) {
        const u32 n = counts[c];
        for (u32 i = 0; i < n; i++) {
            rng = rng * 1664525u + 1013904223u;
            items[i].seq = (u64)rng * 13ull + i;
        }
        g_perf_hold_walk = 0u;
        HeldSet s0;
        held_set_init(&s0, 0);
        for (u32 i = 0; i < n; i++) assert(held_set_add(&s0, &items[i], (int)(i & 1)) == 1);
        held_set_sort(&s0);

        g_perf_hold_walk = VK_HOLD_WALK_INLINE_SET;
        HeldSet s1;
        held_set_init(&s1, 0);
        for (u32 i = 0; i < n; i++) assert(held_set_add(&s1, &items[i], (int)(i & 1)) == 1);
        held_set_sort(&s1);

        assert(s0.n == s1.n && s0.direct == s1.direct);
        for (u32 i = 0; i < n; i++) {
            assert(s0.v[i].o == s1.v[i].o && s0.v[i].need == s1.v[i].need);
        }
        held_set_free(&s0);
        held_set_free(&s1);
    }
}

int main(void) {
    test_parse();
    test_inline_set_and_spill();
    test_sort_parity();
    puts("hold_walk: ok");
    return 0;
}
