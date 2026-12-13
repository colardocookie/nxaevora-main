/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The rules of the Better Lighting System (gpu/vk/bls_math.h): the lit program's slot table and bank set, the interface
   compare, the substitution decision, the material bit fields, the palette and the debug view. The expected values come
   from the caller's decisions, not from the code under test. */
#include "nx/gpu/vk/bls_math.h"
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

/* Decision 2: Off gives the game program. On gives the debug view when one is chosen and the lit program when the
   view is Off, under the same hash, variant-key and interface conditions as before. Each condition false alone gives
   the game program. */
static void test_select(void) {
    const uint64_t hash = BLS_LIT_HASH;
    for (int view = BLS_VIEW_OFF; view <= BLS_VIEW_SHADOW; ++view) {
        assert(bls_select(0, view, hash, 1, 1) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, hash, 0, 1) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, hash, 1, 0) == BLS_PROGRAM_GAME);
        assert(bls_select(1, view, BLS_LIT_HASH_SECOND, 1, 1) == BLS_PROGRAM_GAME);
        assert(bls_substitute(0, view, hash, 1, 1) == 0);
    }
    for (int view = BLS_VIEW_MATERIAL; view <= BLS_VIEW_SHADOW; ++view) {
        assert(bls_select(1, view, hash, 1, 1) == BLS_PROGRAM_DEBUG);
        assert(bls_substitute(1, view, hash, 1, 1) == 1);
    }
    assert(bls_select(1, BLS_VIEW_OFF, hash, 1, 1) == BLS_PROGRAM_LIT);
    assert(bls_substitute(1, BLS_VIEW_OFF, hash, 1, 1) == 1);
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

/* The names of the debug views map to their values and off is 0; a value out of 0 to 6 gives 0. */
static void test_debug_view(void) {
    assert(BLS_VIEW_OFF == 0);
    assert(BLS_VIEW_MATERIAL == 1);
    assert(BLS_VIEW_NORMAL == 2);
    assert(BLS_VIEW_ROUGHNESS == 3);
    assert(BLS_VIEW_METALNESS == 4);
    assert(BLS_VIEW_OCCLUSION == 5);
    assert(BLS_VIEW_SHADOW == 6);
    for (int i = 0; i <= BLS_VIEW_SHADOW; ++i) assert(bls_debug_view(i) == i);
    assert(bls_debug_view(-1) == 0);
    assert(bls_debug_view(7) == 0);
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

int main(void) {
    test_slots();
    test_iface();
    test_select();
    test_material();
    test_palette();
    test_debug_view();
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
    puts("bls_math: ok");
    return 0;
}
