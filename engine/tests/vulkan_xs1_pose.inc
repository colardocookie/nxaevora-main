/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/perf_times.h"
#include "nx/gpu/vk/capture_batch.h"
#include "nx/gpu/vk/tex_memo_fast.h"
#include "nx/gpu/vk/buf_fast.h"
#include "nx/gpu/vk/stage_memo.h"
#include "nx/gpu/vk/xs_batch.h"
enum { POSE_SIDE = 16, POSE_RGBA = POSE_SIDE * POSE_SIDE * 4 };

static void pose_stream(u32* r, u32 slot, u64 address, u32 size, u32 stride, u32 format) {
    u64 last = address + size - 1;
    r[0x458 + slot] = slot | format << 21 | 7u << 27; /* floating-point attribute */
    r[0x700 + 4 * slot] = 0x1000 | stride;
    r[0x701 + 4 * slot] = (u32)(address >> 32);
    r[0x702 + 4 * slot] = (u32)address;
    r[0x7c0 + 2 * slot] = (u32)(last >> 32);
    r[0x7c1 + 2 * slot] = (u32)last;
}

/* Queue both independent images before the first wait; the result bytes stay in one allocation. */
static void pose_copy_image(Surf* rt, VkBuffer dest, u32 offset) {
    VkBufferImageCopy copy = {.bufferOffset = offset,
                              .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                              .imageExtent = {POSE_SIDE, POSE_SIDE, 1}};
    vk_surf_use(vk_cmd(), rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT);
    rec_CmdCopyImageToBuffer(vk_cmd(), rt->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dest, 1, &copy);
}

/* One linear-blend pose: bone 0 is identity, bone 1 translates +1 in X. The two rows have
   bone-1 weights 1/4 and 3/4. Capture generic output 0 as packed XYZ, like a vertex stream.
   The consumer supplies W=1 from RGB32F and draws two indexed triangles. */
