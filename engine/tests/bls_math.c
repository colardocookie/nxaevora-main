/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The rules of the Better Lighting System (gpu/vk/bls_math.h): the lit program's slot table and bank set, the interface
   compare, the substitution decision, the material bit fields, the palette and the debug view. The expected values come
   from the caller's decisions, not from the code under test. */
#include "nx/gpu/vk/bls_math.h"
#include "nx/gpu/vk/foliage_math.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The 13 slots of 89619027 in ShaderInfo order, with their types: 1 is 2D and 3 cube. The banks are 1, 3, 4 and 16. */
static void test_slots(void) {
    const uint32_t handle[13] = {0x2Cu, 0x32u, 0x36u, 0x38u, 0x2Au, 0x2Eu, 0x34u,
                                 0x08u, 0x36u, 0x0Au, 0x0Cu, 0x30u, 0x3Au};
    const uint8_t type[13] = {1u, 1u, 1u, 1u, 1u, 1u, 3u, 1u, 3u, 1u, 1u, 1u, 1u};
    for (int i = 0; i < BLS_SLOT_COUNT; ++i) {
        assert(bls_slot_handle(i) == handle[i]);
        assert(bls_slot_type(i) == type[i]);
    }
    assert(bls_slot_handle(-1) == 0u);
    assert(bls_slot_handle(BLS_SLOT_COUNT) == 0u);
    assert(bls_slot_type(-1) == 0u);
    assert(bls_bank_mask() == ((1u << 1) | (1u << 3) | (1u << 4) | (1u << 16)));
}

/* An equal table passes; slot 10 changed gives the first difference at 10; a missing bank 16 fails; an array texture
   at slot 7 gives 7. */
static void test_iface(void) {
    uint32_t handle[BLS_SLOT_COUNT];
    uint8_t type[BLS_SLOT_COUNT];
    uint8_t array[BLS_SLOT_COUNT] = {0};
    for (int i = 0; i < BLS_SLOT_COUNT; ++i) {
        handle[i] = bls_slot_handle(i);
        type[i] = bls_slot_type(i);
    }
    assert(bls_iface_diff(handle, type, array, bls_bank_mask()) == BLS_IFACE_OK);
    handle[10] = 0x99u;
    assert(bls_iface_diff(handle, type, array, bls_bank_mask()) == 10);
    handle[10] = bls_slot_handle(10);
    assert(bls_iface_diff(handle, type, array, bls_bank_mask() & ~(1u << 16)) == BLS_IFACE_BANKS);
    type[6] = 1u;
    assert(bls_iface_diff(handle, type, array, bls_bank_mask()) == 6);
    type[6] = 3u;
    array[7] = 1u;
    assert(bls_iface_diff(handle, type, array, bls_bank_mask()) == 7);
    array[7] = 0u;
    assert(bls_iface_diff(NULL, type, array, bls_bank_mask()) == BLS_IFACE_BANKS);
}

/* Decision 2: Off and Contact shadows give the lit program; the other views give the debug view, under the same
   hash, variant-key and interface conditions as before. Each condition false alone gives the game program. Decision 3:
   the second hash gives the second lit program only with the view Off or Contact shadows; with another debug view on
   it keeps the game program. */
static void test_select(void) {
    const uint64_t hash = BLS_LIT_HASH;
    for (int view = BLS_VIEW_OFF; view <= BLS_VIEW_CONTACT; ++view) {
        const int lit = view == BLS_VIEW_OFF || view == BLS_VIEW_CONTACT;
        assert(bls_select(0, view, hash, 1, 1) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, hash, 0, 1) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, hash, 1, 0) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, BLS_LIT_HASH_SECOND, 1, 1) ==
               (lit ? BLS_PROGRAM_LIT_SECOND : BLS_PROGRAM_GAME));
        assert(bls_select(0, view, BLS_LIT_HASH_SECOND, 1, 1) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, BLS_LIT_HASH_SECOND, 0, 1) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, BLS_LIT_HASH_SECOND, 1, 0) == BLS_PROGRAM_GAME);
        assert(bls_substitute(1, view, BLS_LIT_HASH_SECOND, 1, 1) == lit);
        assert(bls_substitute(0, view, hash, 1, 1) == 0);
        if (lit) {
            assert(bls_select(1, view, hash, 1, 1) == BLS_PROGRAM_LIT);
            assert(bls_substitute(1, view, hash, 1, 1) == 1);
        }
    }
    for (int view = BLS_VIEW_MATERIAL; view <= BLS_VIEW_TERRAIN; ++view) {
        assert(bls_select(1, view, hash, 1, 1) == BLS_PROGRAM_DEBUG);
        assert(bls_substitute(1, view, hash, 1, 1) == 1);
    }
    assert(bls_select(1, BLS_VIEW_OFF, hash, 1, 1) == BLS_PROGRAM_LIT);
    assert(bls_substitute(1, BLS_VIEW_OFF, hash, 1, 1) == 1);
}

/* The second lit program's table (bls-explorer-7.md Q3, bls-explorer-8.md Inputs): 12 slots, slot 3 the 0x28 2D array,
   slots 5 and 6 the cubes, and the banks 1, 3, 4, 5 and 16 with bank 1 at least 0xBC bytes. */
static void test_second_slots_and_iface(void) {
    const uint32_t handle[12] = {0x32u, 0x2Cu, 0x36u, 0x28u, 0x0Au, 0x36u,
                                 0x34u, 0x2Au, 0x08u, 0x40u, 0x3Au, 0x2Eu};
    const uint8_t type[12] = {1u, 1u, 1u, 1u, 1u, 3u, 3u, 1u, 1u, 1u, 1u, 1u};
    const uint8_t array[12] = {0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
    for (int i = 0; i < BLS_SLOT_COUNT_SECOND; ++i) {
        assert(bls_second_slot_handle(i) == handle[i]);
        assert(bls_second_slot_type(i) == type[i]);
        assert(bls_second_slot_array(i) == array[i]);
    }
    assert(bls_second_slot_handle(-1) == 0u);
    assert(bls_second_slot_handle(BLS_SLOT_COUNT_SECOND) == 0u);
    assert(bls_second_slot_type(-1) == 0u);
    assert(bls_second_slot_array(-1) == 0u);
    assert(bls_second_slot_array(BLS_SLOT_COUNT_SECOND) == 0u);
    assert(bls_bank_mask_second() == ((1u << 1) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 16)));
    assert(bls_iface_diff_second(handle, type, array, bls_bank_mask_second(), 0xBCu) == BLS_IFACE_OK);
    assert(bls_iface_diff_second(handle, type, array, bls_bank_mask_second(), 0xB8u) == BLS_IFACE_BANKS);
    assert(bls_iface_diff_second(handle, type, array, bls_bank_mask_second() & ~(1u << 5), 0xBCu) == BLS_IFACE_BANKS);
    uint32_t bad_handle[12];
    memcpy(bad_handle, handle, sizeof bad_handle);
    bad_handle[3] = 0x38u;
    assert(bls_iface_diff_second(bad_handle, type, array, bls_bank_mask_second(), 0xBCu) == 3);
    uint8_t bad_array[12];
    memcpy(bad_array, array, sizeof bad_array);
    bad_array[3] = 0u;
    assert(bls_iface_diff_second(handle, type, bad_array, bls_bank_mask_second(), 0xBCu) == 3);
    uint8_t bad_type[12];
    memcpy(bad_type, type, sizeof bad_type);
    bad_type[3] = 3u;
    assert(bls_iface_diff_second(handle, bad_type, array, bls_bank_mask_second(), 0xBCu) == 3);
    assert(bls_iface_diff_second(NULL, type, array, bls_bank_mask_second(), 0xBCu) == BLS_IFACE_BANKS);
}

