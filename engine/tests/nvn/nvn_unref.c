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
    nvn_list_unref(&store, hp);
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
    nvn_list_unref(&store, prev);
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

int main(void) {
    test_parse();
    test_marks_toggle_no_leak();
    test_inline_stack_spill_and_mixed_marks(0);
    test_inline_stack_spill_and_mixed_marks(1);
    test_truncated_call_safe();
    test_side_freed_on_last_unref();
    printf("nvn_unref: all tests passed\n");
    return 0;
}