static int check_xs1_pose(void) {
    const u64 base = 0x490000000ull, rest = base + 0x3000, weights = base + 0x3100;
    const u64 captured = base + 0x4000, control = base + 0x5000, indices = base + 0x6000;
    const u64 target[2] = {base + 0x8000, base + 0xc000};
    const float bind_pose[4][4] = {{-1, -0.5f, 0, 1}, {-0.25f, -0.5f, 0, 1}, {-1, 0.5f, 0, 1}, {-0.25f, 0.5f, 0, 1}};
    const float weight[4] = {0.25f, 0.25f, 0.75f, 0.75f};
    const float posed[4][3] = {{-0.75f, -0.5f, 0}, {0, -0.5f, 0}, {-0.25f, 0.5f, 0}, {0.5f, 0.5f, 0}};
    const u16 triangles[] = {0, 1, 2, 2, 1, 3};
    const u64 producer[] = {0xefd9ff800807ff00ull, /* ALD R0..3, rest position */
                            0xefd9ff800907ff04ull, /* ALD R4..7, weight in R4 */
                            0x5c58000000470000ull, /* FADD R0, R0, R4 */
                            0xeff1ff800807ff00ull, /* AST generic 0, R0..3 */
                            0xe30000000007000full};
    const u64 consumer[] = {0xefd9ff800807ff00ull, 0xeff1ff800707ff00ull, 0xe30000000007000full};
    const u64 green[] = {invalidate_mov(0, 0), invalidate_mov(1, 0x3f800000), invalidate_mov(2, 0),
                         invalidate_mov(3, 0x3f800000), 0xe30000000007000full};
    const float viewport[] = {8, 8, 0.5f, 8, 8, 0.5f};
    int bad;
    const int slices = getenv("SNX_TEST_STAGE_SLICES") != NULL;
    g_perf_tex_memo_fast = vk_tex_memo_fast_parse(getenv("SNX_ARCEUS_PERF_TEX_MEMO_FAST"), &bad);
    CHECK(!bad);
    g_perf_buf_fast = vk_buf_fast_parse(getenv("SNX_ARCEUS_PERF_BUF_FAST"), &bad);
    CHECK(!bad);
    g_perf_stage_memo = vk_stage_memo_parse(getenv("SNX_ARCEUS_PERF_STAGE_MEMO"), &bad);
    CHECK(!bad);
    g_perf_capture_batch = vk_xfb_batch_parse(getenv("SNX_ARCEUS_PERF_CAPTURE_BATCH"), &bad);
    const int native = g_perf_capture_batch && !g_xfb_store;
    if (native ? !g_vk.has_xfb : !g_vk.feat.vertexPipelineStoresAndAtomics) return 77;
    GpuChannel* ch = calloc(1, sizeof *ch);
    CHECK(!bad && ch && (native || g_xfb_store == 1));
    ch->id = 124;
    gmmu_map(base, HEAP_BASE + 0x760000, 0x10000);
    /* Match the producer's generic output even though rasterization is disabled. */
    u64 passthrough[5];
    for (u32 i = 0; i < 4; i++) passthrough[i] = 0xe000000000070000ull | (0x20ull + i) << 30 | i;
    passthrough[4] = 0xe30000000007000full;
    CHECK(mesh_program(base + 0x7000, passthrough, 5, 1));
    CHECK(mesh_program(base, producer, 5, 0));
    CHECK(mesh_program(base + 0x1000, consumer, 3, 0));
    CHECK(mesh_program(base + 0x2000, green, 5, 1));
    if (slices) {
        const u64 alternate[] = {green[1], green[0], green[2], green[3], green[4]};
        CHECK(mesh_program(base + 0x9000, alternate, 5, 1));
    }
    CHECK(!gmem_write(rest, bind_pose, sizeof bind_pose));
    CHECK(!gmem_write(weights, weight, sizeof weight));
    CHECK(!gmem_write(control, posed, sizeof posed));
    CHECK(!gmem_write(captured, (const float[12]){0}, sizeof posed)); /* stale vertices have zero area */
    CHECK(!gmem_write(indices, triangles, sizeof triangles));

    u32* r = ch->r3d;
    r[0x582] = (u32)(base >> 32);
    r[0x583] = (u32)base;
    r[0x850] = 1;
    r[0x851] = 0x7000;
    r[0x64b] = 1;
    r[0x286] = 0x6420;
    r[0x3fd] = r[0x3fe] = POSE_SIDE << 16;
    r[0x680] = 0x1111;
    memcpy(r + 0x280, viewport, sizeof viewport);

    vk_lock();
    for (u32 i = 0; i < 2; i++) rt_clear(ch, target[i], POSE_SIDE, POSE_SIDE, 0, 0);
    const int targetless = getenv("SNX_TEST_XS1_NO_TARGET") != NULL;
    if (targetless) r[0x487] = r[0x204] = 0;
    r[MAXWELL3D_RASTERIZE_ENABLE] = 0;
    pose_stream(r, 0, rest, sizeof bind_pose, 16, 1);   /* RGBA32F */
    pose_stream(r, 1, weights, sizeof weight, 4, 0x12); /* R32F */
    r[0x1d1] = r[0xe0] = 1;
    r[0xe1] = (u32)(captured >> 32);
    r[0xe2] = (u32)captured;
    r[0xe3] = sizeof posed;
    r[0x1c1] = 3;
    r[0x1c2] = 12;
    r[0xa00] = 0x222120; /* generic output words 32,33,34 */
    ch->xfb_reload = 1;
    ch->r3d_dirty = ~0u;
    u64 drawn = g_vk_drawn;
    /* The headless fixture bypasses snx_main, which normally enables holding. */
    g_perf_xs_batch = vk_xs_batch_parse(getenv("SNX_ARCEUS_PERF_XS_BATCH"), NULL);
    const char* hold = getenv("SNX_ARCEUS_XFB_HOLD");
    g_xfb_hold = !hold || !strcmp(hold, "1");
    const u64 held = __atomic_load_n(&g_perf_xfb_hold.v[XH_HELD], __ATOMIC_RELAXED);
    u64 skipped = g_vk_skipped;
    if (native) {
        /* Disjoint captures, then overwrite the second and resume halfway through the pose. */
        r[0xe2] += 256;
        vk_render_draw(ch, 0, 0, 0, 4, 0, 0, 1);
        CHECK(vk_render_is_open());
        r[0xe2] -= 256;
        for (int i = 0; i < 2; i++) {
            ch->xfb_reload = 1;
            ch->r3d_dirty = ~0u;
            vk_render_draw(ch, 0, 0, 0, 2, 0, 0, 1);
            CHECK(vk_render_is_open() && !ch->xfb_reload);
        }
        vk_render_draw(ch, 0, 0, 2, 2, 0, 0, 1);
        CHECK(vk_render_is_open());
    } else {
        vk_render_draw(ch, 0, 0, 0, 4, 0, 0, 1);
        CHECK(vk_render_is_open() == g_perf_xs_batch);
    }
    printf("XS-1 producer: color targets %u, recorded %llu, skipped %llu\n", !targetless,
           (unsigned long long)(g_vk_drawn - drawn), (unsigned long long)(g_vk_skipped - skipped));
    CHECK(__atomic_load_n(&g_perf_xfb_hold.v[XH_HELD], __ATOMIC_RELAXED) == held + (u64)g_xfb_hold);
    printf("XS-1 held captures: %d\n", g_xfb_hold);
    vk_xfb_store_line();
    u64 producer_serial = vk_submit_number(), producer_finishes = g_vk_finishes;

    /* No host read, manual barrier, finish or CPU copy between production and consumption. */
    r[0x1d1] = r[0xe0] = 0;
    r[MAXWELL3D_RASTERIZE_ENABLE] = 1;
    r[0x851] = 0x2000; /* the consumer draws in green */
    r[0x811] = 0x1000;
    r[0x487] = 1;
    r[0x204] = 0xd5;
    r[0x5f2] = r[0x5f4] = (u32)(indices >> 32);
    r[0x5f3] = (u32)indices;
    r[0x5f5] = (u32)(indices + sizeof triangles - 1);
    r[0x5f6] = 1; /* U16 */
    for (u32 i = 0; i < 2; i++) {
        r[0x200] = (u32)(target[i] >> 32);
        r[0x201] = (u32)target[i];
        pose_stream(r, 0, i ? control : captured, sizeof posed, 12, 2); /* RGB32F */
        ch->r3d_dirty = ~0u;
        vk_render_draw(ch, 1, 4, 0, 6, 0, 0, 1);
        if (i == 0)
            printf(
                "XS-1 consumer: producer-end serial %llu, consumer-end serial %llu, intervening renderer finishes %llu\n",
                (unsigned long long)producer_serial, (unsigned long long)vk_submit_number(),
                (unsigned long long)(g_vk_finishes - producer_finishes));
    }
    vk_render_end();
    if (slices) {
        /* Alternate fragment programs and attachments across submissions.
           The same triangles must still cover exactly the reference pixels. */
        for (unsigned j = 0; j < 4; j++) {
            unsigned i = j & 1;
            vk_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
            r[0x851] = i ? 0x9000 : 0x2000;
            r[0x200] = (u32)(target[i] >> 32);
            r[0x201] = (u32)target[i];
            pose_stream(r, 0, control, sizeof posed, 12, 2);
            ch->r3d_dirty = ~0u;
            vk_render_draw(ch, 1, 4, 0, 6, 0, 0, 1);
            vk_render_end();
        }
    }
    u64 draws = g_vk_drawn - drawn;
    VkBuffer buf;
    u8* pixels = vk_readback_buffer(2 * POSE_RGBA, &buf);
    CHECK(pixels);
    for (u32 i = 0; i < 2; i++) {
        Surf* rt = vk_rt_find(target[i]);
        CHECK(rt && rt->sw == POSE_SIDE && rt->sh == POSE_SIDE);
        pose_copy_image(rt, buf, i * POSE_RGBA);
    }
    vk_finish();
    vk_readback_ready();
    const u8 red[4] = {255, 0, 0, 255}, lit[4] = {0, 255, 0, 255};
    u32 wrong[2] = {0}, covered[2] = {0}, different = 0;
    for (int y = 0; y < POSE_SIDE; y++) {
        for (int x = 0; x < POSE_SIDE; x++) {
            /* Pixel centers, scaled by four. Left edge runs from (2,4) to (6,12); width six. */
            int left = 8 + 2 * (y - 4) + 1;
            int inside = y >= 4 && y < 12 && 4 * x + 2 > left && 4 * x + 2 < left + 24;
            const u8* p = pixels + 4 * (y * POSE_SIDE + x);
            different += memcmp(p, p + POSE_RGBA, 4) != 0;
            for (u32 i = 0; i < 2; i++) {
                const u8* rgba = p + i * POSE_RGBA;
                covered[i] += memcmp(rgba, lit, 4) == 0;
                wrong[i] += memcmp(rgba, inside ? lit : red, 4) != 0;
            }
        }
    }
    vk_unlock();
    float landed[4][3];
    CHECK(!gmem_read(captured, landed, sizeof landed));
    u32 bad_words = 0;
    const float zero[4][3] = {0};
    int still_zero = memcmp(landed, zero, sizeof landed) == 0;
    for (u32 v = 0; v < 4; v++)
        for (u32 c = 0; c < 3; c++) bad_words += memcmp(&posed[v][c], &landed[v][c], 4) != 0;
    printf(
        "XS-1 pose: capture wrong %u/12 words, all zero %d; captured green %u wrong %u/256; control green %u wrong %u/256; image differences %u/256\n",
        bad_words, still_zero, covered[0], wrong[0], covered[1], wrong[1], different);
    CHECK(draws == (native ? 6u : 3u) + (slices ? 4u : 0u) && !bad_words && !wrong[0] && !wrong[1] && !different);

    if (targetless) {
        /* The same empty pass cannot produce any capture without a bound buffer, or with a triangle-list tail. */
        vk_lock();
        r[0x487] = r[0x204] = 0;
        r[0x811] = 0;
        r[0x851] = 0x7000;
        r[MAXWELL3D_RASTERIZE_ENABLE] = 0;
        r[0x1d1] = 1;
        ch->xfb_reload = 1;
        ch->r3d_dirty = ~0u;
        drawn = g_vk_drawn;
        skipped = g_vk_skipped;
        vk_render_draw(ch, 0, 0, 0, 4, 0, 0, 1); /* output 0 is disabled */
        CHECK(g_vk_drawn == drawn && g_vk_skipped == skipped + 1);
        r[0xe0] = 1;
        ch->r3d_dirty = ~0u;
        vk_render_draw(ch, 0, 4, 0, 4, 0, 0, 1); /* four vertices cannot complete a triangle list */
        CHECK(g_vk_drawn == drawn && g_vk_skipped == skipped + 2);
        vk_xfb_store_line();
        vk_unlock();
        puts("XS-1 empty-pass controls: unbound output and triangle tail both skipped");
    }
    free(ch);
    return 0;
}