/* m = 0b10100110: the low six bits 0b100110 are 38; bit 1 is 1; bits 2..4 are 0b001 = 1; bit 5 is 1; bits 6..7 are
   0b10 = 2. The shade is the whole without a sun shadow and half with it. */
static void test_material(void) {
    const uint32_t m = 0xA6u;
    assert(bls_material_id(m) == 38u);
    assert(bls_material_sun_bit(m) == 1u);
    assert(bls_material_light(m) == 1u);
    assert(bls_material_remap(m) == 1u);
    assert(bls_material_model(m) == 2u);
    assert(bls_material_shade(m) == 1.0f);
    assert(bls_material_shade(0x00u) == 0.5f);
}

/* The grass card normal is world up; slopes and other directions are not grass. */
static void test_grass_normal(void) {
    assert(bls_normal_is_grass(0.0f, 1.0f, 0.0f) == 1u);
    assert(bls_normal_is_grass(-0.00024f, 1.0f, 0.00024f) == 1u); /* the grass card decode */
    assert(bls_normal_is_grass(0.0872f, 0.9962f, 0.0f) == 0u); /* a 5 degree slope: cos 5 = 0.9962 < 0.999 */
    assert(bls_normal_is_grass(0.0349f, 0.9994f, 0.0f) == 0u); /* a 2 degree slope: sin 2 = 0.0349 > 0.02, the x check */
    assert(bls_normal_is_grass(-0.0349f, 0.9994f, 0.0f) == 0u); /* the same slope the other way: the fabsf x check */
    assert(bls_normal_is_grass(0.0f, 0.9994f, 0.0349f) == 0u); /* a 2 degree slope: the z check */
    assert(bls_normal_is_grass(0.0f, 0.9994f, -0.0349f) == 0u); /* the same slope the other way: the fabsf z check */
    assert(bls_normal_is_grass(0.0f, -1.0f, 0.0f) == 0u);
    assert(bls_normal_is_grass(0.0f, 0.9f, 0.4359f) == 0u); /* a steep slope */
}

/* The palette holds 64 colours and each is different from the others; id 0 is black. */
static void test_palette(void) {
    float colour[BLS_PALETTE_SIZE][3];
    for (uint32_t i = 0; i < BLS_PALETTE_SIZE; ++i) bls_palette_colour(i, colour[i]);
    for (uint32_t i = 0; i < BLS_PALETTE_SIZE; ++i)
        for (uint32_t j = i + 1; j < BLS_PALETTE_SIZE; ++j)
            assert(!(colour[i][0] == colour[j][0] && colour[i][1] == colour[j][1] &&
                     colour[i][2] == colour[j][2]));
    assert(colour[0][0] == 0.0f && colour[0][1] == 0.0f && colour[0][2] == 0.0f);
    bls_palette_colour(0, NULL);
}

/* The names of the debug views map to their values and off is 0; a value out of 0 to 8 gives 0. */
static void test_debug_view(void) {
    assert(BLS_VIEW_OFF == 0);
    assert(BLS_VIEW_MATERIAL == 1);
    assert(BLS_VIEW_NORMAL == 2);
    assert(BLS_VIEW_ROUGHNESS == 3);
    assert(BLS_VIEW_METALNESS == 4);
    assert(BLS_VIEW_OCCLUSION == 5);
    assert(BLS_VIEW_SHADOW == 6);
    assert(BLS_VIEW_TERRAIN == 7);
    assert(BLS_VIEW_CONTACT == 8);
    for (int i = 0; i <= BLS_VIEW_CONTACT; ++i) assert(bls_debug_view(i) == i);
    assert(bls_debug_view(-1) == 0);
    assert(bls_debug_view(8) == 8);
    assert(bls_debug_view(9) == 0);
}

/* The terrain model byte: 66/255 is terrain; 65/255, 67/255 and 0 are not. */
static void test_terrain_model(void) {
    assert(bls_terrain_model(66.0f / 255.0f) == 1);
    assert(bls_terrain_model(65.0f / 255.0f) == 0);
    assert(bls_terrain_model(67.0f / 255.0f) == 0);
    assert(bls_terrain_model(0.0f) == 0);
}

/* The sky words 0x590..0x59C need a bank 3 of at least 0x5A0 bytes. */
static void test_terrain_bank3_readable(void) {
    assert(bls_terrain_bank3_readable(0x5A0u) == 1);
    assert(bls_terrain_bank3_readable(0x59Cu) == 0);
    assert(bls_terrain_bank3_readable(0u) == 0);
}

/* The terrain shine setting: -1 gives 0, 0.5 gives 0.5, 2 gives 1, and a NaN gives the default 0.5. */
static void test_terrain_shine_clamp(void) {
    assert(bls_terrain_shine_clamp(-1.0f) == 0.0f);
    assert(bls_terrain_shine_clamp(0.5f) == 0.5f);
    assert(bls_terrain_shine_clamp(2.0f) == 1.0f);
    assert(bls_terrain_shine_clamp(NAN) == 0.5f);
}

/* m = mix(1, shine, terrain): shine 0.5 is 0.5 on terrain and 1 elsewhere; shine 1 is 1 on terrain too. */
static void test_terrain_factor(void) {
    assert(bls_terrain_factor(0.5f, 1) == 0.5f);
    assert(bls_terrain_factor(0.5f, 0) == 1.0f);
    assert(bls_terrain_factor(1.0f, 1) == 1.0f);
}

/* The roughness floor 0.6: r 0.2 at m 0 gives 0.6, at m 1 gives 0.2, at m 0.5 gives 0.4; r 0.8 stays 0.8 at m 0. */
static void test_terrain_roughness(void) {
    assert(bls_terrain_roughness(0.2f, 0.0f) == 0.6f);
    assert(bls_terrain_roughness(0.2f, 1.0f) == 0.2f);
    assert(bls_terrain_roughness(0.8f, 0.0f) == 0.8f);
    assert(bls_terrain_roughness(0.2f, 0.5f) == 0.4f);
}

/* The sky ambient setting: -1 gives 0, 0.25 gives 0.25, 2 gives 1, and a NaN gives the default 0.5. */
static void test_sky_ambient_clamp(void) {
    assert(bls_sky_ambient_clamp(-1.0f) == 0.0f);
    assert(bls_sky_ambient_clamp(0.25f) == 0.25f);
    assert(bls_sky_ambient_clamp(2.0f) == 1.0f);
    assert(bls_sky_ambient_clamp(NAN) == 0.5f);
}

/* The Rec. 709 luma: white is 1 and pure red is 0.2126. The tolerance covers the rounded decimal constants. */
static void test_luma(void) {
    const float white[3] = {1.0f, 1.0f, 1.0f}, red[3] = {1.0f, 0.0f, 0.0f};
    assert(fabsf(bls_luma(white) - 1.0f) < 1e-6f);
    assert(fabsf(bls_luma(red) - 0.2126f) < 1e-6f);
}

/* The hue c / luma(c): grey 2 is white, black is white (luma 0), red is 4.7036689 in red, a luma below
   BLS_TINT_LUMA_MIN and a NaN luma are white, and the in-place call gives the hue. */
