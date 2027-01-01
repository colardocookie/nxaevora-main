// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nx/gpu/nvn/nvn_cmdlist.h"

static void test_parse(void) {
    int bad = -1;
    assert(nvn_perf_unref_parse(NULL, &bad) == 1 && bad == 0);
    assert(nvn_perf_unref_parse("", &bad) == 0 && bad == 0);
    assert(nvn_perf_unref_parse("0", &bad) == 0 && bad == 0);
    assert(nvn_perf_unref_parse("1", &bad) == 1 && bad == 0);
    assert(nvn_perf_unref_parse("1", NULL) == 1);

    const char* invalid[] = {"2", "-1", "01", "10", "true", " 1", "1a"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        bad = 0;
        assert(nvn_perf_unref_parse(invalid[i], &bad) == 0 && bad == 1);
    }
}

/* Recording CALLs while g_nvn_oplist_marks == 0 must set marks_lost = 1 so a later toggle cannot leak children. */
static void test_marks_toggle_no_leak(void) {
    NvnListStore store = {0};
    g_nvn_oplist_marks = 0;
    g_perf_nvn_unref = 0;

    NvnOpList child = {0};
    assert(nvn_oplist_append(&child, NVN_OP_BARRIER, NULL, 0));
    const uint64_t hc = nvn_list_publish(&store, &child);
    assert(hc != 0);

    NvnOpList parent = {0};
    assert(nvn_oplist_append(&parent, NVN_OP_BARRIER, NULL, 0));
    const NvnOpCall call = {hc};
    assert(nvn_oplist_append(&parent, NVN_OP_CALL, &call, sizeof call));
    assert(parent.marks_lost == 1);
    assert(nvn_list_ref(&store, hc));
    const uint64_t hp = nvn_list_publish(&store, &parent);
    assert(hp != 0);
    nvn_list_unref(&store, hc); /* only parent holds child now */
    assert(nvn_list_live(&store) == 2);

    /* Mid-process toggle on: unref must fall back to full walk because parent.marks_lost == 1. */
    g_nvn_oplist_marks = 1;
    g_perf_nvn_unref = 1;
    nvn_list_unref(&store, hp);
    assert(nvn_list_live(&store) == 0);
    assert(store.leaked == 0);
    nvn_list_store_free(&store);
}

/* Wide fan-out (48 CALLs > inline_stack[32]) + deep chain (60 levels) with mixed FENCE/WAIT/BARRIER/CALL ops. */
static void test_inline_stack_spill_and_mixed_marks(int fast_mode) {
    NvnListStore store = {0};
    g_nvn_oplist_marks = 1;
    g_perf_nvn_unref = fast_mode;

    /* 48 children in a single parent list to force inline_stack[32] -> heap spill (32 -> 64). */
    NvnOpList parent = {0};
    for (int i = 0; i < 48; ++i) {
        NvnOpList c = {0};
        assert(nvn_oplist_append(&c, NVN_OP_BARRIER, NULL, 0));
        const uint64_t hc = nvn_list_publish(&store, &c);
        assert(hc != 0);
        if ((i & 3) == 0) {
            const NvnOpFenceSync fs = {0};
            assert(nvn_oplist_append(&parent, NVN_OP_FENCE_SYNC, &fs, sizeof fs));
        } else if ((i & 3) == 1) {
            const NvnOpWaitSync ws = {0};
            assert(nvn_oplist_append(&parent, NVN_OP_WAIT_SYNC, &ws, sizeof ws));
        }
        const NvnOpCall call = {hc};
        assert(nvn_oplist_append(&parent, NVN_OP_CALL, &call, sizeof call));
        assert(nvn_list_ref(&store, hc));
        nvn_list_unref(&store, hc);
    }
    const uint64_t hp = nvn_list_publish(&store, &parent);
    assert(hp != 0);
    assert(nvn_list_live(&store) == 49);
    NvnFreeBatch batch = {0};
    g_nvn_defer_free = 1;
    nvn_list_unref_batch(&store, hp, &batch);
    assert(batch.count == NVN_FREE_BATCH_MAX);
    nvn_free_drain(&batch);
    assert(nvn_list_live(&store) == 0);
    assert(store.leaked == 0);

    /* 60-deep nested chain. */
    uint64_t prev = 0;
    for (int i = 0; i < 60; ++i) {
        NvnOpList node = {0};
        assert(nvn_oplist_append(&node, NVN_OP_BARRIER, NULL, 0));
        if (prev) {
            const NvnOpCall call = {prev};
            assert(nvn_oplist_append(&node, NVN_OP_CALL, &call, sizeof call));
            assert(nvn_list_ref(&store, prev));
            nvn_list_unref(&store, prev);
        }
        prev = nvn_list_publish(&store, &node);
        assert(prev != 0);
    }
    assert(nvn_list_live(&store) == 60);
    nvn_list_unref_batch(&store, prev, &batch);
    assert(batch.count == NVN_FREE_BATCH_MAX);
    nvn_free_drain(&batch);
    g_nvn_defer_free = 0;
    assert(nvn_list_live(&store) == 0);
    assert(store.leaked == 0);
    nvn_list_store_free(&store);
}

