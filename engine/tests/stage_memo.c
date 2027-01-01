/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/stage_memo.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); exit(1); } } while (0)

static void modes(void) {
    const char* values[] = {NULL, "", "0", "1", "2", "3", "4", "03", "01", "-1", "1 ", " 1", "on"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int bad = -1;
        int on = vk_stage_memo_parse(values[i], &bad);
        CHECK(on == (i == 3 ? 1 : i == 4 ? 2 : i == 5 ? 3 : 0) && bad == (i > 5));
        CHECK(vk_stage_memo_eligible(on, 0, 0, 0, 0, 0, 0, 0, 0, 0) == !!on);
    }
    for (unsigned i = 0; i < 512; i++)
        CHECK(vk_stage_memo_eligible(1, i & 1, i & 2, i & 4, i & 8, i & 16, i & 32, i & 64, i & 128, i & 256) ==
              (i == 0));
    CHECK(!vk_stage_memo_unsafe(0, 0, 12, 9, 12, 9));
    CHECK(vk_stage_memo_unsafe(1, 0, 12, 9, 12, 9));
    CHECK(vk_stage_memo_unsafe(0, 1, 12, 9, 12, 9));
    CHECK(vk_stage_memo_unsafe(0, 0, 12, 9, 24, 9));
    CHECK(vk_stage_memo_unsafe(0, 0, 12, 9, 12, 18));
}

static void keys(void) {
    VkStageMemo m = {0};
    VkStageMemoKey k = {.shader_ptr = 55, .cbuf_mask = 0x41, .tex_cb_mask = 1 << 17, .nrt = 8};
    CHECK(!vk_stage_memo_hit(&m, &k));
    vk_stage_memo_store(&m, &k, &k.clock, 0, 7, 9, 0, 0, 0, 0, 0, NULL, 0);
    CHECK(m.valid && !vk_stage_memo_hit(&m, &k));
    k.surf_gen = 7;
    CHECK(vk_stage_memo_hit(&m, &k));
#define MISS(field) do { k.field++; CHECK(!vk_stage_memo_hit(&m, &k)); k.field--; } while (0)
    MISS(shift_bits);
    MISS(aniso);
    MISS(shader_ptr);
    MISS(channel);
    MISS(surf_gen);
    MISS(tic_base);
    MISS(tsc_base);
    MISS(tic_limit);
    MISS(tsc_limit);
    MISS(linked_tsc);
    MISS(tcb);
    MISS(cbuf_mask);
    MISS(dyn_cb_mask);
    MISS(gain_enabled);
    MISS(tex_cb_mask);
    MISS(zt_ptr);
    MISS(zt_writes_mask);
    MISS(nrt);
    for (int j = 0; j < 8; j++) MISS(rt_ptrs[j]);
    for (int i = 0; i < 18; i++) {
        if (i == 0 || i == 6 || i == 17) {
            MISS(cbind[i]);
            MISS(cbind_size[i]);
        } else {
            k.cbind[i]++;
            k.cbind_size[i]++;
            CHECK(vk_stage_memo_hit(&m, &k));
        }
    }
#define CLOCK_CHANGE(field) do { \
    MISS(clock.field); \
    VkStageMemoClock after = k.clock; \
    after.field++; \
    VkStageMemo old = m; \
    vk_stage_memo_store(&old, &k, &after, 0, 7, 9, 0, 0, 0, 0, 0, NULL, 0); \
    CHECK(!old.valid); \
} while (0)
    CLOCK_CHANGE(release_head);
    CLOCK_CHANGE(submit);
    CLOCK_CHANGE(gw);
    CLOCK_CHANGE(cs_adds);
    CLOCK_CHANGE(gfx_adds);
    CLOCK_CHANGE(pending_adds);
    CLOCK_CHANGE(epoch);
    CLOCK_CHANGE(ww_epoch);
    CLOCK_CHANGE(surf_epoch);
    CLOCK_CHANGE(present);
    CLOCK_CHANGE(map_gen);
    k.gain_enabled = 1;
    m.disjoint = 1;
    VkStageMemoClock later = k.clock;
    later.gfx_adds++;
    later.pending_adds++;
    vk_stage_memo_store(&m, &k, &later, 0, 7, 9, 0, 0, 0, 0, 0, NULL, 0);
    CHECK(m.valid);
    k.clock = later;
    CHECK(vk_stage_memo_hit(&m, &k));
    CLOCK_CHANGE(gfx_gain_gen);
    CLOCK_CHANGE(pending_gain_gen);
    m.disjoint = 0;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.dyn_cb_mask = 64;
    k.tex_cb_mask = 64;
    vk_stage_memo_store(&m, &k, &later, 0, 7, 9, 0, 0, 0, 0, 0, NULL, 0);
    MISS(cbind[6]);
    MISS(cbind_size[6]);