static void test_tint(void) {
    const float grey[3] = {2.0f, 2.0f, 2.0f}, black[3] = {0.0f, 0.0f, 0.0f};
    const float red[3] = {1.0f, 0.0f, 0.0f}, low[3] = {5e-5f, 5e-5f, 5e-5f};
    const float nan_luma[3] = {NAN, NAN, NAN};
    float out[3], x[3] = {0.5f, 0.25f, 0.1f};
    bls_tint(grey, out);
    assert(fabsf(out[0] - 1.0f) < 1e-6f && fabsf(out[1] - 1.0f) < 1e-6f && fabsf(out[2] - 1.0f) < 1e-6f);
    bls_tint(black, out);
    assert(out[0] == 1.0f && out[1] == 1.0f && out[2] == 1.0f);
    bls_tint(red, out);
    assert(fabsf(out[0] - 4.7036689f) < 1e-6f && out[1] == 0.0f && out[2] == 0.0f);
    bls_tint(low, out);
    assert(out[0] == 1.0f && out[1] == 1.0f && out[2] == 1.0f);
    bls_tint(nan_luma, out);
    assert(out[0] == 1.0f && out[1] == 1.0f && out[2] == 1.0f);
    bls_tint(x, x);
    assert(fabsf(x[0] - 1.7104543f) < 1e-6f && fabsf(x[1] - 0.8552272f) < 1e-6f);
    assert(fabsf(x[2] - 0.3420909f) < 1e-6f);
}

/* The hemisphere weight: up 1 is sky, up -1 is ground, up 0 is half, and a value out of range is held to 0..1
   (up -2 is 0). */
static void test_hemi_weight(void) {
    assert(bls_hemi_weight(1.0f) == 1.0f);
    assert(bls_hemi_weight(-1.0f) == 0.0f);
    assert(bls_hemi_weight(0.0f) == 0.5f);
    assert(bls_hemi_weight(-2.0f) == 0.0f);
    assert(bls_hemi_weight(2.0f) == 1.0f);
}

/* One channel of mix(1, hemi, s): s 0 is 1 for any hemi, s 1 is hemi, and s 0.5 at hemi 3 is 2. */
static void test_sky_ambient_factor(void) {
    assert(bls_sky_ambient_factor(0.0f, 3.0f) == 1.0f);
    assert(bls_sky_ambient_factor(1.0f, 0.5f) == 0.5f);
    assert(bls_sky_ambient_factor(0.5f, 3.0f) == 2.0f);
}

/* The contact shadows setting: -1 gives 0, 0.25 gives 0.25, 2 gives 1, and a NaN gives the default 1. */
static void test_contact_clamp(void) {
    assert(bls_contact_clamp(-1.0f) == 0.0f);
    assert(bls_contact_clamp(0.25f) == 0.25f);
    assert(bls_contact_clamp(2.0f) == 1.0f);
    assert(bls_contact_clamp(NAN) == 1.0f);
}

/* The distance fade: 1 up to 30, 0.5 at 45, 0 from 60, and 1 at 0 and 0 at 100. */
static void test_contact_fade(void) {
    assert(bls_contact_fade(0.0f) == 1.0f);
    assert(bls_contact_fade(30.0f) == 1.0f);
    assert(bls_contact_fade(45.0f) == 0.5f);
    assert(bls_contact_fade(60.0f) == 0.0f);
    assert(bls_contact_fade(100.0f) == 0.0f);
}

/* The step count: 0, -1, a NaN and infinity give 4; 3 gives 4; 10.2 gives 11; 32 gives 32; 40 gives 40; 64 gives
   64; 65 gives 64; 500 gives 64. */
static void test_contact_steps(void) {
    assert(bls_contact_steps(0.0f) == 4);
    assert(bls_contact_steps(-1.0f) == 4);
    assert(bls_contact_steps(NAN) == 4);
    assert(bls_contact_steps(INFINITY) == 4);
    assert(bls_contact_steps(3.0f) == 4);
    assert(bls_contact_steps(10.2f) == 11);
    assert(bls_contact_steps(32.0f) == 32);
    assert(bls_contact_steps(40.0f) == 40);
    assert(bls_contact_steps(64.0f) == 64);
    assert(bls_contact_steps(65.0f) == 64);
    assert(bls_contact_steps(500.0f) == 64);
}

/* The weight at ray depth 10 (bias 0.002 * 10 = 0.02, thickness 0.1 and its half 0.05): a scene at 11 is in front, at
   9.99 inside the bias, at 9.97 at weight 1, at 9.925 at weight 0.5, at 9.85 behind the thickness; a scene depth of 0
   or -1 gives 0. */
static void test_contact_weight(void) {
    assert(bls_contact_weight(10.0f, 11.0f) == 0.0f);
    assert(bls_contact_weight(10.0f, 9.99f) == 0.0f);
    assert(bls_contact_weight(10.0f, 9.97f) == 1.0f);
    assert(fabsf(bls_contact_weight(10.0f, 9.925f) - 0.5f) < 1e-4f);
    assert(bls_contact_weight(10.0f, 9.85f) == 0.0f);
    assert(bls_contact_weight(10.0f, 0.0f) == 0.0f);
    assert(bls_contact_weight(10.0f, -1.0f) == 0.0f);
}

/* The amount weight * (1 - t * t): (1, 0) gives 1, (1, 0.5) gives 0.75, (0.5, 0.5) gives 0.375, (1, 1) gives 0. */
static void test_contact_amount(void) {
    assert(bls_contact_amount(1.0f, 0.0f) == 1.0f);
    assert(bls_contact_amount(1.0f, 0.5f) == 0.75f);
    assert(bls_contact_amount(0.5f, 0.5f) == 0.375f);
    assert(bls_contact_amount(1.0f, 1.0f) == 0.0f);
}

/* The visibility 1 - strength * fade * amount: amount 0 or strength 0 is 1; strength 1 with fade 1 and amount 1 is
   0; strength 0.5 gives 0.5; strength 1 with fade 0.5 and amount 0.5 gives 0.75. */
static void test_contact_visibility(void) {
    assert(bls_contact_visibility(1.0f, 1.0f, 0.0f) == 1.0f);
    assert(bls_contact_visibility(0.0f, 1.0f, 1.0f) == 1.0f);
    assert(bls_contact_visibility(1.0f, 1.0f, 1.0f) == 0.0f);
    assert(bls_contact_visibility(0.5f, 1.0f, 1.0f) == 0.5f);
    assert(bls_contact_visibility(1.0f, 0.5f, 0.5f) == 0.75f);
}

/* The step parameter: (0, 4) gives 0.25 and (3, 4) gives 1. */
static void test_contact_step(void) {
    assert(bls_contact_step(0, 4) == 0.25f);
    assert(bls_contact_step(3, 4) == 1.0f);
}

/* The bisection of the entry: an occluder that starts at t = 0.3, between 0.25 and 0.5, gives an entry in
   0.3..0.3 + 0.25 / 32. */
typedef struct {
    float start;
} ContactOccluder;

static float contact_occluder_weight(const void *context, float t) {
    const ContactOccluder *occluder = context;
    return t >= occluder->start ? 1.0f : 0.0f;
}

static void test_contact_refine(void) {
    const ContactOccluder occluder = {0.3f};
    const float entry = bls_contact_refine(contact_occluder_weight, &occluder, 0.25f, 0.5f);
    assert(entry >= 0.3f && entry <= 0.3f + 0.25f / 32.0f);
}

/* The row-vector projection in bank 4's layout, with p = (2, -1, -4) and the matrix rows [1.5 0 0 0; 0 2 0 0;
   0 0 3 -1; 0.25 -0.5 1.5 0]: clip.x = 2*1.5 + (-1)*0 + (-4)*0 + 0.25 = 3.25;
   clip.y = 2*0 + (-1)*2 + (-4)*0 - 0.5 = -2.5; clip.z = 2*0 + (-1)*0 + (-4)*3 + 1.5 = -10.5;
   clip.w = 2*0 + (-1)*0 + (-4)*(-1) + 0 = 4. A transposed layout would give clip.x 3 and clip.y -2. */
static void test_contact_project(void) {
    const float m[16] = {1.5f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f,
                         0.0f, 0.0f, 3.0f, -1.0f, 0.25f, -0.5f, 1.5f, 0.0f};
    const float p[3] = {2.0f, -1.0f, -4.0f};
    float clip[4];
    bls_contact_project(m, p, clip);
    assert(clip[0] == 3.25f);
    assert(clip[1] == -2.5f);
    assert(clip[2] == -10.5f);
    assert(clip[3] == 4.0f);
}

