/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */

enum { ATLAS_SIDE = 256, ATLAS_SIZE = ATLAS_SIDE * ATLAS_SIDE, PATCH_SIDE = 8, PATCH_PIXELS = PATCH_SIDE * PATCH_SIDE };
typedef enum {
    ATLAS_FRESH,
    ATLAS_OUTSIDE,
    ATLAS_INSIDE,
    ATLAS_NOTICE,
    ATLAS_UNTRACKED,
} AtlasCase;

static u8 atlas_value(u32 offset) { return (u8)(offset * 3 + 17); }

static void atlas_write(u64 cpu, u32 x, u32 y, bool tiled) {
    for (u32 i = 0; i < PATCH_PIXELS; i++) {
        u32 px = x + i % PATCH_SIDE, py = y + i / PATCH_SIDE;
        u64 offset = tiled ? bl_offset(px, py, 0, ATLAS_SIDE, ATLAS_SIDE, 2, 0) : py * ATLAS_SIDE + px;
        GP(cpu)[offset] = atlas_value(i);
    }
}

/* Check nearest sampled coverage before raw readback inserts its own copy barrier. */
static int atlas_observe(Surf* texture, const u32* tic, u32 x, u32 y, bool current, const char* phase) {
    const u32 tsc[8] = {2u | 2u << 3 | 2u << 6, 1u | 1u << 4 | 1u << 6};
    const ShTex shape = {0};
    VkImageView view = vk_tex_bind_view(texture, VK_IMAGE_VIEW_TYPE_2D, tic, tsc, 0);
    VkSampler sampler = vk_tex_bind_sampler(tsc, tic, &shape, 0, texture, VK_IMAGE_VIEW_TYPE_2D);
    CHECK(view && sampler);
    vk_surf_use(vk_cmd(), texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vk_finish();
    vk_rec_queue(g_vk.gfx); /* run_compute submits directly, outside the recorder. */
    u32 rgba[PATCH_PIXELS + 2] = {x, y};
    for (u32 i = 2; i < PATCH_PIXELS + 2; i++) rgba[i] = 0xA5A5A5A5;
    CHECK(!run_compute(atlas_probe_spv, atlas_probe_spv_size / sizeof(u32), rgba, PATCH_PIXELS + 2, view, sampler));

    VkBuffer rb;
    u8* raw = vk_readback_buffer(PATCH_PIXELS, &rb);
    CHECK(raw);
    vk_surf_use(vk_cmd(), texture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT);
    VkBufferImageCopy copy = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                              .imageOffset = {(i32)x, (i32)y, 0},
                              .imageExtent = {PATCH_SIDE, PATCH_SIDE, 1}};
    rec_CmdCopyImageToBuffer(vk_cmd(), texture->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &copy);
    vk_finish();
    vk_readback_ready();
    unsigned raw_wrong = 0, sample_wrong = 0;
    for (u32 i = 0; i < PATCH_PIXELS; i++) {
        const u8 expected = current ? atlas_value(i) : 0;
        raw_wrong += raw[i] != expected;
        sample_wrong += rgba[i + 2] != (0x00ffffffu | (u32)expected << 24);
    }
    printf("atlas %s %s: patch=(%u,%u) state=%s raw_wrong=%u/%u sample_wrong=%u/%u sample0=%08x raw0=%02x\n",
           texture->bl ? "block-linear" : "pitch-linear", phase, x, y, current ? "current" : "old",
           raw_wrong, PATCH_PIXELS, sample_wrong, PATCH_PIXELS, rgba[2], raw[0]);
    CHECK(!raw_wrong && !sample_wrong);
    return 0;
}

static Surf* atlas_next(const u32* tic) {
    /* Headless mode has no presents. Advance the renderer's cache clocks once per synthetic present. */
    g_vk_present++;
    vk_ww_new_epoch();
    return vk_tex_from_tic(tic);
}

