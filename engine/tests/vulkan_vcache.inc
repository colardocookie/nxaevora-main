/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/runtime/platform/plat.h"

/* Five indexed draws in four frames. Keep the images separate so reading the pixels cannot
   retire the preceding vertex reads before sync validation sees the following upload. */
static int check_vcache(void) {
    /* CTest requires sync validation. Standalone sanitizer runs can omit the external layer. */
    if (g_settings.vulkan_validation_layer) CHECK(g_vk.sync_validation_active);
    const u64 base = 0x4b0000000ull, cpu = HEAP_BASE + 0x400000;
    const u64 positions = base + 0x4000, colors = base + 0x5000, indices = base + 0x6000;
    const u64 target[5] = {base + 0x8000, base + 0xc000, base + 0x10000, base + 0x14000, base + 0x18000};
    const float pos[] = {-1, -1, 0, 1, 3, -1, 0, 1, -1, 3, 0, 1};
    const float green[] = {0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1};
    const float blue[] = {0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1};
    const float yellow[] = {1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1};
    const u16 triangle[] = {0, 1, 2};
    const float viewport[] = {8, 8, 0.5f, 8, 8, 0.5f};
    const u64 vertex[] = {0xefd9ff800807ff00ull, 0xeff1ff800707ff00ull, /* attribute 0 -> position */
                          0xefd9ff800907ff00ull, 0xeff1ff800807ff00ull, /* attribute 1 -> color */
                          0xe30000000007000full};
    u64 fragment[5];
    RendererPrepare progress;
    do {
        vk_pipeline_prepare(&progress);
        if (!progress.done) plat_yield();
    } while (!progress.done);
    vk_lock();
    const int tracking = vk_written_since(GP(cpu), 4096, 0) >= 0;
    vk_unlock();
    if (!tracking) {
        puts("Skipping vcache because the host has no page write tracking");
        return 77;
    }

    gmmu_map(base, cpu, 0x20000);
    for (u32 i = 0; i < 4; i++) fragment[i] = 0xe000000000070000ull | (0x20ull + i) << 30 | i;
    fragment[4] = 0xe30000000007000full;
    CHECK(mesh_program(base, vertex, 5, 0));
    CHECK(mesh_program(base + 0x1000, fragment, 5, 1));
    CHECK(!gmem_write(positions, pos, sizeof pos));
    CHECK(!gmem_write(colors, green, sizeof green));
    CHECK(!gmem_write(indices, triangle, sizeof triangle));

    GpuChannel* ch = calloc(1, sizeof *ch);
    CHECK(ch);
    ch->id = 123;
    u32* r = ch->r3d;
    r[0x582] = (u32)(base >> 32);
    r[0x583] = (u32)base;
    r[0x850] = 1;
    r[0x851] = 0x1000;
    r[0x64b] = 1;
    r[0x286] = 0x6420;
    r[0x3fd] = r[0x3fe] = POSE_SIDE << 16;
    r[0x680] = 0x1111;
    r[MAXWELL3D_RASTERIZE_ENABLE] = 1;
    memcpy(r + 0x280, viewport, sizeof viewport);
    pose_stream(r, 0, positions, sizeof pos, 16, 1);
    pose_stream(r, 1, colors, sizeof green, 16, 1);
    r[0x5f2] = r[0x5f4] = (u32)(indices >> 32);
    r[0x5f3] = (u32)indices;
    r[0x5f5] = (u32)(indices + sizeof triangle - 1);
    r[0x5f6] = 1;

    /* Hold frame 2 until the frame 3 upload has been submitted. Otherwise a fast device
       can finish the index read before synchronization validation checks the next copy. */
    VkSemaphoreTypeCreateInfo type = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                      .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE};
    VkSemaphoreCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
    VkSemaphore gate;
    CHECK(vkCreateSemaphore(g_vk.dev, &ci, NULL, &gate) == VK_SUCCESS);
    vk_lock();
    /* Keep vk_frame_check from inserting a timing-dependent submit between the two draws. */
    g_perf_submit_ns = UINT64_MAX;
    const u64 drawn = g_vk_drawn;
    u64 before_write = 0, after_write = 0;
    VkVcacheStats start, after[5];
    vk_vcache_get_stats(&start);
    for (u32 i = 0; i < 5; i++) {
        /* Frame 3 changes color with ordinary CPU stores. Rotate the indices too so sync
           validation can identify a concrete read range even for indexed vertex fetches. */
        if (i == 2) {
            memcpy(GP(cpu + (colors - base)), blue, sizeof blue);
            memcpy(GP(cpu + (indices - base)), (const u16[]){1, 2, 0}, sizeof triangle);
        }
        if (i != 4) g_renderer->mem_may_have_changed();
        rt_clear(ch, target[i], POSE_SIDE, POSE_SIDE, 0, 0);
        ch->r3d_dirty = ~0u;
        vk_render_draw(ch, 1, 4, 0, 3, 0, 0, 1);
        CHECK(g_vk_drawn == drawn + i + 1);
        if (i == 3) {
            /* Only gmem_write can end this submission. The old draw must still see blue. */
            before_write = vk_last_submit();
            CHECK(!gmem_write(colors, yellow, sizeof yellow));
            after_write = vk_last_submit();
        } else {
            if (i == 1) vk_submit_after(gate, 1, 2);
            vk_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
            if (i == 2) {
                vk_rec_sync();
                VkSemaphoreSignalInfo go = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO,
                                            .semaphore = gate, .value = 1};
                CHECK(vkSignalSemaphore(g_vk.dev, &go) == VK_SUCCESS);
            }
        }
        vk_vcache_get_stats(&after[i]);
        /* Retire any DMA from guest memory before changing its source. Leave the two
           clean draws in flight until the following upload overwrites their cached input. */
        if (i == 0 || i == 2) vk_wait_submit(vk_last_submit());
    }

    VkBuffer buffer;
    u8* data = vk_readback_buffer(5 * POSE_RGBA, &buffer);
    CHECK(data);
    for (u32 i = 0; i < 5; i++) {
        Surf* rt = vk_rt_find(target[i]);
        CHECK(rt && rt->sw == POSE_SIDE && rt->sh == POSE_SIDE);
        pose_copy_image(rt, buffer, i * POSE_RGBA);
    }
    vk_finish();
    vk_rec_sync();
    vk_readback_ready();
    vkDestroySemaphore(g_vk.dev, gate, NULL);
    const u8 expected[5][4] = {{0, 255, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255},
                               {0, 0, 255, 255}, {255, 255, 0, 255}};
    for (u32 i = 0; i < 5; i++) {
        for (u32 j = 0; j < POSE_RGBA; j += 4) {
            const u8* p = data + i * POSE_RGBA + j;
            if (memcmp(p, expected[i], 4)) {
                fprintf(stderr, "vcache draw %u pixel %u got %u,%u,%u,%u\n", i + 1, j / 4, p[0], p[1], p[2], p[3]);
                CHECK(0);
            }
        }
    }
    vk_unlock();
    /* Exercise teardown of both cache buffers and any imported guest allocation. */
    g_renderer->shutdown();
    vk_rec_sync();
    free(ch);
    CHECK(after[0].uploads == start.uploads + 1 && after[0].dirty_copies == start.dirty_copies + 3);
    CHECK(after[1].uploads == after[0].uploads && after[1].dirty_copies == after[0].dirty_copies);
    CHECK(after[1].hits >= after[0].hits + 3);
    CHECK(after[2].uploads == after[1].uploads + 1 && after[2].dirty_copies == after[1].dirty_copies + 2);
    CHECK(after_write == before_write + 1);
    CHECK(after[3].war_flushes == after[2].war_flushes + 1 && after[3].uploads == after[2].uploads);
    CHECK(after[4].uploads == after[3].uploads + 1 && after[4].dirty_copies == after[3].dirty_copies + 1);
    const u64 host = after[4].host_dma_bytes - start.host_dma_bytes;
    const u64 staged = after[4].stage_dma_bytes - start.stage_dma_bytes;
    CHECK(host + staged == 6 * 4096);
    if (g_perf_vcache & VK_VCACHE_NO_HOST_IMPORT) CHECK(!host);
    CHECK(!vk_rec_submit_failed() && !g_vk_validation_messages);
    printf("PASS vcache mode %d, five indexed draws, three uploads, %llu host bytes, %llu staged bytes\n",
           g_perf_vcache, (unsigned long long)host, (unsigned long long)staged);
    return 0;
}