/* The sun test: below 0.01 the march does not run, above it does, and a NaN gives 0. */
static void test_contact_lit(void) {
    assert(bls_contact_lit(0.0f) == 0);
    assert(bls_contact_lit(0.005f) == 0);
    assert(bls_contact_lit(0.02f) == 1);
    assert(bls_contact_lit(1.0f) == 1);
    assert(bls_contact_lit(NAN) == 0);
}

/* The debug game shadow clamp(1 - shadow_f, 0, 1): 1 gives 0, 0.25 gives 0.75, 0 gives 1, 1.5 gives 0. */
static void test_contact_game(void) {
    assert(bls_contact_game(1.0f) == 0.0f);
    assert(bls_contact_game(0.25f) == 0.75f);
    assert(bls_contact_game(0.0f) == 1.0f);
    assert(bls_contact_game(1.5f) == 0.0f);
}

/* The debug added shadow clamp(shadow_f - shadow_direct, 0, 1): (1, 0.25) gives 0.75, (0.5, 0.5) gives 0,
   (0.25, 0) gives 0.25, (0.25, 0.5) gives 0. */
static void test_contact_added(void) {
    assert(bls_contact_added(1.0f, 0.25f) == 0.75f);
    assert(bls_contact_added(0.5f, 0.5f) == 0.0f);
    assert(bls_contact_added(0.25f, 0.0f) == 0.25f);
    assert(bls_contact_added(0.25f, 0.5f) == 0.0f);
}

/* View depth from a stored depth at near 0.1 and far 5000: A = n/(f-n), B = nf/(f-n), stored d = B/view_depth - A,
   so the inverse row uses 1/B for d and 1/f for the constant. Near gives 0.1, far gives 5000, and view depth 10
   gives 10 again; float rounding allows 1e-4 for near, 1 for far and 1e-3 for 10. */
static void test_contact_scene_depth(void) {
    const float n = 0.1f, f = 5000.0f;
    const float a = n / (f - n);
    const float b = n * f / (f - n);
    const float c_d = 1.0f / b;
    const float c_1 = 1.0f / f;
    const float near_w = bls_contact_scene_depth(0.0f, 0.0f, b / n - a, 0.0f, 0.0f, c_d, c_1);
    const float far_w = bls_contact_scene_depth(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, c_d, c_1);
    const float w10 = bls_contact_scene_depth(0.0f, 0.0f, b / 10.0f - a, 0.0f, 0.0f, c_d, c_1);
    assert(fabsf(near_w - n) < 1e-4f);
    assert(fabsf(far_w - f) < 1.0f);
    assert(fabsf(w10 - 10.0f) < 1e-3f);
}

/* The clear line: the first logs (no before), the same address and words do not, another word or address does. */
static void test_diag4_clear_changed(void) {
    BlsDiag4Clear a = {0x1234u, {1u, 2u, 3u, 4u}};
    assert(bls_diag4_clear_changed(NULL, &a) == 1);
    assert(bls_diag4_clear_changed(&a, &a) == 0);
    BlsDiag4Clear b = a;
    b.value[2] = 9u;
    assert(bls_diag4_clear_changed(&a, &b) == 1);
    b = a;
    b.target = 0x5678u;
    assert(bls_diag4_clear_changed(&a, &b) == 1);
}

/* frag 10.5 at scale 2 (reciprocal 0.5) is guest pixel 5: bit off floor((5+0.5)*1)=5, own floor(5*2+fmod(10.5,2))=10,
   no own floor((5+0.5)*2)=11; scale 1 gives 10 either way. */
static void test_fetch_pixel(void) {
    assert(bls_fetch_pixel(10.5f, 0.5f, 2.0f, 0, 0) == 5);
    assert(bls_fetch_pixel(10.5f, 0.5f, 2.0f, 1, 1) == 10);
    assert(bls_fetch_pixel(10.5f, 0.5f, 2.0f, 1, 0) == 11);
    assert(bls_fetch_pixel(10.5f, 1.0f, 1.0f, 1, 0) == 10);
}

/* The switch's text: NULL, "" and 0 are off, 1 compares, self is the self-check and every other text is invalid. */
static void test_diff_mode(void) {
    assert(bls_diff_mode(NULL) == BLS_DIFF_OFF);
    assert(bls_diff_mode("") == BLS_DIFF_OFF);
    assert(bls_diff_mode("0") == BLS_DIFF_OFF);
    assert(bls_diff_mode("1") == BLS_DIFF_COMPARE);
    assert(bls_diff_mode("self") == BLS_DIFF_SELF);
    assert(bls_diff_mode("2") == BLS_DIFF_INVALID);
    assert(bls_diff_mode("Self") == BLS_DIFF_INVALID);
    assert(bls_diff_mode("1x") == BLS_DIFF_INVALID);
}

/* Decision 3: compare mode measures the program that the selection gives, the lit program when the view is Off; self
   mode reads the same draw without a debug view and keeps its conditions. Each condition false alone refuses it. */
static void test_diff_measures(void) {
    const uint64_t hash = BLS_LIT_HASH;
    assert(bls_diff_measures(BLS_DIFF_COMPARE, 1, BLS_VIEW_OFF, hash, 1, 1) == 1);
    assert(bls_diff_measures(BLS_DIFF_COMPARE, 1, BLS_VIEW_MATERIAL, hash, 1, 1) == 1);
    assert(bls_diff_measures(BLS_DIFF_COMPARE, 0, BLS_VIEW_OFF, hash, 1, 1) == 0);
    assert(bls_diff_measures(BLS_DIFF_COMPARE, 1, BLS_VIEW_OFF, BLS_LIT_HASH_SECOND, 1, 1) == 0);
    assert(bls_diff_measures(BLS_DIFF_COMPARE, 1, BLS_VIEW_OFF, hash, 0, 1) == 0);
    assert(bls_diff_measures(BLS_DIFF_COMPARE, 1, BLS_VIEW_OFF, hash, 1, 0) == 0);
    assert(bls_diff_measures(BLS_DIFF_SELF, 1, BLS_VIEW_OFF, hash, 1, 1) == 1);
    assert(bls_diff_measures(BLS_DIFF_SELF, 1, BLS_VIEW_MATERIAL, hash, 1, 1) == 1);
    assert(bls_diff_measures(BLS_DIFF_SELF, 0, BLS_VIEW_MATERIAL, hash, 1, 1) == 0);
    assert(bls_diff_measures(BLS_DIFF_SELF, 1, BLS_VIEW_MATERIAL, hash, 0, 1) == 0);
    assert(bls_diff_measures(BLS_DIFF_SELF, 1, BLS_VIEW_MATERIAL, BLS_LIT_HASH_SECOND, 1, 1) == 0);
    assert(bls_diff_measures(BLS_DIFF_SELF, 1, BLS_VIEW_MATERIAL, hash, 1, 0) == 0);
    assert(bls_diff_measures(BLS_DIFF_OFF, 1, BLS_VIEW_MATERIAL, hash, 1, 1) == 0);
}

/* rel 0, 1/128, 1/64, 1/32, 1/16, 1/8, 1/4 and 1/2 give buckets 0, 1, 1, 2, 2, 3, 3, 4. rel is |h - g| over the
   larger of h and g: h is 1 and g is 1 - rel. Both values not finite give bucket 4 and the NaN flag; one value not
   finite with the other finite gives bucket 4 without the flag. Below the floor the floor is the divisor. */