static int check_atlas_case(bool tiled, AtlasCase kind) {
    const u64 offset = ((u64)tiled * (ATLAS_UNTRACKED + 1) + kind) * ATLAS_SIZE;
    const u64 gva = 0x6000000 + offset, cpu = HEAP_BASE + 0x600000 + offset;
    const u32 xy = kind == ATLAS_INSIDE ? 0 : 8;
    /* R8 unorm, (1,1,1,R), 2D, one level, pitch 256 or four GOBs per block. */
    const u32 tic[8] = {
        0x1d | 2u << 7 | 6u << 19 | 6u << 22 | 6u << 25 | 2u << 28,
        (u32)gva, (tiled ? 3u : 2u) << 21, tiled ? 2u << 3 : ATLAS_SIDE >> 5,
        (ATLAS_SIDE - 1u) | (1u << 23), ATLAS_SIDE - 1u, 0, 0,
    };
    gmmu_map(gva, cpu, ATLAS_SIZE);
    memset(GP(cpu), 0, ATLAS_SIZE);
    vk_lock();
    const u8* host = gmem_host(gva, ATLAS_SIZE);
    CHECK(host && vk_written_since(host, ATLAS_SIZE, 0) < 0);
    if (kind == ATLAS_FRESH) atlas_write(cpu, xy, xy, tiled);
    Surf* texture = vk_tex_from_tic(tic);
    CHECK(texture && texture->upload_valid && texture->f.vk == VK_FORMAT_R8_UNORM && texture->f.bpp == 1);
    CHECK(texture->w == ATLAS_SIDE && texture->h == ATLAS_SIDE && texture->size == ATLAS_SIZE);
    CHECK(!!texture->bl == tiled && !texture->is_rt);

    if (kind == ATLAS_FRESH) {
        CHECK(!atlas_observe(texture, tic, xy, xy, true, "fresh"));
        vk_unlock();
        return 0;
    }

    const u32 original_generation = texture->wgen;
    for (u32 i = 0; i < 40; i++) {
        CHECK(atlas_next(tic) == texture && texture->wgen == original_generation);
    }
    CHECK(texture->stable >= 40 && texture->tfull == g_vk_present);
    const u32 baseline = g_vk_present;
    const u64 samples = vk_sample_hash(gva, ATLAS_SIZE);
    const u64 full = vk_hash(host, ATLAS_SIZE);
    CHECK(texture->shash == samples);
    atlas_write(cpu, xy, xy, tiled);
    CHECK((vk_sample_hash(gva, ATLAS_SIZE) != samples) == (kind == ATLAS_INSIDE));
    CHECK(vk_hash(host, ATLAS_SIZE) != full);
    CHECK(!gpu_mem_dirty_since(texture->gw, gva, ATLAS_SIZE));
    if (kind == ATLAS_NOTICE) {
        gpu_mem_written_cpu(cpu, ATLAS_SIZE);
        CHECK(gpu_mem_dirty_since(texture->gw, gva, ATLAS_SIZE));
    }

    g_perf_atlas_fresh = kind == ATLAS_UNTRACKED;
    CHECK(atlas_next(tic) == texture);
    CHECK(!!texture->cpu_mutated == (kind == ATLAS_UNTRACKED));
    g_perf_atlas_fresh = 0;
    const bool immediate = kind != ATLAS_OUTSIDE;
    CHECK((texture->wgen != original_generation) == immediate);
    const char* phase = kind == ATLAS_UNTRACKED ? "untracked" :
                        kind == ATLAS_INSIDE ? "inside-sample" : kind == ATLAS_NOTICE ? "dirty-notice" : "outside-1";
    CHECK(!atlas_observe(texture, tic, xy, xy, immediate, phase));
    if (!immediate) {
        while (g_vk_present - baseline < 120) {
            CHECK(atlas_next(tic) == texture && texture->wgen == original_generation);
        }
        CHECK(!atlas_observe(texture, tic, xy, xy, false, "outside-120"));
        CHECK(atlas_next(tic) == texture && texture->wgen != original_generation);
        CHECK(g_vk_present - baseline == 121);
        CHECK(!atlas_observe(texture, tic, xy, xy, true, "outside-121"));
    }
    vk_unlock();
    printf("atlas %s %s: refresh lookup=%u, stale presents=%u\n",
           tiled ? "block-linear" : "pitch-linear", phase, immediate ? 1 : 121, immediate ? 0 : 120);
    return 0;
}

static int check_atlas(void) {
    for (u32 layout = 0; layout <= 1; layout++) {
        for (AtlasCase kind = ATLAS_FRESH; kind <= ATLAS_UNTRACKED; kind++) {
            CHECK(!check_atlas_case(layout != 0, kind));
        }
    }
    return 0;
}