/* Truncated CALL payload (0 bytes < sizeof(uint64_t)) must be ignored and never read past header.bytes. */
static void test_truncated_call_safe(void) {
    NvnListStore store = {0};
    g_nvn_oplist_marks = 1;
    g_perf_nvn_unref = 1;

    NvnOpList child = {0};
    assert(nvn_oplist_append(&child, NVN_OP_BARRIER, NULL, 0));
    const uint64_t hc = nvn_list_publish(&store, &child);
    assert(hc != 0);

    NvnOpList l = {0};
    assert(nvn_oplist_append(&l, NVN_OP_CALL, NULL, 0));
    assert(l.cap >= l.used + sizeof(uint64_t));
    memcpy(l.data + l.used, &hc, sizeof(uint64_t));
    const uint64_t h = nvn_list_publish(&store, &l);
    assert(h != 0);
    nvn_list_unref(&store, h);
    /* Truncated CALL must be skipped, leaving child alive. */
    assert(nvn_list_live(&store) == 1);
    nvn_list_unref(&store, hc);
    assert(nvn_list_live(&store) == 0);
    assert(store.leaked == 0);
    nvn_list_store_free(&store);
}

static void test_side_freed_on_last_unref(void) {
    NvnListStore store = {0};
    g_nvn_oplist_marks = 0;
    g_perf_nvn_unref = 0;
    g_nvn_asagiri_native = 1;
    NvnOpList child = {0};
    NvnOpBindTexture bind = {0, 0, 0, 0};
    NvnNativeBindTexture side;
    memset(&side, 0, sizeof side);
    side.header.native_version = NVN_NATIVE_VERSION;
    side.header.native_bytes = (uint32_t)sizeof side;
    assert(nvn_oplist_append(&child, NVN_OP_BIND_TEXTURE, &bind, sizeof bind));
    assert(nvn_oplist_side_append(&child, NVN_OP_BIND_TEXTURE, 0, &side, sizeof side));
    const uint64_t h = nvn_list_publish(&store, &child);
    assert(h != 0 && child.side == NULL && store.slot[0]->list.side != NULL);
    nvn_list_unref(&store, h);
    assert(nvn_list_live(&store) == 0 && store.slot[0]->list.side == NULL && store.slot[0]->list.data == NULL);
    g_nvn_asagiri_native = 0;
    nvn_list_store_free(&store);
}