static void test_diff_bucket(void) {
    const float rel[8] = {0.0f,      1.0f / 128.0f, 1.0f / 64.0f, 1.0f / 32.0f,
                          1.0f / 16.0f, 1.0f / 8.0f,   1.0f / 4.0f,  1.0f / 2.0f};
    const uint32_t want[8] = {0u, 1u, 1u, 2u, 2u, 3u, 3u, 4u};
    for (int i = 0; i < 8; ++i) {
        const float h = 1.0f, g = h - rel[i];
        const float diff = h > g ? h - g : g - h;
        int nan = -1;
        assert(bls_diff_bucket(diff, h, g, &nan) == want[i]);
        assert(nan == 0);
    }
    int nan = 0;
    const float q = NAN;
    assert(bls_diff_bucket(NAN, q, q, &nan) == 4u);
    assert(nan == 1);
    assert(bls_diff_bucket(INFINITY, INFINITY, 1.0f, &nan) == 4u);
    assert(nan == 0);
    assert(bls_diff_bucket(NAN, q, 1.0f, &nan) == 4u);
    assert(nan == 0);
    assert(bls_diff_bucket(1e-5f, 1e-5f, 0.0f, &nan) == 3u);
    assert(nan == 0);
    assert(bls_diff_bucket(5e-6f, 5e-6f, 0.0f, &nan) == 2u);
    assert(nan == 0);
}

/* The ids 0x00, 0x20, 0x40, 0x60, 0x80, 0xA0, 0xC0, 0xE0, 0x1F and 0x3F give classes 0 to 7, then 0 and 1. */
static void test_diff_class(void) {
    const uint32_t id[10] = {0x00u, 0x20u, 0x40u, 0x60u, 0x80u, 0xA0u, 0xC0u, 0xE0u, 0x1Fu, 0x3Fu};
    const uint32_t want[10] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 0u, 1u};
    for (int i = 0; i < 10; ++i) assert(bls_diff_class(id[i]) == want[i]);
}

/* A fixed set of counters gives the exact line; 16 bytes hold a truncated, terminated text and a 0. */
static void test_diff_format(void) {
    const uint64_t hist[BLS_DIFF_BUCKETS] = {10u, 20u, 30u, 40u, 50u};
    const uint64_t cls[BLS_DIFF_CLASSES] = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u};
    const float max_abs = 0.5f;
    uint32_t bits;
    memcpy(&bits, &max_abs, sizeof bits);
    char out[BLS_DIFF_LINE_MAX];
    const int n = bls_diff_format(out, sizeof out, 5u, BLS_DIFF_COMPARE, 2u, hist, 3u, bits, cls);
    const char* want = "bls: diff frame=5 mode=1 draws=2 px=150 h0=10 h1=20 h2=30 h3=40 h4=50 nan=3 max_abs=0.5 "
                       "cls=1 2 3 4 5 6 7 8\n";
    assert(n == (int)strlen(want));
    assert(strcmp(out, want) == 0);
    char small[16];
    assert(bls_diff_format(small, sizeof small, 5u, BLS_DIFF_COMPARE, 2u, hist, 3u, bits, cls) == 0);
    assert(small[sizeof small - 1] == '\0');
    assert(strlen(small) == sizeof small - 1);
    char self[BLS_DIFF_LINE_MAX];
    assert(bls_diff_format(self, sizeof self, 308u, BLS_DIFF_SELF, 1u, hist, 0u, 0u, cls) > 0);
    assert(strstr(self, "mode=self") != NULL);
}

/* Frames 1..8 log, 9..307 do not, 308 and 608 do, and no line comes after 64. */
static void test_diff_logs(void) {
    for (uint64_t f = 1; f <= 8; ++f) assert(bls_diff_logs(f, 0) == 1);
    for (uint64_t f = 9; f <= 307; ++f) assert(bls_diff_logs(f, 0) == 0);
    assert(bls_diff_logs(308, 0) == 1);
    assert(bls_diff_logs(309, 0) == 0);
    assert(bls_diff_logs(608, 0) == 1);
    assert(bls_diff_logs(1, BLS_DIFF_MAX_LINES) == 0);
    assert(bls_diff_logs(308, BLS_DIFF_MAX_LINES) == 0);
}

/* The fault rule: a fault when a pixel is in bucket 3 or 4, or a NaN pixel was counted. */
static void test_diff_is_fault(void) {
    const uint64_t none[BLS_DIFF_BUCKETS] = {10u, 20u, 30u, 0u, 0u};
    const uint64_t b3[BLS_DIFF_BUCKETS] = {0u, 0u, 0u, 1u, 0u};
    const uint64_t b4[BLS_DIFF_BUCKETS] = {0u, 0u, 0u, 0u, 1u};
    assert(bls_diff_is_fault(none, 0u) == 0);
    assert(bls_diff_is_fault(b3, 0u) == 1);
    assert(bls_diff_is_fault(b4, 0u) == 1);
    assert(bls_diff_is_fault(none, 1u) == 1);
}

/* A fixed set of fault counters gives the exact line; 16 bytes hold a truncated, terminated text and a 0. */
static void test_diff_format_fault(void) {
    const uint64_t cls[BLS_DIFF_CLASSES] = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u};
    const float max_abs = 0.5f;
    uint32_t bits;
    memcpy(&bits, &max_abs, sizeof bits);
    char out[BLS_DIFF_LINE_MAX];
    const int n = bls_diff_format_fault(out, sizeof out, 5u, bits, 3u, cls);
    const char* want = "bls: diff fault frame=5 max_abs=0.5 nan=3 cls=1 2 3 4 5 6 7 8\n";
    assert(n == (int)strlen(want));
    assert(strcmp(out, want) == 0);
    char small[16];
    assert(bls_diff_format_fault(small, sizeof small, 5u, bits, 3u, cls) == 0);
    assert(small[sizeof small - 1] == '\0');
    assert(strlen(small) == sizeof small - 1);
}

/* The fault cap: 31 lines and fewer write a fault line, 32 writes the limit once, 33 and more write none. */
static void test_diff_fault_logs(void) {
    assert(BLS_DIFF_MAX_FAULT_LINES == 32u);
    assert(BLS_DIFF_MAX_DRAW_STATES == 8u);
    assert(bls_diff_fault_logs(31u) == BLS_DIFF_FAULT_FRAME);
    assert(bls_diff_fault_logs(32u) == BLS_DIFF_FAULT_LIMIT);
    assert(bls_diff_fault_logs(33u) == BLS_DIFF_FAULT_NONE);
}

/* The diag2 caps are 256, 512 and 256: cap - 1 writes a line, cap writes the one limit line, cap + 1 writes none. */
static void test_diag2_cap(void) {
    assert(BLS_DIAG2_MAX_MAT == 256u);
    assert(BLS_DIAG2_MAX_LIT == 512u);
    assert(BLS_DIAG2_MAX_S3 == 256u);
    assert(bls_diag2_mat_cap(BLS_DIAG2_MAX_MAT - 1u) == BLS_DIAG2_LOG_LINE);
    assert(bls_diag2_mat_cap(BLS_DIAG2_MAX_MAT) == BLS_DIAG2_LOG_LIMIT);
    assert(bls_diag2_mat_cap(BLS_DIAG2_MAX_MAT + 1u) == BLS_DIAG2_LOG_NONE);
    assert(bls_diag2_lit_cap(BLS_DIAG2_MAX_LIT - 1u) == BLS_DIAG2_LOG_LINE);
    assert(bls_diag2_lit_cap(BLS_DIAG2_MAX_LIT) == BLS_DIAG2_LOG_LIMIT);
    assert(bls_diag2_lit_cap(BLS_DIAG2_MAX_LIT + 1u) == BLS_DIAG2_LOG_NONE);
    assert(bls_diag2_s3_cap(BLS_DIAG2_MAX_S3 - 1u) == BLS_DIAG2_LOG_LINE);
    assert(bls_diag2_s3_cap(BLS_DIAG2_MAX_S3) == BLS_DIAG2_LOG_LIMIT);
    assert(bls_diag2_s3_cap(BLS_DIAG2_MAX_S3 + 1u) == BLS_DIAG2_LOG_NONE);
}