#undef CLOCK_CHANGE
#undef MISS
    for (int i = 0; i < 4; i++) {
        VkStageMemo old = m;
        vk_stage_memo_store(&old, &k, &k.clock, i == 0, 7, i != 1, i == 2, 0, i == 3, 0, 0, NULL, 0);
        CHECK(!old.valid);
    }
}

static void outputs(void) {
    static VkStageMemo table[5][VK_STAGE_MEMO_SLOTS];
    VkStageMemo* m = table[0];
    VkStageMemoKey k = {0};
    const uint32_t dyn[4] = {4, 8, 12, 16};
    for (int i = 0; i < 5; i++) {
        unsigned nd = (unsigned)i;
        uint32_t out[5] = {1, 1, 1, 1, 1};
        int ro = 2;
        uint64_t scaled = 0, aspect = 0;
        vk_stage_memo_store(&m[i], &k, &k.clock, 0, 0, 0x100000001ull, 0, 1, 0, 9, 8, dyn, nd);
        CHECK(vk_stage_memo_hit(&m[i], &k) && m[i].set_handle == 0x100000001ull);
        vk_stage_memo_restore(&m[i], NULL, NULL, NULL, NULL, nd);
        vk_stage_memo_restore(&m[i], &ro, &scaled, &aspect, out, nd);
        CHECK(ro == 3 && scaled == 9 && aspect == 8);
        CHECK(!memcmp(out, dyn, nd * sizeof *dyn) && out[nd] == 1);
    }
    vk_stage_memo_store(m, &k, &k.clock, 0, 0, 1, 0, 0, 0, 0, 0, dyn, 5);
    CHECK(!m->valid);
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < VK_STAGE_MEMO_SLOTS; j++) table[i][j].valid = 1;
    vk_stage_memo_invalidate_all(table);
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < VK_STAGE_MEMO_SLOTS; j++) CHECK(!table[i][j].valid);
    for (int i = 0; i < 5; i++) CHECK(!vk_stage_memo_hit(&m[i], &k));
}

static void multi(void) {
    VkStageMemoKey k = {.shader_ptr = 1};
    CHECK(vk_stage_memo_slot(&k) == 0);
    k.multi = 1;
    unsigned slot = vk_stage_memo_slot(&k);
    k.shader_ptr++;
    CHECK(slot != vk_stage_memo_slot(&k));
    VkStageMemo m = {.valid = 1, .disjoint = 1};
    k.gain_enabled = 1;
    m.key = k;
    k.clock.submit++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    m.frame_safe = 1;
    k.clock.release_head++;
    CHECK(vk_stage_memo_hit(&m, &k));
    m.disjoint = 0;
    CHECK(!vk_stage_memo_hit(&m, &k));
    m.disjoint = 1;
    k.clock.pending_gain_gen++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.clock.pending_gain_gen--;
    k.clock.frame_id++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.clock.frame_id--;
    k.clock.retire++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.clock.retire--;
    k.frame_values[4]++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.frame_values[4]--;
    k.frame_values[5]++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.frame_values[5]--;
    k.frame_values[6]++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.frame_values[6]--;
    k.frame_values[7]++;
    CHECK(!vk_stage_memo_hit(&m, &k));
    k.frame_values[7]--;
    CHECK(vk_stage_memo_hit(&m, &k));
}

int main(void) {
    multi();
    modes();
    keys();
    outputs();
    puts("stage_memo PASS");
    return 0;
}