/* The slot and all recycled buffers can be reused before destruction of the detached tail. */
static void test_detach(void) {
    NvnListStore s = {0};
    NvnFreeBatch batch = {0};
    g_nvn_defer_free = 1;
    g_nvn_asagiri_native = 0;
    NvnOpList l = {0};
    const uint64_t old = nvn_list_publish(&s, &l);
    NvnOpList* saved = &s.slot[0]->list;
    saved->cap = saved->asagiri_flat.cap = NVN_LIST_POOL_MIN_BYTES;
    uint8_t* op = saved->data = malloc(saved->cap);
    uint8_t* flat = saved->asagiri_flat.data = malloc(saved->cap);
    saved->side = calloc(1, sizeof *saved->side);
    saved->side->cap = 512;
    saved->side->data = malloc(512);
    NvnNativeSide* side = saved->side;
    saved->marks = malloc(sizeof *saved->marks);
    saved->asagiri_chunks = malloc(sizeof *saved->asagiri_chunks);
    saved->asagiri_flat.tex_bind_epochs = malloc(sizeof(uint32_t));
    nvn_list_unref_batch(&s, old, &batch);
    assert(batch.count == 1 && !saved->data && !saved->marks && !saved->asagiri_chunks && !saved->side);
    const NvnOpList* tail = &batch.detached[0];
    assert(tail->marks && tail->asagiri_chunks && tail->asagiri_flat.tex_bind_epochs);
    assert(!tail->side && !tail->data && !tail->asagiri_flat.data);
    nvn_list_borrow_open(&s, &l);
    nvn_list_borrow_flat(&s, &l.asagiri_flat);
    assert(l.data == op && l.asagiri_flat.data == flat && l.side == side);
    assert(nvn_oplist_append(&l, NVN_OP_BARRIER, NULL, 0));
    const uint64_t fresh = nvn_list_publish(&s, &l);
    assert(fresh != old && (uint32_t)fresh == (uint32_t)old && !nvn_list_find(&s, old));
    nvn_free_drain(&batch);
    assert(!batch.count && nvn_list_find(&s, fresh)->data == op && saved->asagiri_flat.data == flat);
    assert(op[0] == (uint8_t)NVN_OP_BARRIER || op[sizeof(uint32_t) - 1] == (uint8_t)NVN_OP_BARRIER);
    nvn_list_unref(&s, fresh);
    for (unsigned i = 0; i < NVN_LIST_POOL_MAX + 9; ++i) {
        const uint64_t h = nvn_list_publish(&s, &l);
        NvnOpList* p = &s.slot[0]->list;
        p->data = malloc(NVN_LIST_POOL_MIN_BYTES);
        p->cap = NVN_LIST_POOL_MIN_BYTES;
        p->side = calloc(1, sizeof *p->side);
        p->side->data = malloc(64);
        p->side->cap = 64;
        nvn_list_unref_batch(&s, h, &batch);
        assert(batch.count == (i < NVN_FREE_BATCH_MAX ? i + 1 : NVN_FREE_BATCH_MAX));
    }
    assert(s.op_pool_count == NVN_LIST_POOL_MAX && batch.detached[0].side);
    nvn_list_store_free(&s);
    nvn_free_drain(&batch); /* No access to a freed store. */
    g_nvn_defer_free = 0;
}

/* Called after reserving the index, before writing any list metadata. */
void before_list_init(NvnListStore* s, uint64_t handle) {
    assert(!nvn_list_try_pin(s, handle));
}

static void test_pin_lifetime(void) {
    NvnListStore s = {0};
    NvnOpList list = {0};
    assert(!nvn_list_try_pin(&s, 0));
    assert(nvn_list_enable_pin(&s));
    assert(!nvn_list_try_pin(&s, 0x100000002ull));
    g_nvn_asagiri_native = 1;
    const uint64_t h = nvn_list_publish(&s, &list);
    assert(h == 0x100000002ull && nvn_list_live(&s) == 1);
    assert(!nvn_list_try_pin(&s, h|1) && !nvn_list_try_pin(&s, 2) &&
           !nvn_list_try_pin(&s, h + 2ull*NVN_PIN_CAP));
    assert(nvn_list_try_pin(&s, h) == nvn_list_find(&s, h));
    nvn_list_unref(&s, h); /* pin before owner release */
    assert(nvn_list_slot_state(&s, s.slot[0]) == 0x100000001ull);
    nvn_list_unref(&s, h); /* last release before pin */
    assert(!nvn_list_try_pin(&s, h) && !nvn_list_live(&s));
    uint64_t stale = h;
    for (unsigned i = 0; i < 4096; ++i) {
        const uint64_t current = nvn_list_publish(&s, &list);
        assert((uint32_t)current == 2 && !nvn_list_try_pin(&s, stale));
        assert(nvn_list_try_pin(&s, current));
        nvn_list_unref(&s, current);
        nvn_list_unref(&s, current);
        stale = current;
    }
    s.next_generation = UINT32_MAX;
    NvnOpPool pool = {.pool=12345, .generation=6, .native_epoch=7};
    assert(nvn_oplist_append(&list, NVN_OP_SET_TEXTURE_POOL, &pool, sizeof pool));
    assert(nvn_list_publish(&s, &list) == h);
    const NvnOpList* wrapped = nvn_list_try_pin(&s, h);
    assert(wrapped && wrapped == nvn_list_find(&s, h) && wrapped->last_texture_pool.pool == 12345);
    assert(!nvn_list_try_pin(&s, stale));
    nvn_list_unref(&s, h);
    nvn_list_unref(&s, h);
    nvn_list_store_free(&s);
    assert(!s.pins && !nvn_list_try_pin(&s, h));
    g_nvn_asagiri_native = 0;
}