/* The seen array finds a triple only when all three values are equal, not when only the hash is equal. */
static void test_diag2_mat_found(void) {
    const BlsDiag2Mat seen[2] = {{UINT64_C(0x0123456789abcdef), 0x0000002Au, 0x0000BEEFu},
                                 {UINT64_C(0xfedcba9876543210), 0x00000011u, 0x00000022u}};
    BlsDiag2Mat t = seen[0];
    assert(bls_diag2_mat_found(seen, 2, &t) == 1);
    t.w54 = 0x0000BEF0u;
    assert(bls_diag2_mat_found(seen, 2, &t) == 0);
    t = seen[0];
    t.fs = BLS_LIT_HASH;
    assert(bls_diag2_mat_found(seen, 2, &t) == 0);
    assert(bls_diag2_mat_found(NULL, 2, &t) == 0);
    assert(bls_diag2_mat_found(seen, 2, NULL) == 0);
}

/* The lit set compares all ten values: a word, an image identity or a readability bit changed is a change. */
static void test_diag2_lit_changed(void) {
    BlsDiag2Lit a;
    memset(&a, 0, sizeof a);
    a.word[0] = 0x3F800000u;
    a.word[1] = 0x40000000u;
    a.word[2] = 0x40400000u;
    a.word[3] = 0x40800000u;
    a.word[4] = 0x40A00000u;
    a.word[5] = 0x40C00000u;
    a.word[6] = 0x40E00000u;
    a.word[7] = 0x3E800000u;
    a.img34 = UINT64_C(0x0000000012345678);
    a.img08 = UINT64_C(0x000000009abcdef0);
    a.have = 0x3FFu;
    BlsDiag2Lit b = a;
    assert(bls_diag2_lit_changed(&a, &b) == 0);
    b.word[3] ^= 1u;
    assert(bls_diag2_lit_changed(&a, &b) == 1);
    b = a;
    b.img08 += 1u;
    assert(bls_diag2_lit_changed(&a, &b) == 1);
    b = a;
    b.have &= ~1u;
    assert(bls_diag2_lit_changed(&a, &b) == 1);
    assert(bls_diag2_lit_changed(NULL, &a) == 1);
}

/* Decision 2: the exact material line; a missing word is "-"; 16 bytes are too small and give 0. */
static void test_diag2_format_mat(void) {
    const BlsDiag2Mat t = {UINT64_C(0x0123456789abcdef), 0x0000002Au, 0x0000BEEFu};
    char out[BLS_DIAG2_LINE_MAX];
    const char* want = "bls: diag2 mat frame=5 fs=0123456789abcdef w50=0000002a w54=0000beef\n";
    const int n = bls_diag2_format_mat(out, sizeof out, 5u, &t, 3u);
    assert(n == (int)strlen(want));
    assert(strcmp(out, want) == 0);
    const char* want_one = "bls: diag2 mat frame=5 fs=0123456789abcdef w50=0000002a w54=-\n";
    assert(bls_diag2_format_mat(out, sizeof out, 5u, &t, 1u) == (int)strlen(want_one));
    assert(strcmp(out, want_one) == 0);
    char small[16];
    assert(bls_diag2_format_mat(small, sizeof small, 5u, &t, 3u) == 0);
    assert(small[sizeof small - 1] == '\0');
    assert(strlen(small) == sizeof small - 1);
}

/* Decision 3: the exact lit line in the order w950..w968, w3e0, img34, img08; a missing word is "-"; 16 bytes are too
   small and give 0. */
static void test_diag2_format_lit(void) {
    BlsDiag2Lit lit;
    memset(&lit, 0, sizeof lit);
    lit.word[0] = 0x3F800000u;
    lit.word[1] = 0x40000000u;
    lit.word[2] = 0x40400000u;
    lit.word[3] = 0x40800000u;
    lit.word[4] = 0x40A00000u;
    lit.word[5] = 0x40C00000u;
    lit.word[6] = 0x40E00000u;
    lit.word[7] = 0x3E800000u;
    lit.img34 = UINT64_C(0x0000000012345678);
    lit.img08 = UINT64_C(0x000000009abcdef0);
    lit.have = 0x3FFu;
    char out[BLS_DIAG2_LINE_MAX];
    const char* want = "bls: diag2 lit frame=7 w950=3f800000 w954=40000000 w958=40400000 w95c=40800000 "
                       "w960=40a00000 w964=40c00000 w968=40e00000 w3e0=3e800000 img34=0000000012345678 "
                       "img08=000000009abcdef0\n";
    const int n = bls_diag2_format_lit(out, sizeof out, 7u, &lit);
    assert(n == (int)strlen(want));
    assert(strcmp(out, want) == 0);
    lit.have &= ~1u;
    const char* want_one = "bls: diag2 lit frame=7 w950=- w954=40000000 w958=40400000 w95c=40800000 "
                           "w960=40a00000 w964=40c00000 w968=40e00000 w3e0=3e800000 img34=0000000012345678 "
                           "img08=000000009abcdef0\n";
    assert(bls_diag2_format_lit(out, sizeof out, 7u, &lit) == (int)strlen(want_one));
    assert(strcmp(out, want_one) == 0);
    char small[16];
    assert(bls_diag2_format_lit(small, sizeof small, 7u, &lit) == 0);
    assert(small[sizeof small - 1] == '\0');
    assert(strlen(small) == sizeof small - 1);
}

/* Decision 4: the exact slot-3 line; a pair that is equal has same=1, a missing draw prints 0 and same=0, "-" is the
   unreadable field, and 16 bytes are too small and give 0. */
static void test_diag2_format_s3(void) {
    BlsDiag2S3 pair = {UINT64_C(0x1111111122222222), UINT64_C(0x1111111122222222), 1, 1, 1};
    char out[BLS_DIAG2_LINE_MAX];
    const char* want = "bls: diag2 s3 frame=9 sky=1111111122222222 lit=1111111122222222 same=1\n";
    const int n = bls_diag2_format_s3(out, sizeof out, 9u, &pair);
    assert(n == (int)strlen(want));
    assert(strcmp(out, want) == 0);
    BlsDiag2S3 miss = {0, 0, 1, 1, 0};
    const char* want_miss = "bls: diag2 s3 frame=9 sky=0000000000000000 lit=0000000000000000 same=0\n";
    assert(bls_diag2_format_s3(out, sizeof out, 9u, &miss) == (int)strlen(want_miss));
    assert(strcmp(out, want_miss) == 0);
    BlsDiag2S3 one = {UINT64_C(0x1111111122222222), 0, 1, 0, 0};
    const char* want_one = "bls: diag2 s3 frame=9 sky=1111111122222222 lit=- same=0\n";
    assert(bls_diag2_format_s3(out, sizeof out, 9u, &one) == (int)strlen(want_one));
    assert(strcmp(out, want_one) == 0);
    char small[16];
    assert(bls_diag2_format_s3(small, sizeof small, 9u, &pair) == 0);
    assert(small[sizeof small - 1] == '\0');
    assert(strlen(small) == sizeof small - 1);
}

/* The lit word offsets: 0..6 are +0x950..+0x968 with a stride of 4, and 7 is +0x3E0. */
static void test_diag2_lit_off(void) {
    assert(bls_diag2_lit_off(0u) == 0x950u);
    assert(bls_diag2_lit_off(1u) == 0x954u);
    assert(bls_diag2_lit_off(6u) == 0x968u);
    assert(bls_diag2_lit_off(7u) == 0x3E0u);
}

