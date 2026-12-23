/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/frame_ring.h"
#include <assert.h>
#include <stddef.h>

_Static_assert(VK_FRAMES_MAX * 32768u < (1u << 17), "live descriptor sets must fit the recorder");

int main(void) {
    const char* values[] = {NULL, "0", "2", "3", "", "1", "4", "-1", "03", "3x", "00", " 2"};
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
        int prewait = -1, bad = -1;
        assert(vk_frames_parse(values[i], &prewait, &bad) == (i == 3 ? 3u : 2u));
        assert(prewait == (i == 2 || i == 3));
        assert(bad == (i >= 4));
    }
    assert(vk_frames_parse("3", NULL, NULL) == 3);
    assert(VK_FRAMES_DEFAULT == 2 && VK_FRAMES_MAX == 3);
    for (uint32_t frames = 2; frames <= 3; frames++) {
        uint32_t slot = 0;
        for (uint32_t id = 0; id < 100; id++) {
            assert(slot == id % frames);
            for (uint32_t age = 1; age < frames && age <= id; age++)
                assert(vk_frame_slot_age(slot, age, frames) == (id - age) % frames);
            uint32_t next = vk_frame_next_slot(slot, frames);
            assert(vk_frame_slot_age(next, 1, frames) == slot);
            slot = next;
        }
    }
    assert(!vk_frame_done_value(0, 9, 11));
    assert(!vk_frame_done_value(1, 0, 0));
    assert(vk_frame_done_value(1, 9, 11) == 11);
    assert(vk_frame_done_value(1, UINT64_MAX, 11) == UINT64_MAX);
    assert(vk_frame_done_value(1, 0, UINT64_MAX) == UINT64_MAX);
    assert(vk_temporal_stats_spacing(2) == 8 && vk_temporal_stats_spacing(3) == 12);
    assert(2 * vk_temporal_stats_spacing(VK_FRAMES_MAX) < 61);
}