static void test_differential(int pin) {
    NvnListStore s[2] = {0};
    NvnFreeBatch batch = {0};
    uint64_t live[32] = {0};
    uint32_t seed = 0x22b1;
    if (pin) assert(nvn_list_enable_pin(&s[1]));
    g_nvn_oplist_marks = g_perf_nvn_unref = g_nvn_asagiri_native = 1;
    for (unsigned step = 0; step < 100032; ++step) {
        seed = seed * 1664525u + 1013904223u;
        const unsigned idx = step < 100000 ? (seed >> 16) % 32 : step - 100000;
        const uint64_t target = live[(seed >> 8) % 32];
        uint64_t next[2] = {0};
        for (int mode = 0; mode < 2; ++mode) {
            NvnListStore* store = s + mode;
            g_nvn_defer_free = mode;
            if (live[idx]) nvn_list_unref_batch(store, live[idx], &batch);
            if (step >= 100000 || (seed & 7) == 0) continue;
            NvnOpList l = {0};
            nvn_list_borrow_open(store, &l);
            nvn_list_borrow_flat(store, &l.asagiri_flat);
            assert(nvn_oplist_append(&l, NVN_OP_BARRIER, &seed, sizeof seed));
            const NvnOpList* child = nvn_list_find(store, target);
            if (child && child->ops < 8 && child->call_depth < 4) {
                if (seed & 1) {
                    if (store->pins) assert(nvn_list_try_pin(store, target) == child);
                    else assert(nvn_list_ref(store, target));
                    assert(nvn_oplist_append(&l, NVN_OP_CALL, &target, sizeof target));
                } else {
                    uint64_t failed;
                    assert(nvn_oplist_copy_batch(&l, child, store, &failed, &batch));
                }
            }
            next[mode] = nvn_list_publish(store, &l);
            assert(next[mode]);
        }
        assert(next[0] == next[1]);
        live[idx] = next[0];
        assert(s[0].count == s[1].count && s[0].leaked == s[1].leaked && !s[0].leaked);
        assert(s[0].free_count == s[1].free_count && s[0].op_pool_count == s[1].op_pool_count &&
               s[0].side_pool_count == s[1].side_pool_count && s[0].flat_pool_count == s[1].flat_pool_count);
        for (unsigned i = 0; i < s[0].op_pool_count; ++i)
            assert(s[0].op_pool[i].cap == s[1].op_pool[i].cap);
        for (unsigned i = 0; i < s[0].flat_pool_count; ++i)
            assert(s[0].flat_pool[i].cap == s[1].flat_pool[i].cap);
        for (unsigned i = 0; i < s[0].side_pool_count; ++i)
            assert(s[0].side_pool[i]->cap == s[1].side_pool[i]->cap);
        for (unsigned i = 0; i < s[0].free_count; ++i) assert(s[0].free_index[i] == s[1].free_index[i]);
        for (unsigned i = 0; i < s[0].count; ++i) {
            NvnListSlot *a = s[0].slot[i], *b = s[1].slot[i];
            assert(nvn_list_slot_state(s, a) == nvn_list_slot_state(s+1, b) && a->list.used == b->list.used);
            if (a->list.used) assert(!memcmp(a->list.data, b->list.data, a->list.used));
        }
        if (live[idx]) {
            NvnAsagiriBuffer out[2] = {0};
            for (int i = 0; i < 2; ++i) {
                NvnAsagiriSerializer ser = {.store = &s[i]};
                assert(nvn_asagiri_serialize_list(out + i, nvn_list_find(&s[i], live[idx]), NULL, &ser));
            }
            assert(out[0].used == out[1].used && !memcmp(out[0].data, out[1].data, out[0].used));
            for (int i = 0; i < 2; ++i) nvn_asagiri_buffer_free(out + i);
        }
        nvn_free_drain(&batch);
    }
    for (int i = 0; i < 2; ++i) {
        assert(!nvn_list_live(&s[i]));
        nvn_list_store_free(&s[i]);
    }
    g_nvn_defer_free = g_nvn_asagiri_native = 0;
}

int main(void) {
    test_detach();
    test_pin_lifetime();
    test_differential(0);
    test_differential(1);
    test_parse();
    test_marks_toggle_no_leak();
    test_inline_stack_spill_and_mixed_marks(0);
    test_inline_stack_spill_and_mixed_marks(1);
    test_truncated_call_safe();
    test_side_freed_on_last_unref();
    printf("nvn_unref: all tests passed\n");
    return 0;
}