/* The diag3 word count is 94 from 0x4A0 to 0x614 inclusive. */
static void test_diag3_word_count(void) {
    assert(BLS_DIAG3_FIRST == 0x4A0u);
    assert(BLS_DIAG3_LAST == 0x614u);
    assert(BLS_DIAG3_WORDS == 94u);
    assert(bls_diag3_word_count(BLS_DIAG3_FIRST, BLS_DIAG3_LAST) == 94u);
}

/* The diag3 compare: all equal; one word at 0x590; two words with the first reported; a word not readable in one array
   is not counted in nread or ndiff. */
static void test_diag3_compare(void) {
    uint32_t sky[BLS_DIAG3_WORDS];
    uint32_t lit[BLS_DIAG3_WORDS];
    BlsDiag3Mask sky_read = {~UINT64_C(0), (UINT64_C(1) << (BLS_DIAG3_WORDS - 64u)) - 1u};
    BlsDiag3Mask lit_read = sky_read;
    for (uint32_t i = 0; i < BLS_DIAG3_WORDS; ++i) sky[i] = lit[i] = 0x3F800000u + i;
    BlsDiag3Compare c;
    bls_diag3_compare(sky, lit, &sky_read, &lit_read, &c);
    assert(c.nread == 94u);
    assert(c.ndiff == 0u);
    assert(c.off0 == -1);
    lit[60] ^= 1u;
    bls_diag3_compare(sky, lit, &sky_read, &lit_read, &c);
    assert(c.nread == 94u);
    assert(c.ndiff == 1u);
    assert(c.off0 == 0x590);
    lit[61] ^= 1u;
    lit[62] ^= 1u;
    bls_diag3_compare(sky, lit, &sky_read, &lit_read, &c);
    assert(c.nread == 94u);
    assert(c.ndiff == 3u);
    assert(c.off0 == 0x590);
    lit[60] ^= 1u;
    bls_diag3_compare(sky, lit, &sky_read, &lit_read, &c);
    assert(c.nread == 94u);
    assert(c.ndiff == 2u);
    assert(c.off0 == 0x594);
    sky_read = lit_read;
    sky_read.lo &= ~(UINT64_C(1) << 62u);
    lit[62] ^= 1u;
    bls_diag3_compare(sky, lit, &sky_read, &lit_read, &c);
    assert(c.nread == 93u);
    assert(c.ndiff == 1u);
    assert(c.off0 == 0x594);
    bls_diag3_compare(NULL, lit, &sky_read, &lit_read, &c);
    assert(c.nread == 0u && c.ndiff == 0u && c.off0 == -1);
}

/* The diag3 tuple test: equal tuples, one changed colour word, and a changed missing flag. */
static void test_diag3_line_changed(void) {
    BlsDiag3Line a;
    memset(&a, 0, sizeof a);
    a.nread = 94u;
    a.ndiff = 1u;
    a.off0 = 0x590;
    a.sky[0] = 0x3F800000u;
    a.sky_have = 0xFu;
    a.lit_have = 0xFu;
    BlsDiag3Line b = a;
    assert(bls_diag3_line_changed(&a, &b) == 0);
    b.lit[3] ^= 1u;
    assert(bls_diag3_line_changed(&a, &b) == 1);
    b = a;
    b.missing = BLS_DIAG3_MISSING_LIT;
    assert(bls_diag3_line_changed(&a, &b) == 1);
    b = a;
    b.sky_have &= (uint8_t)~(1u << 2);
    assert(bls_diag3_line_changed(&a, &b) == 1);
    assert(bls_diag3_line_changed(NULL, &a) == 1);
}

/* The diag3 cap is 512: cap - 1 writes a line, cap writes the one limit line, cap + 1 writes none. */
static void test_diag3_cap(void) {
    assert(BLS_DIAG3_MAX_LINES == 512u);
    assert(bls_diag3_cap(BLS_DIAG3_MAX_LINES - 1u) == BLS_DIAG2_LOG_LINE);
    assert(bls_diag3_cap(BLS_DIAG3_MAX_LINES) == BLS_DIAG2_LOG_LIMIT);
    assert(bls_diag3_cap(BLS_DIAG3_MAX_LINES + 1u) == BLS_DIAG2_LOG_NONE);
}

/* The exact diag3 compare line in the order s590..s59c, l590..l59c; a missing colour word is "-"; off0 none is "-";
   16 bytes are too small and give 0. */
static void test_diag3_format_line(void) {
    BlsDiag3Line line;
    memset(&line, 0, sizeof line);
    line.nread = 94u;
    line.ndiff = 1u;
    line.off0 = 0x590;
    line.sky[0] = 0x3F800000u;
    line.sky[1] = 0x40000000u;
    line.sky[2] = 0x40400000u;
    line.sky[3] = 0x40800000u;
    line.lit[0] = 0x3F800000u;
    line.lit[1] = 0x40000000u;
    line.lit[2] = 0x40400000u;
    line.lit[3] = 0x40C00000u;
    line.sky_have = 0xFu;
    line.lit_have = 0xFu;
    char out[BLS_DIAG3_LINE_MAX];
    const char* want = "bls: diag3 frame=5 nread=94 ndiff=1 off0=590 s590=3f800000 s594=40000000 "
                       "s598=40400000 s59c=40800000 l590=3f800000 l594=40000000 l598=40400000 l59c=40c00000\n";
    const int n = bls_diag3_format_line(out, sizeof out, 5u, &line);
    assert(n == (int)strlen(want));
    assert(strcmp(out, want) == 0);
    line.lit_have &= (uint8_t)~(1u << 3);
    const char* want_one = "bls: diag3 frame=5 nread=94 ndiff=1 off0=590 s590=3f800000 s594=40000000 "
                           "s598=40400000 s59c=40800000 l590=3f800000 l594=40000000 l598=40400000 l59c=-\n";
    assert(bls_diag3_format_line(out, sizeof out, 5u, &line) == (int)strlen(want_one));
    assert(strcmp(out, want_one) == 0);
    line.ndiff = 0u;
    line.off0 = -1;
    const char* want_off = "bls: diag3 frame=5 nread=94 ndiff=0 off0=- s590=3f800000 s594=40000000 "
                           "s598=40400000 s59c=40800000 l590=3f800000 l594=40000000 l598=40400000 l59c=-\n";
    assert(bls_diag3_format_line(out, sizeof out, 5u, &line) == (int)strlen(want_off));
    assert(strcmp(out, want_off) == 0);
    char small[16];
    assert(bls_diag3_format_line(small, sizeof small, 5u, &line) == 0);
    assert(small[sizeof small - 1] == '\0');
    assert(strlen(small) == sizeof small - 1);
}

/* The exact diag3 missing line for each missing draw; 16 bytes are too small and give 0. */
static void test_diag3_format_missing(void) {
    char out[BLS_DIAG3_LINE_MAX];
    const char* want_sky = "bls: diag3 frame=9 missing=sky\n";
    const int n = bls_diag3_format_missing(out, sizeof out, 9u, BLS_DIAG3_MISSING_SKY);
    assert(n == (int)strlen(want_sky));
    assert(strcmp(out, want_sky) == 0);
    const char* want_lit = "bls: diag3 frame=9 missing=lit\n";
    assert(bls_diag3_format_missing(out, sizeof out, 9u, BLS_DIAG3_MISSING_LIT) == (int)strlen(want_lit));
    assert(strcmp(out, want_lit) == 0);
    char small[16];
    assert(bls_diag3_format_missing(small, sizeof small, 9u, BLS_DIAG3_MISSING_SKY) == 0);
    assert(small[sizeof small - 1] == '\0');
    assert(strlen(small) == sizeof small - 1);
}

/* The AO target clamp: below Indirect only gives it, above As before gives it, and both ends keep their value. */
static void test_ao_target_clamp(void) {
    assert(bls_ao_target_clamp(-1) == BLS_AO_TARGET_INDIRECT);
    assert(bls_ao_target_clamp(0) == BLS_AO_TARGET_INDIRECT);
    assert(bls_ao_target_clamp(1) == BLS_AO_TARGET_AS_BEFORE);
    assert(bls_ao_target_clamp(2) == BLS_AO_TARGET_AS_BEFORE);
}

/* The foliage ids and weights match foliage_math.h for all 64 ids; terrain id 2 has weight 0 even when up. */
static void test_foliage_ids_and_weights(void) {
    for (uint32_t id = 0; id < 64u; ++id) {
        assert((bls_foliage_is_leaf(id) != 0) == (foliage_is_leaf(id) != 0));
        assert((bls_foliage_is_grass(id) != 0) == (foliage_is_grass(id) != 0));
        assert(bls_foliage_weight(id) == foliage_class_weight(id));
    }
    const uint32_t leaves[3] = {13u, 17u, 18u};
    const uint32_t grass[2] = {15u, 19u};
    for (int i = 0; i < 3; ++i) {
        assert(bls_foliage_is_leaf(leaves[i]) == 1);
        assert(bls_foliage_is_grass(leaves[i]) == 0);
        assert(bls_foliage_weight(leaves[i]) == 1.0f);
    }
    for (int i = 0; i < 2; ++i) {
        assert(bls_foliage_is_leaf(grass[i]) == 0);
        assert(bls_foliage_is_grass(grass[i]) == 1);
        assert(bls_foliage_weight(grass[i]) == 0.7f);
    }
    for (uint32_t id = 0; id < 64u; ++id)
        if (id != 13u && id != 17u && id != 18u && id != 15u && id != 19u) assert(bls_foliage_weight(id) == 0.0f);
    const uint32_t terrain_id = 66u & BLS_FOLIAGE_ID_BITS;
    assert(terrain_id == 2u);
    assert(bls_normal_is_grass(0.0f, 1.0f, 0.0f) == 1u);
    assert(bls_foliage_is_leaf(terrain_id) == 0);
    assert(bls_foliage_is_grass(terrain_id) == 0);
    assert(bls_foliage_weight(terrain_id) == 0.0f);
}

/* The foliage strength clamp: below 0 gives 0, above 2 gives 2, NaN gives 0.80, and in-range values stay. */
static void test_foliage_strength_clamp(void) {
    assert(bls_foliage_strength_clamp(-0.1f) == 0.0f);
    assert(bls_foliage_strength_clamp(0.0f) == 0.0f);
    assert(bls_foliage_strength_clamp(0.5f) == 0.5f);
    assert(bls_foliage_strength_clamp(0.80f) == 0.80f);
    assert(bls_foliage_strength_clamp(1.5f) == 1.5f);
    assert(bls_foliage_strength_clamp(2.0f) == 2.0f);
    assert(bls_foliage_strength_clamp(2.1f) == 2.0f);
    assert(bls_foliage_strength_clamp(NAN) == 0.80f);
}

/* The foliage back light: distortion 0.2, power 6, transmission 0.5; leaves flip when dot(N, V) < 0, grass does not. */
static void test_foliage_formula(void) {
    const float leaf_n[3] = {0.0f, 0.0f, 1.0f};
    const float leaf_v[3] = {0.0f, 0.70710678f, -0.70710678f};
    const float sun_t[3] = {0.0f, 0.0f, -1.0f};
    const float leaf_expected = 0.125f + 0.5f * 1.0f;
    const float leaf_back = bls_foliage_back(leaf_n, leaf_v, sun_t, 13u);
    assert(fabsf(leaf_back - 0.625f) < 1e-5f);
    assert(fabsf(leaf_back - leaf_expected) < 1e-5f);
    const float grass_n[3] = {0.0f, 1.0f, 0.0f};
    const float grass_v[3] = {0.0f, -1.0f, 0.0f};
    const float grass_back = bls_foliage_back(grass_n, grass_v, sun_t, 15u);
    const float grass_expected = 1.0f / 17576.0f;
    assert(fabsf(grass_back - grass_expected) < 1e-6f);
    assert(bls_foliage_back(NULL, leaf_v, sun_t, 13u) == 0.0f);
    assert(bls_foliage_back(leaf_n, NULL, sun_t, 13u) == 0.0f);
    assert(bls_foliage_back(leaf_n, leaf_v, NULL, 13u) == 0.0f);
}

/* The second variant's foliage debug grey: view 1 leaf 1, grass 0.5, other 0; view 2 clamped back for foliage;
   views 3 and 4 give 0 for every id, and off or out-of-range views give 0. */
static void test_foliage_debug_grey_second(void) {
    assert(bls_foliage_debug_grey_second(1u, 13u, 0.0f) == 1.0f);
    assert(bls_foliage_debug_grey_second(1u, 17u, 0.0f) == 1.0f);
    assert(bls_foliage_debug_grey_second(1u, 19u, 0.0f) == 0.5f);
    assert(bls_foliage_debug_grey_second(1u, 2u, 0.0f) == 0.0f);
    assert(bls_foliage_debug_grey_second(2u, 13u, 0.625f) == 0.625f);
    assert(bls_foliage_debug_grey_second(2u, 15u, 1.5f) == 1.0f);
    assert(bls_foliage_debug_grey_second(2u, 13u, -0.5f) == 0.0f);
    assert(bls_foliage_debug_grey_second(2u, 13u, NAN) == 0.0f);
    assert(bls_foliage_debug_grey_second(2u, 2u, 0.5f) == 0.0f);
    for (uint32_t id = 0; id < 64u; ++id) {
        assert(bls_foliage_debug_grey_second(3u, id, 0.5f) == 0.0f);
        assert(bls_foliage_debug_grey_second(4u, id, 0.5f) == 0.0f);
    }
    assert(bls_foliage_debug_grey_second(0u, 13u, 0.5f) == 0.0f);
    assert(bls_foliage_debug_grey_second(5u, 13u, 0.5f) == 0.0f);
}

int main(void) {
    test_slots();
    test_iface();
    test_second_slots_and_iface();
    test_select();
    test_material();
    test_grass_normal();
    test_palette();
    test_debug_view();
    test_terrain_model();
    test_terrain_bank3_readable();
    test_terrain_shine_clamp();
    test_terrain_factor();
    test_terrain_roughness();
    test_sky_ambient_clamp();
    test_ao_target_clamp();
    test_foliage_ids_and_weights();
    test_foliage_strength_clamp();
    test_foliage_formula();
    test_foliage_debug_grey_second();
    test_luma();
    test_tint();
    test_hemi_weight();
    test_sky_ambient_factor();
    test_contact_clamp();
    test_contact_fade();
    test_contact_steps();
    test_contact_weight();
    test_contact_amount();
    test_contact_visibility();
    test_contact_lit();
    test_contact_game();
    test_contact_added();
    test_contact_step();
    test_contact_refine();
    test_contact_project();
    test_contact_scene_depth();
    test_diag4_clear_changed();
    test_fetch_pixel();
    test_diff_mode();
    test_diff_measures();
    test_diff_bucket();
    test_diff_class();
    test_diff_format();
    test_diff_logs();
    test_diff_is_fault();
    test_diff_format_fault();
    test_diff_fault_logs();
    test_diag2_cap();
    test_diag2_mat_found();
    test_diag2_lit_changed();
    test_diag2_format_mat();
    test_diag2_format_lit();
    test_diag2_format_s3();
    test_diag2_lit_off();
    test_diag3_word_count();
    test_diag3_compare();
    test_diag3_line_changed();
    test_diag3_cap();
    test_diag3_format_line();
    test_diag3_format_missing();
    puts("bls_math: ok");
    return 0;
}
