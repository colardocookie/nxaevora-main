/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The rules of the Better Lighting System without the renderer: the lit program that the debug view replaces, its
   texture slot table and constant bank set, the interface compare, the substitution decision, the material bit fields,
   the palette and the debug view. Pure C, no Vulkan call, no global and no allocation; a refused call returns its
   reason and changes nothing. */
#ifndef SNX_VK_BLS_MATH_H
#define SNX_VK_BLS_MATH_H
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The fragment program of the game's lit draws that the debug view replaces (89619027ba43e5d3). */
#define BLS_LIT_HASH UINT64_C(0x89619027ba43e5d3)
/* The second lit program, replaced by the second host program (fddd1ce88da11da0). */
#define BLS_LIT_HASH_SECOND UINT64_C(0xfddd1ce88da11da0)
/* The texture slots of 89619027: the handle word, the ShaderInfo type (1 2D, 3 cube) and the constant banks. */
#define BLS_SLOT_COUNT 13
#define BLS_IFACE_OK (-1)
#define BLS_IFACE_BANKS BLS_SLOT_COUNT
#define BLS_HANDLE_NORMAL 0x2Cu
#define BLS_HANDLE_DEPTH 0x32u
#define BLS_HANDLE_SIZE 0x36u
#define BLS_HANDLE_OCCLUSION 0x38u
#define BLS_HANDLE_MATERIAL 0x2Au
#define BLS_HANDLE_METAL 0x2Eu
#define BLS_HANDLE_DIFFUSE 0x34u
#define BLS_HANDLE_DIFFUSE_VOLUME 0x8u
#define BLS_HANDLE_SPECULAR_VOLUME 0xAu
#define BLS_HANDLE_SUN_SHADOW 0xCu
#define BLS_HANDLE_EMISSIVE 0x30u
#define BLS_HANDLE_UNKNOWN 0x3Au
/* The ShaderInfo slot of the lit program's base colour (handle 0x2A), the SNX_BLS_DIFF class source. */
#define BLS_SLOT_BASE_COLOUR 4
/* The banks the program reads: 1, 3, 4 and 16. */
#define BLS_BANK_MASK ((UINT32_C(1) << 1) | (UINT32_C(1) << 3) | (UINT32_C(1) << 4) | (UINT32_C(1) << 16))

/* The texture slots of the second lit program fddd1ce88da11da0 (bls-explorer-7.md Q3, bls-explorer-8.md Inputs): 12
   slots at 34-45, slot 3 the 0x28 cascade 2D array. It has its own handles, types and banks. */
#define BLS_SLOT_COUNT_SECOND 12
#define BLS_HANDLE_CASCADE 0x28u
#define BLS_HANDLE_CLOUD 0x40u
/* The banks fddd1ce88da11da0 reads: 1, 3, 4, 5 and 16; bank 1 is read up to byte 0xB8. */
#define BLS_BANK_MASK_SECOND                                                                                           \
    ((UINT32_C(1) << 1) | (UINT32_C(1) << 3) | (UINT32_C(1) << 4) | (UINT32_C(1) << 5) | (UINT32_C(1) << 16))
#define BLS_BANK1_SECOND_MIN 0xBCu /* 0xB8 plus its one 4-byte word */

/* The debug views, in the order the setting lists them. 0 is off, so no host program is drawn. */
enum {
    BLS_VIEW_OFF = 0,
    BLS_VIEW_MATERIAL = 1,
    BLS_VIEW_NORMAL = 2,
    BLS_VIEW_ROUGHNESS = 3,
    BLS_VIEW_METALNESS = 4,
    BLS_VIEW_OCCLUSION = 5,
    BLS_VIEW_SHADOW = 6,
    BLS_VIEW_TERRAIN = 7,
    BLS_VIEW_CONTACT = 8
};

/* The AO target with Better lighting on: the indirect term only, or the whole lit colour as before. */
enum {
    BLS_AO_TARGET_INDIRECT = 0,
    BLS_AO_TARGET_AS_BEFORE = 1
};

/* The material byte's fields: the low six bits are the id, bit 1 the sun shadow, bits 2..4 the light index, bit 5
   the roughness remap and bits 6..7 the shading model. */
#define BLS_MATERIAL_ID_BITS 0x3Fu
#define BLS_MATERIAL_SUN_SHIFT 1u
#define BLS_MATERIAL_LIGHT_SHIFT 2u
#define BLS_MATERIAL_LIGHT_BITS 0x7u
#define BLS_MATERIAL_REMAP_SHIFT 5u
#define BLS_MATERIAL_MODEL_SHIFT 6u
#define BLS_MATERIAL_MODEL_BITS 0x3u
/* The palette holds one colour for each of the low six id bits. */
#define BLS_PALETTE_SIZE 64u
/* The two levels a colour is scaled by: half when the sun shadow bit is 0, the whole when it is 1. */
#define BLS_PALETTE_SHADE 0.5f

/* The handle word of a slot, 0 for a slot out of the table. */
static inline uint32_t bls_slot_handle(int slot) {
    switch (slot) {
        case 0: return BLS_HANDLE_NORMAL;
        case 1: return BLS_HANDLE_DEPTH;
        case 2: return BLS_HANDLE_SIZE;
        case 3: return BLS_HANDLE_OCCLUSION;
        case 4: return BLS_HANDLE_MATERIAL;
        case 5: return BLS_HANDLE_METAL;
        case 6: return BLS_HANDLE_DIFFUSE;
        case 7: return BLS_HANDLE_DIFFUSE_VOLUME;
        case 8: return BLS_HANDLE_SIZE;
        case 9: return BLS_HANDLE_SPECULAR_VOLUME;
        case 10: return BLS_HANDLE_SUN_SHADOW;
        case 11: return BLS_HANDLE_EMISSIVE;
        case 12: return BLS_HANDLE_UNKNOWN;
        default: return 0u;
    }
}

/* The ShaderInfo type of a slot: 3 for the two cube slots, 1 for the 2D ones, 0 for a slot out of the table. */
static inline uint8_t bls_slot_type(int slot) {
    switch (slot) {
        case 0:
        case 1:
        case 2:
        case 3:
        case 4:
        case 5:
        case 7:
        case 9:
        case 10:
        case 11:
        case 12: return 1u;
        case 6:
        case 8: return 3u;
        default: return 0u;
    }
}

/* The bank set of 89619027. */
static inline uint32_t bls_bank_mask(void) { return BLS_BANK_MASK; }

/* The pixel of one axis of a fragment's texture fetch, as spirv_translate.c's scaled_coords: the guest pixel from the
   fragment's position over the reciprocal, then the scaled and rounded pixel or, with the own-position bit, the
   fragment's own pixel. */
static inline int32_t bls_fetch_pixel(float fragment, float reciprocal, float scale, int scaled, int own) {
    const int32_t guest = (int32_t)(fragment * reciprocal);
    const float factor = scaled ? scale : 1.0f;
    const float rounded = ((float)guest + 0.5f) * factor;
    const float own_pixel = (float)guest * factor + fmodf(fragment, factor);
    return (int32_t)floorf(own ? own_pixel : rounded);
}

/* The first difference of a program's interface against the table: a slot 0..12, BLS_IFACE_BANKS when only the bank
   mask differs, or BLS_IFACE_OK. A NULL table is refused with BLS_IFACE_BANKS. The table has no array slot. */
static inline int bls_iface_diff(const uint32_t handle[BLS_SLOT_COUNT], const uint8_t type[BLS_SLOT_COUNT],
                                 const uint8_t array[BLS_SLOT_COUNT], uint32_t bank_mask) {
    if (handle == NULL || type == NULL || array == NULL) return BLS_IFACE_BANKS;
    for (int i = 0; i < BLS_SLOT_COUNT; ++i)
        if (handle[i] != bls_slot_handle(i) || type[i] != bls_slot_type(i) || array[i] != 0u) return i;
    if (bank_mask != bls_bank_mask()) return BLS_IFACE_BANKS;
    return BLS_IFACE_OK;
}

/* The handle word of a second-program slot, 0 for a slot out of the table. */
static inline uint32_t bls_second_slot_handle(int slot) {
    switch (slot) {
        case 0: return BLS_HANDLE_DEPTH;
        case 1: return BLS_HANDLE_NORMAL;
        case 2: return BLS_HANDLE_SIZE;
        case 3: return BLS_HANDLE_CASCADE;
        case 4: return BLS_HANDLE_SPECULAR_VOLUME;
        case 5: return BLS_HANDLE_SIZE;
        case 6: return BLS_HANDLE_DIFFUSE;
        case 7: return BLS_HANDLE_MATERIAL;
        case 8: return BLS_HANDLE_DIFFUSE_VOLUME;
        case 9: return BLS_HANDLE_CLOUD;
        case 10: return BLS_HANDLE_UNKNOWN;
        case 11: return BLS_HANDLE_METAL;
        default: return 0u;
    }
}

/* The ShaderInfo type of a second-program slot: 3 for the two cubes (the size query at slot 2 is 2D), 1 for the other
   slots, 0 for a slot out of the table. */
static inline uint8_t bls_second_slot_type(int slot) {
    switch (slot) {
        case 5:
        case 6: return 3u;
        case 0:
        case 1:
        case 2:
        case 3:
        case 4:
        case 7:
        case 8:
        case 9:
        case 10:
        case 11: return 1u;
        default: return 0u;
    }
}

/* The array flag of a second-program slot: 1 only for the 0x28 cascade at slot 3. */
static inline uint8_t bls_second_slot_array(int slot) { return slot == 3 ? 1u : 0u; }

/* The bank set of fddd1ce88da11da0. */
static inline uint32_t bls_bank_mask_second(void) { return BLS_BANK_MASK_SECOND; }

/* The first difference of the second program's interface against its own table: a slot 0..11, BLS_IFACE_BANKS when
   only the bank mask or the bank 1 read size differs, or BLS_IFACE_OK. A NULL table is refused with BLS_IFACE_BANKS. */
static inline int bls_iface_diff_second(const uint32_t handle[BLS_SLOT_COUNT_SECOND],
                                        const uint8_t type[BLS_SLOT_COUNT_SECOND],
                                        const uint8_t array[BLS_SLOT_COUNT_SECOND], uint32_t bank_mask,
                                        uint32_t bank1_bytes) {
    if (handle == NULL || type == NULL || array == NULL) return BLS_IFACE_BANKS;
    for (int i = 0; i < BLS_SLOT_COUNT_SECOND; ++i)
        if (handle[i] != bls_second_slot_handle(i) || type[i] != bls_second_slot_type(i) ||
            array[i] != bls_second_slot_array(i))
            return i;
    if (bank_mask != bls_bank_mask_second() || bank1_bytes < BLS_BANK1_SECOND_MIN) return BLS_IFACE_BANKS;
    return BLS_IFACE_OK;
}

/* The program a lit draw is drawn by: the game's own, a debug view, the host lit program, or the second host lit
   program. */
typedef enum {
    BLS_PROGRAM_GAME = 0,
    BLS_PROGRAM_DEBUG = 1,
    BLS_PROGRAM_LIT = 2,
    BLS_PROGRAM_LIT_SECOND = 3
} BlsProgram;

/* 1 when the view is drawn by the lit program (Off and the contact shadows); the other views use their debug
   program. */
static inline int bls_view_is_lit(int debug_view) {
    return debug_view == BLS_VIEW_OFF || debug_view == BLS_VIEW_CONTACT;
}

/* The selected program. The game program unless the setting is on, the draw has no variant key and the interface
   matches. The first hash gives the lit program for Off and the contact shadows, else the debug view. The second hash
   gives the second lit program for Off and the contact shadows, else the game program. */
static inline BlsProgram bls_select(int better_lighting, int debug_view, uint64_t hash, int fk_zero, int iface_ok) {
    if (!better_lighting || !fk_zero || !iface_ok) return BLS_PROGRAM_GAME;
    if (hash == BLS_LIT_HASH) return bls_view_is_lit(debug_view) ? BLS_PROGRAM_LIT : BLS_PROGRAM_DEBUG;
    if (hash == BLS_LIT_HASH_SECOND) return bls_view_is_lit(debug_view) ? BLS_PROGRAM_LIT_SECOND : BLS_PROGRAM_GAME;
    return BLS_PROGRAM_GAME;
}

/* 1 when the host program replaces the drawn one: the debug view or the lit program (bls_select is not the game). */
static inline int bls_substitute(int better_lighting, int debug_view, uint64_t hash, int fk_zero, int iface_ok) {
    return bls_select(better_lighting, debug_view, hash, fk_zero, iface_ok) != BLS_PROGRAM_GAME;
}

/* The material id: the low six bits of the alpha byte. */
static inline uint32_t bls_material_id(uint32_t material) { return material & BLS_MATERIAL_ID_BITS; }

/* The sun shadow bit: 1 when the 0xC shadow mask is valid for the pixel. */
static inline uint32_t bls_material_sun_bit(uint32_t material) { return (material >> BLS_MATERIAL_SUN_SHIFT) & 1u; }

/* The light index of bits 2..4. */
static inline uint32_t bls_material_light(uint32_t material) {
    return (material >> BLS_MATERIAL_LIGHT_SHIFT) & BLS_MATERIAL_LIGHT_BITS;
}

/* The roughness remap bit 5. */
static inline uint32_t bls_material_remap(uint32_t material) { return (material >> BLS_MATERIAL_REMAP_SHIFT) & 1u; }

/* The shading model of bits 6..7. */
static inline uint32_t bls_material_model(uint32_t material) {
    return (material >> BLS_MATERIAL_MODEL_SHIFT) & BLS_MATERIAL_MODEL_BITS;
}

/* The palette's shade: half without the sun shadow, the whole with it. */
static inline float bls_material_shade(uint32_t material) {
    return bls_material_sun_bit(material) ? 1.0f : BLS_PALETTE_SHADE;
}

/* The world-up normal gate of the grass card: the decoded normal's y minimum and the x/z absolute maximum. */
#define BLS_GRASS_NORMAL_Y_MIN 0.999f
#define BLS_GRASS_NORMAL_XZ_MAX 0.02f

/* 1 when the normal is world up (0,1,0): the tall grass card writes this constant normal to the G-buffer. */
static inline uint32_t bls_normal_is_grass(float nx, float ny, float nz) {
    return (ny > BLS_GRASS_NORMAL_Y_MIN && fabsf(nx) < BLS_GRASS_NORMAL_XZ_MAX && fabsf(nz) < BLS_GRASS_NORMAL_XZ_MAX) ? 1u : 0u;
}

/* One channel of the 4x4x4 palette: four levels from 0 to 1. */
static inline float bls_palette_level(uint32_t level) {
    switch (level & 3u) {
        case 0: return 0.0f;
        case 1: return 1.0f / 3.0f;
        case 2: return 2.0f / 3.0f;
        default: return 1.0f;
    }
}

/* The colour of an id: bits 0-1 red, 2-3 green and 4-5 blue, so 64 distinct colours. 0 and no change of out for a
   NULL pointer. */
static inline void bls_palette_colour(uint32_t id, float out[3]) {
    if (out == NULL) return;
    out[0] = bls_palette_level(id);
    out[1] = bls_palette_level(id >> 2);
    out[2] = bls_palette_level(id >> 4);
}

/* The debug view of a setting value: the value 0 to 8, else 0. */
static inline int bls_debug_view(int value) {
    return value >= BLS_VIEW_OFF && value <= BLS_VIEW_CONTACT ? value : BLS_VIEW_OFF;
}

/* SNX_BLS_DIFF, the diagnostic that compares the game's lit draw with the host program: the switch's values, the
   relative-difference buckets, the class of a material id, the log line and its schedule. Pure C. */
#define BLS_DIFF_BUCKETS 5u
#define BLS_DIFF_CLASSES 8u
#define BLS_DIFF_REL_1_64 (1.0f / 64.0f)
#define BLS_DIFF_REL_1_16 (1.0f / 16.0f)
#define BLS_DIFF_REL_1_4 (1.0f / 4.0f)
#define BLS_DIFF_REL_FLOOR 1e-4f
#define BLS_DIFF_LINE_MAX 256u
#define BLS_DIFF_FIRST_FRAMES 8u
#define BLS_DIFF_FRAME_STEP 300u
#define BLS_DIFF_MAX_LINES 64u
#define BLS_DIFF_MAX_FAULT_LINES 32u
#define BLS_DIFF_MAX_DRAW_STATES 8u
/* The bank 3 word that the fault log records. */
#define BLS_DIFF_BANK3_WORD_OFF 0x49Cu

/* The switch's four results: off, compare the host program, the self-check, or an invalid text. */
typedef enum {
    BLS_DIFF_OFF = 0,
    BLS_DIFF_COMPARE = 1,
    BLS_DIFF_SELF = 2,
    BLS_DIFF_INVALID = 3
} BlsDiffMode;

/* The switch's value: NULL, "" and "0" are off, "1" compares and "self" is the self-check. Any other text is
   invalid. Reads no more than the terminator. */
static inline BlsDiffMode bls_diff_mode(const char* text) {
    if (text == NULL || text[0] == '\0' || (text[0] == '0' && text[1] == '\0')) return BLS_DIFF_OFF;
    if (text[0] == '1' && text[1] == '\0') return BLS_DIFF_COMPARE;
    if (text[0] == 's' && text[1] == 'e' && text[2] == 'l' && text[3] == 'f' && text[4] == '\0')
        return BLS_DIFF_SELF;
    return BLS_DIFF_INVALID;
}

/* 1 when the draw is measured: compare mode measures the selected host program on the first lit draw, self mode the game
   program twice on that draw. The second lit program is not measured: the frame's counters and line are per frame and
   name no hash. The interface and the variant key are the caller's facts. */
static inline int bls_diff_measures(int mode, int better_lighting, int debug_view, uint64_t hash, int fk_zero,
                                    int iface_ok) {
    if (mode == BLS_DIFF_COMPARE)
        return hash == BLS_LIT_HASH && bls_substitute(better_lighting, debug_view, hash, fk_zero, iface_ok);
    if (mode == BLS_DIFF_SELF) return better_lighting && hash == BLS_LIT_HASH && fk_zero && iface_ok;
    return 0;
}

/* The bucket of a pixel's largest channel difference, 0 for rel == 0 then the thresholds 1/64, 1/16 and 1/4, and 4
   above 1/4. diff is |host - game|. Both values that are not finite give 4 and set *nan. */
static inline uint32_t bls_diff_bucket(float diff, float host, float game, int* nan) {
    if (nan != NULL) *nan = 0;
    if (!isfinite(host) && !isfinite(game)) {
        if (nan != NULL) *nan = 1;
        return 4u;
    }
    const float high = host > game ? host : game;
    const float denom = high > BLS_DIFF_REL_FLOOR ? high : BLS_DIFF_REL_FLOOR;
    const float rel = diff / denom;
    if (rel == 0.0f) return 0u;
    if (rel <= BLS_DIFF_REL_1_64) return 1u;
    if (rel <= BLS_DIFF_REL_1_16) return 2u;
    if (rel <= BLS_DIFF_REL_1_4) return 3u;
    return 4u;
}

/* The class of a material id: the shading model of bits 6..7 times two, plus bit 5. */
static inline uint32_t bls_diff_class(uint32_t id) {
    return ((id >> 6) & 3u) * 2u + ((id >> 5) & 1u);
}

/* Writes the frame's line into out, at most cap bytes with its terminator. 0 and a terminated, truncated text when
   they do not fit, else the number of bytes written. */
static inline int bls_diff_format(char* out, size_t cap, uint64_t frame, int mode, uint64_t draws,
                                  const uint64_t hist[BLS_DIFF_BUCKETS], uint64_t nan, uint32_t max_abs_bits,
                                  const uint64_t cls[BLS_DIFF_CLASSES]) {
    if (out == NULL || cap == 0 || hist == NULL || cls == NULL) return 0;
    uint64_t px = 0;
    for (uint32_t i = 0; i < BLS_DIFF_BUCKETS; ++i) px += hist[i];
    float max_abs;
    memcpy(&max_abs, &max_abs_bits, sizeof max_abs);
    const int n = snprintf(out, cap,
                           "bls: diff frame=%llu mode=%s draws=%llu px=%llu h0=%llu h1=%llu h2=%llu h3=%llu h4=%llu "
                           "nan=%llu max_abs=%g cls=%llu %llu %llu %llu %llu %llu %llu %llu\n",
                           (unsigned long long)frame, mode == BLS_DIFF_SELF ? "self" : "1",
                           (unsigned long long)draws, (unsigned long long)px, (unsigned long long)hist[0],
                           (unsigned long long)hist[1], (unsigned long long)hist[2], (unsigned long long)hist[3],
                           (unsigned long long)hist[4], (unsigned long long)nan, (double)max_abs,
                           (unsigned long long)cls[0], (unsigned long long)cls[1], (unsigned long long)cls[2],
                           (unsigned long long)cls[3], (unsigned long long)cls[4], (unsigned long long)cls[5],
                           (unsigned long long)cls[6], (unsigned long long)cls[7]);
    if (n < 0 || (size_t)n >= cap) return 0;
    return n;
}

/* Writes the fault line into out, at most cap bytes with its terminator. 0 and a terminated, truncated text when it
   does not fit, else the number of bytes written. */
static inline int bls_diff_format_fault(char* out, size_t cap, uint64_t frame, uint32_t max_abs_bits, uint64_t nan,
                                        const uint64_t cls[BLS_DIFF_CLASSES]) {
    if (out == NULL || cap == 0 || cls == NULL) return 0;
    float max_abs;
    memcpy(&max_abs, &max_abs_bits, sizeof max_abs);
    const int n = snprintf(out, cap,
                           "bls: diff fault frame=%llu max_abs=%g nan=%llu cls=%llu %llu %llu %llu %llu %llu %llu "
                           "%llu\n",
                           (unsigned long long)frame, (double)max_abs, (unsigned long long)nan,
                           (unsigned long long)cls[0], (unsigned long long)cls[1], (unsigned long long)cls[2],
                           (unsigned long long)cls[3], (unsigned long long)cls[4], (unsigned long long)cls[5],
                           (unsigned long long)cls[6], (unsigned long long)cls[7]);
    if (n < 0 || (size_t)n >= cap) return 0;
    return n;
}

/* 1 when the frame is a fault: a pixel in bucket 3 or 4, or a NaN pixel was counted. */
static inline int bls_diff_is_fault(const uint64_t hist[BLS_DIFF_BUCKETS], uint64_t nan) {
    return hist[3] > 0 || hist[4] > 0 || nan > 0;
}

/* The fault line to write: a fault frame before the cap, the limit line once at it, else none. */
#define BLS_DIFF_FAULT_NONE 0
#define BLS_DIFF_FAULT_FRAME 1
#define BLS_DIFF_FAULT_LIMIT 2
static inline int bls_diff_fault_logs(uint32_t fault_lines) {
    if (fault_lines < BLS_DIFF_MAX_FAULT_LINES) return BLS_DIFF_FAULT_FRAME;
    if (fault_lines == BLS_DIFF_MAX_FAULT_LINES) return BLS_DIFF_FAULT_LIMIT;
    return BLS_DIFF_FAULT_NONE;
}

/* 1 when the frame's line is written: the first 8 measured frames, then each 300th after them, at most 64 lines. */
static inline int bls_diff_logs(uint64_t frame, uint32_t lines) {
    if (lines >= BLS_DIFF_MAX_LINES) return 0;
    if (frame >= 1 && frame <= BLS_DIFF_FIRST_FRAMES) return 1;
    if (frame > BLS_DIFF_FIRST_FRAMES && (frame - BLS_DIFF_FIRST_FRAMES) % BLS_DIFF_FRAME_STEP == 0) return 1;
    return 0;
}

/* SNX_BLS_DIAG2, the diagnostic log of the G-buffer material words, the lit draw's ambient words and image identities,
   and the sky and lit slot-3 banks: the seen triples, the lit set compare, the line formats and the caps. Pure C. */
#define BLS_DIAG2_MAX_MAT 256u
#define BLS_DIAG2_MAX_LIT 512u
#define BLS_DIAG2_MAX_S3 256u
#define BLS_DIAG2_LINE_MAX 320u
#define BLS_DIAG2_MAT_BANK_MIN 0x58u
#define BLS_DIAG2_MAT_W50_OFF 0x050u
#define BLS_DIAG2_MAT_W54_OFF 0x054u
#define BLS_DIAG2_LIT_WORD_COUNT 8u
#define BLS_DIAG2_LIT_WORD_FIRST 0x950u
#define BLS_DIAG2_LIT_WORD_LAST 0x3E0u
#define BLS_DIAG2_LIT_HAVE_IMG34 (1u << 8)
#define BLS_DIAG2_LIT_HAVE_IMG08 (1u << 9)

/* One unique material triple of a G-buffer draw. */
typedef struct {
    uint64_t fs;
    uint32_t w50;
    uint32_t w54;
} BlsDiag2Mat;

/* One lit draw's set: word[0..6] are bank 3 +0x950..+0x968, word[7] is +0x3E0; have has a bit for each word and for
   the two image identities. */
typedef struct {
    uint32_t word[BLS_DIAG2_LIT_WORD_COUNT];
    uint64_t img34;
    uint64_t img08;
    uint32_t have;
} BlsDiag2Lit;

/* The slot-3 banks of one frame's first sky draw and first lit draw. show_sky and show_lit print the value; 0 prints
   "-", which a missing draw does not use: its value is 0. */
typedef struct {
    uint64_t sky;
    uint64_t lit;
    int show_sky;
    int show_lit;
    int same;
} BlsDiag2S3;

/* The bank 3 offset of a lit word: 0..6 are +0x950..+0x968 and 7 is +0x3E0. */
static inline uint32_t bls_diag2_lit_off(uint32_t word) {
    return word < BLS_DIAG2_LIT_WORD_COUNT - 1u ? BLS_DIAG2_LIT_WORD_FIRST + 4u * word : BLS_DIAG2_LIT_WORD_LAST;
}

/* 1 when the triple is one of the count seen entries. A NULL pointer is not found. */
static inline int bls_diag2_mat_found(const BlsDiag2Mat* seen, uint32_t count, const BlsDiag2Mat* triple) {
    if (seen == NULL || triple == NULL) return 0;
    for (uint32_t i = 0; i < count; ++i)
        if (seen[i].fs == triple->fs && seen[i].w50 == triple->w50 && seen[i].w54 == triple->w54) return 1;
    return 0;
}

/* 1 when the two lit sets differ: a word, an image identity or which fields are readable. */
static inline int bls_diag2_lit_changed(const BlsDiag2Lit* before, const BlsDiag2Lit* after) {
    if (before == NULL || after == NULL) return 1;
    if (before->have != after->have || before->img34 != after->img34 || before->img08 != after->img08) return 1;
    for (uint32_t i = 0; i < BLS_DIAG2_LIT_WORD_COUNT; ++i)
        if (before->word[i] != after->word[i]) return 1;
    return 0;
}

/* The cap decision: a line before the limit, the one limit line at it, nothing after it. */
#define BLS_DIAG2_LOG_LINE 0
#define BLS_DIAG2_LOG_LIMIT 1
#define BLS_DIAG2_LOG_NONE 2
static inline int bls_diag2_cap(uint32_t count, uint32_t limit) {
    if (count < limit) return BLS_DIAG2_LOG_LINE;
    if (count == limit) return BLS_DIAG2_LOG_LIMIT;
    return BLS_DIAG2_LOG_NONE;
}

/* The cap of each line kind. */
static inline int bls_diag2_mat_cap(uint32_t seen) { return bls_diag2_cap(seen, BLS_DIAG2_MAX_MAT); }
static inline int bls_diag2_lit_cap(uint32_t lines) { return bls_diag2_cap(lines, BLS_DIAG2_MAX_LIT); }
static inline int bls_diag2_s3_cap(uint32_t lines) { return bls_diag2_cap(lines, BLS_DIAG2_MAX_S3); }

/* Writes value as 8 hex digits, or "-" when it is not readable. */
static inline void bls_diag2_hex8(char out[9], uint32_t value, int have) {
    if (out == NULL) return;
    if (have) {
        snprintf(out, 9, "%08x", value);
    } else {
        out[0] = '-';
        out[1] = '\0';
    }
}

/* Writes value as 16 hex digits, or "-" when it is not readable. */
static inline void bls_diag2_hex16(char out[17], uint64_t value, int have) {
    if (out == NULL) return;
    if (have) {
        snprintf(out, 17, "%016llx", (unsigned long long)value);
    } else {
        out[0] = '-';
        out[1] = '\0';
    }
}

/* Writes the material line into out, at most cap bytes with its terminator. 0 and a terminated text when it does not
   fit, else the number of bytes written. have has bit 0 for word 0x050 and bit 1 for word 0x054. */
static inline int bls_diag2_format_mat(char* out, size_t cap, uint64_t frame, const BlsDiag2Mat* triple,
                                       uint32_t have) {
    if (out == NULL || cap == 0 || triple == NULL) return 0;
    char w50[9];
    char w54[9];
    bls_diag2_hex8(w50, triple->w50, (have & 1u) != 0u);
    bls_diag2_hex8(w54, triple->w54, (have & 2u) != 0u);
    const int n = snprintf(out, cap, "bls: diag2 mat frame=%llu fs=%016llx w50=%s w54=%s\n",
                           (unsigned long long)frame, (unsigned long long)triple->fs, w50, w54);
    if (n < 0 || (size_t)n >= cap) return 0;
    return n;
}

/* Writes the lit line into out, at most cap bytes with its terminator. 0 and a terminated text when it does not fit,
   else the number of bytes written. */
static inline int bls_diag2_format_lit(char* out, size_t cap, uint64_t frame, const BlsDiag2Lit* lit) {
    if (out == NULL || cap == 0 || lit == NULL) return 0;
    char word[BLS_DIAG2_LIT_WORD_COUNT][9];
    for (uint32_t i = 0; i < BLS_DIAG2_LIT_WORD_COUNT; ++i)
        bls_diag2_hex8(word[i], lit->word[i], (lit->have & (1u << i)) != 0u);
    char img34[17];
    char img08[17];
    bls_diag2_hex16(img34, lit->img34, (lit->have & BLS_DIAG2_LIT_HAVE_IMG34) != 0u);
    bls_diag2_hex16(img08, lit->img08, (lit->have & BLS_DIAG2_LIT_HAVE_IMG08) != 0u);
    const int n = snprintf(out, cap,
                           "bls: diag2 lit frame=%llu w950=%s w954=%s w958=%s w95c=%s w960=%s w964=%s w968=%s "
                           "w3e0=%s img34=%s img08=%s\n",
                           (unsigned long long)frame, word[0], word[1], word[2], word[3], word[4], word[5], word[6],
                           word[7], img34, img08);
    if (n < 0 || (size_t)n >= cap) return 0;
    return n;
}

/* Writes the slot-3 line into out, at most cap bytes with its terminator. 0 and a terminated text when it does not
   fit, else the number of bytes written. */
static inline int bls_diag2_format_s3(char* out, size_t cap, uint64_t frame, const BlsDiag2S3* pair) {
    if (out == NULL || cap == 0 || pair == NULL) return 0;
    char sky[17];
    char lit[17];
    bls_diag2_hex16(sky, pair->sky, pair->show_sky);
    bls_diag2_hex16(lit, pair->lit, pair->show_lit);
    const int n = snprintf(out, cap, "bls: diag2 s3 frame=%llu sky=%s lit=%s same=%d\n",
                           (unsigned long long)frame, sky, lit, pair->same ? 1 : 0);
    if (n < 0 || (size_t)n >= cap) return 0;
    return n;
}

/* SNX_BLS_DIAG3, the compare of the bank-3 words that the sky draw and the lit draw see: the word count, the compare,
   the line tuple, the cap and the two line formats. Pure C. */
#define BLS_DIAG3_FIRST 0x4A0u
#define BLS_DIAG3_LAST 0x614u
#define BLS_DIAG3_WORDS ((BLS_DIAG3_LAST - BLS_DIAG3_FIRST) / 4u + 1u)
#define BLS_DIAG3_LINE_MAX 256u
#define BLS_DIAG3_MAX_LINES 512u
#define BLS_DIAG3_MISSING_NONE 0
#define BLS_DIAG3_MISSING_SKY 1
#define BLS_DIAG3_MISSING_LIT 2
_Static_assert(BLS_DIAG3_WORDS == 94u, "the diag3 range is 94 words");

/* A readable mask of BLS_DIAG3_WORDS bits: bit i is word BLS_DIAG3_FIRST + 4 * i. */
typedef struct {
    uint64_t lo;
    uint64_t hi;
} BlsDiag3Mask;

/* The count of 4-byte words from first to last inclusive, 0 when last is below first. */
static inline uint32_t bls_diag3_word_count(uint32_t first, uint32_t last) {
    if (last < first) return 0;
    return (last - first) / 4u + 1u;
}

/* 1 when the mask marks the word readable. */
static inline int bls_diag3_mask_test(const BlsDiag3Mask* mask, uint32_t word) {
    if (mask == NULL || word >= BLS_DIAG3_WORDS) return 0;
    return word < 64u ? (int)((mask->lo >> word) & 1u) : (int)((mask->hi >> (word - 64u)) & 1u);
}

/* Marks the word readable. */
static inline void bls_diag3_mask_set(BlsDiag3Mask* mask, uint32_t word) {
    if (mask == NULL || word >= BLS_DIAG3_WORDS) return;
    if (word < 64u) mask->lo |= UINT64_C(1) << word;
    else mask->hi |= UINT64_C(1) << (word - 64u);
}

/* The compare of two word arrays under their readable masks: the count readable in both, the count that differ, and the
   byte offset of the first difference (-1 for none). */
typedef struct {
    uint32_t nread;
    uint32_t ndiff;
    int32_t off0;
} BlsDiag3Compare;

static inline void bls_diag3_compare(const uint32_t* sky, const uint32_t* lit, const BlsDiag3Mask* sky_read,
                                     const BlsDiag3Mask* lit_read, BlsDiag3Compare* out) {
    if (out == NULL) return;
    out->nread = 0;
    out->ndiff = 0;
    out->off0 = -1;
    if (sky == NULL || lit == NULL || sky_read == NULL || lit_read == NULL) return;
    for (uint32_t i = 0; i < BLS_DIAG3_WORDS; ++i) {
        if (!bls_diag3_mask_test(sky_read, i) || !bls_diag3_mask_test(lit_read, i)) continue;
        out->nread++;
        if (sky[i] != lit[i]) {
            if (out->ndiff == 0) out->off0 = (int32_t)(BLS_DIAG3_FIRST + 4u * i);
            out->ndiff++;
        }
    }
}

/* One frame's result: the compare, the missing draw, and the four bank-3 colour words +0x590..+0x59C of each draw. A set
   bit in sky_have or lit_have marks a readable colour word. */
typedef struct {
    uint32_t nread;
    uint32_t ndiff;
    int32_t off0;
    int missing;
    uint32_t sky[4];
    uint32_t lit[4];
    uint8_t sky_have;
    uint8_t lit_have;
} BlsDiag3Line;

/* 1 when the two line tuples differ: the compare result, the missing draw or a colour word with its readability. */
static inline int bls_diag3_line_changed(const BlsDiag3Line* before, const BlsDiag3Line* after) {
    if (before == NULL || after == NULL) return 1;
    if (before->ndiff != after->ndiff || before->off0 != after->off0 || before->missing != after->missing) return 1;
    if (before->sky_have != after->sky_have || before->lit_have != after->lit_have) return 1;
    for (uint32_t i = 0; i < 4; ++i)
        if (before->sky[i] != after->sky[i] || before->lit[i] != after->lit[i]) return 1;
    return 0;
}

/* The diag3 cap decision, with the diag2 log constants. */
static inline int bls_diag3_cap(uint32_t lines) { return bls_diag2_cap(lines, BLS_DIAG3_MAX_LINES); }

/* Writes the compare line into out, at most cap bytes with its terminator. 0 and a terminated text when it does not
   fit, else the number of bytes written. */
static inline int bls_diag3_format_line(char* out, size_t cap, uint64_t frame, const BlsDiag3Line* line) {
    if (out == NULL || cap == 0 || line == NULL) return 0;
    char off[4];
    if (line->off0 >= 0) {
        snprintf(off, sizeof off, "%03x", (unsigned)line->off0);
    } else {
        off[0] = '-';
        off[1] = '\0';
    }
    char word[8][9];
    for (uint32_t i = 0; i < 4; ++i) {
        bls_diag2_hex8(word[i], line->sky[i], (line->sky_have & (1u << i)) != 0u);
        bls_diag2_hex8(word[4 + i], line->lit[i], (line->lit_have & (1u << i)) != 0u);
    }
    const int n = snprintf(out, cap,
                           "bls: diag3 frame=%llu nread=%u ndiff=%u off0=%s s590=%s s594=%s s598=%s s59c=%s "
                           "l590=%s l594=%s l598=%s l59c=%s\n",
                           (unsigned long long)frame, line->nread, line->ndiff, off, word[0], word[1], word[2],
                           word[3], word[4], word[5], word[6], word[7]);
    if (n < 0 || (size_t)n >= cap) return 0;
    return n;
}

/* Writes the missing line into out, at most cap bytes with its terminator. 0 and a terminated text when it does not
   fit, else the number of bytes written. */
static inline int bls_diag3_format_missing(char* out, size_t cap, uint64_t frame, int missing) {
    if (out == NULL || cap == 0) return 0;
    const char* which = missing == BLS_DIAG3_MISSING_SKY ? "sky" : "lit";
    const int n = snprintf(out, cap, "bls: diag3 frame=%llu missing=%s\n", (unsigned long long)frame, which);
    if (n < 0 || (size_t)n >= cap) return 0;
    return n;
}

/* SNX_BLS_DIAG4, the terrain mask view and the 0x2E clear log: the model byte test, the bank-3 readable size and the
   changed-line test of the clear. Pure C. */
#define BLS_TERRAIN_MODEL_BYTE 66
#define BLS_TERRAIN_BYTE_SCALE 255.0f
#define BLS_TERRAIN_BYTE_ROUND 0.5f
#define BLS_DIAG4_SKY_END 0x5A0u
#define BLS_DIAG4_CLEAR_WORDS 4u

/* 1 when the alpha byte of a material colour is the terrain model byte (66). */
static inline int bls_terrain_model(float alpha) {
    return (int)floorf(alpha * BLS_TERRAIN_BYTE_SCALE + BLS_TERRAIN_BYTE_ROUND) == BLS_TERRAIN_MODEL_BYTE;
}

/* 1 when bank 3 is at least large enough to read the sky words 0x590..0x59C. */
static inline int bls_terrain_bank3_readable(uint32_t size) { return size >= BLS_DIAG4_SKY_END; }

/* One clear log line's target and colour words. */
typedef struct {
    uint64_t target;
    uint32_t value[BLS_DIAG4_CLEAR_WORDS];
} BlsDiag4Clear;

/* 1 when the line differs from the last logged one: the target or a colour word. */
static inline int bls_diag4_clear_changed(const BlsDiag4Clear* before, const BlsDiag4Clear* after) {
    if (before == NULL || after == NULL) return 1;
    if (before->target != after->target) return 1;
    for (uint32_t i = 0; i < BLS_DIAG4_CLEAR_WORDS; ++i)
        if (before->value[i] != after->value[i]) return 1;
    return 0;
}

/* Unit B, the terrain shine: the setting's range and default, the roughness floor of a terrain pixel, and the three
   rules of shaders/bls_lit.frag (it uses the same formulas). Pure C. */
#define BLS_TERRAIN_SHINE_MIN 0.0f
#define BLS_TERRAIN_SHINE_MAX 1.0f
#define BLS_TERRAIN_SHINE_DEFAULT 0.5f
#define BLS_TERRAIN_ROUGH_MIN 0.6f

/* The terrain shine setting held to 0..1; a NaN gives the default. */
static inline float bls_terrain_shine_clamp(float value) {
    if (isnan(value)) return BLS_TERRAIN_SHINE_DEFAULT;
    if (value < BLS_TERRAIN_SHINE_MIN) return BLS_TERRAIN_SHINE_MIN;
    if (value > BLS_TERRAIN_SHINE_MAX) return BLS_TERRAIN_SHINE_MAX;
    return value;
}

/* m = mix(1, shine, terrain): the shine on a terrain pixel, 1 on every other pixel. */
static inline float bls_terrain_factor(float shine, int terrain) { return terrain ? shine : 1.0f; }

/* The roughness with the terrain floor: the floor when m is 0, r when m is 1, the mix between. m = 1 returns r
   unchanged, so shine 1 gives the same arithmetic as before. */
static inline float bls_terrain_roughness(float r, float m) {
    const float floor_ = r > BLS_TERRAIN_ROUGH_MIN ? r : BLS_TERRAIN_ROUGH_MIN;
    return floor_ * (1.0f - m) + r * m;
}

/* Unit C, the sky ambient: the setting's range and default, the Rec. 709 luma floor, and the rules of
   shaders/bls_lit.frag (it uses the same formulas). Pure C. */
#define BLS_SKY_AMBIENT_MIN 0.0f
#define BLS_SKY_AMBIENT_MAX 1.0f
#define BLS_SKY_AMBIENT_DEFAULT 0.5f
#define BLS_TINT_LUMA_MIN 1e-4f

/* The sky ambient setting held to 0..1; a NaN gives the default. */
static inline float bls_sky_ambient_clamp(float value) {
    if (isnan(value)) return BLS_SKY_AMBIENT_DEFAULT;
    if (value < BLS_SKY_AMBIENT_MIN) return BLS_SKY_AMBIENT_MIN;
    if (value > BLS_SKY_AMBIENT_MAX) return BLS_SKY_AMBIENT_MAX;
    return value;
}

/* The AO target setting held to Indirect only (0) or As before (1): a value at or below Indirect gives Indirect
   only, and a value at or above As before gives As before. */
static inline int bls_ao_target_clamp(int value) {
    if (value <= BLS_AO_TARGET_INDIRECT) return BLS_AO_TARGET_INDIRECT;
    if (value >= BLS_AO_TARGET_AS_BEFORE) return BLS_AO_TARGET_AS_BEFORE;
    return value;
}

/* The Rec. 709 luma of a colour: the three floats at c[0], c[1] and c[2]. */
static inline float bls_luma(const float c[3]) {
    return c[0] * 0.2126f + c[1] * 0.7152f + c[2] * 0.0722f;
}

/* The hue of a colour: c / luma(c), or white when the luma is below BLS_TINT_LUMA_MIN or NaN (so the divisor is not
   zero). in and out may be the same array. */
static inline void bls_tint(const float in[3], float out[3]) {
    const float l = bls_luma(in);
    if (!(l >= BLS_TINT_LUMA_MIN)) {
        out[0] = out[1] = out[2] = 1.0f;
        return;
    }
    out[0] = in[0] / l;
    out[1] = in[1] / l;
    out[2] = in[2] / l;
}

/* t = clamp(0.5 * up + 0.5, 0, 1): the sky weight of a surface whose normal faces up by this component. */
static inline float bls_hemi_weight(float up) {
    const float t = 0.5f * up + 0.5f;
    if (t < 0.0f) return 0.0f;
    if (t > 1.0f) return 1.0f;
    return t;
}

/* One channel of mix(1, hemi, s): 1 at s 0, hemi at s 1, the mix between. */
static inline float bls_sky_ambient_factor(float s, float hemi) { return fmaf(hemi - 1.0f, s, 1.0f); }

/* Unit E, the contact shadows: the setting's range and default, the trial constants, and the rules of
   shaders/bls_lit.frag (it uses the same formulas). Pure C. The constants are start values for the trial. */
#define BLS_CONTACT_SHADOWS_MIN 0.0f
#define BLS_CONTACT_SHADOWS_MAX 1.0f
#define BLS_CONTACT_SHADOWS_DEFAULT 1.0f
#define BLS_CONTACT_STEPS_MIN 4
#define BLS_CONTACT_STEPS_MAX 64
#define BLS_CONTACT_REFINE 5
#define BLS_CONTACT_LENGTH 0.5f
#define BLS_CONTACT_THICKNESS 0.1f
#define BLS_CONTACT_BIAS 0.002f
#define BLS_CONTACT_FADE_START 30.0f
#define BLS_CONTACT_FADE_END 60.0f
/* Below this sun factor the contact shadow can change the sun by 1 % at most, and the cascade value does not reach 0. */
#define BLS_CONTACT_MIN_SUN 0.01f

/* 1 when the sun factor shadow is above BLS_CONTACT_MIN_SUN (a NaN gives 0), so the march can run. */
static inline int bls_contact_lit(float shadow) { return shadow > BLS_CONTACT_MIN_SUN; }

/* The contact shadows setting held to 0..1; a NaN gives the default 1. */
static inline float bls_contact_clamp(float value) {
    if (isnan(value)) return BLS_CONTACT_SHADOWS_DEFAULT;
    if (value < BLS_CONTACT_SHADOWS_MIN) return BLS_CONTACT_SHADOWS_MIN;
    if (value > BLS_CONTACT_SHADOWS_MAX) return BLS_CONTACT_SHADOWS_MAX;
    return value;
}

/* Distance fade of the contact shadows: 1 up to the start, 0 from the end, linear between. */
static inline float bls_contact_fade(float view_depth) {
    if (!(view_depth > BLS_CONTACT_FADE_START)) return 1.0f;
    if (view_depth >= BLS_CONTACT_FADE_END) return 0.0f;
    return (BLS_CONTACT_FADE_END - view_depth) / (BLS_CONTACT_FADE_END - BLS_CONTACT_FADE_START);
}

/* The step count from the screen length of the ray in fragment pixels: ceil(pixels) held to
   BLS_CONTACT_STEPS_MIN..BLS_CONTACT_STEPS_MAX; a value not > 0, a NaN or an infinite value gives the minimum. */
static inline int bls_contact_steps(float pixels) {
    if (!(pixels > 0.0f) || isinf(pixels)) return BLS_CONTACT_STEPS_MIN;
    const float steps = ceilf(pixels);
    if (steps < (float)BLS_CONTACT_STEPS_MIN) return BLS_CONTACT_STEPS_MIN;
    if (steps > (float)BLS_CONTACT_STEPS_MAX) return BLS_CONTACT_STEPS_MAX;
    return (int)steps;
}

/* The weight of a surface depth scene_w for a ray depth ray_w, 0..1: 0 when the scene depth is not > 0 or delta =
   ray_w - scene_w is not > BLS_CONTACT_BIAS * ray_w; 1 up to half BLS_CONTACT_THICKNESS; then linear to 0 at
   BLS_CONTACT_THICKNESS. */
static inline float bls_contact_weight(float ray_w, float scene_w) {
    if (!(scene_w > 0.0f)) return 0.0f;
    const float delta = ray_w - scene_w;
    if (!(delta > BLS_CONTACT_BIAS * ray_w)) return 0.0f;
    const float half = 0.5f * BLS_CONTACT_THICKNESS;
    if (delta <= half) return 1.0f;
    if (delta >= BLS_CONTACT_THICKNESS) return 0.0f;
    return (BLS_CONTACT_THICKNESS - delta) / (BLS_CONTACT_THICKNESS - half);
}

/* The contact shadow amount of a weight at t: weight * (1 - t * t). */
static inline float bls_contact_amount(float weight, float t) { return weight * (1.0f - t * t); }

/* Visibility: 1 - strength * fade * amount, and 1 when the strength or the amount is not > 0. */
static inline float bls_contact_visibility(float strength, float fade, float amount) {
    if (!(strength > 0.0f) || !(amount > 0.0f)) return 1.0f;
    return 1.0f - strength * fade * amount;
}

/* Step parameter t = (i + 1) / steps, so the last sample is t = 1. */
static inline float bls_contact_step(int i, int steps) {
    return (float)(i + 1) / (float)steps;
}

/* The weight of one march sample at t, for the bisection. */
typedef float (*BlsContactWeight)(const void *context, float t);

/* The entry t of an occluder between lower_t (weight 0) and upper_t (weight > 0): BLS_CONTACT_REFINE bisection
   steps; a middle sample with weight > 0 moves the upper end, else the lower end. Returns the upper end. */
static inline float bls_contact_refine(BlsContactWeight weight, const void *context, float lower_t, float upper_t) {
    for (int i = 0; i < BLS_CONTACT_REFINE; ++i) {
        const float middle = 0.5f * (lower_t + upper_t);
        if (weight(context, middle) > 0.0f) upper_t = middle;
        else lower_t = middle;
    }
    return upper_t;
}

/* Project a world point with bank 4's row-vector view-projection: clip.x is x*[0x00] + y*[0x10] +
   z*[0x20] + [0x30], and the same for y, z and w from 0x04, 0x08 and 0x0C. */
static inline void bls_contact_project(const float m[16], const float p[3], float clip[4]) {
    clip[0] = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
    clip[1] = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
    clip[2] = p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14];
    clip[3] = p[0] * m[3] + p[1] * m[7] + p[2] * m[11] + m[15];
}

/* View depth of a stored depth at NDC: 1 / (m_cc * ndc_x + m_dc * ndc_y + m_ec * d + m_fc), or 0 when the divisor
   is not > 0. */
static inline float bls_contact_scene_depth(float ndc_x, float ndc_y, float d, float m_cc, float m_dc, float m_ec,
                                             float m_fc) {
    const float denom = m_cc * ndc_x + m_dc * ndc_y + m_ec * d + m_fc;
    if (!(denom > 0.0f)) return 0.0f;
    return 1.0f / denom;
}

/* Debug view, the shadow that the game has without the contact shadows: clamp(1 - shadow_f, 0, 1). */
static inline float bls_contact_game(float shadow_f) {
    const float value = 1.0f - shadow_f;
    if (!(value > 0.0f)) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

/* Debug view, the shadow that the contact shadows add: clamp(shadow_f - shadow_direct, 0, 1). */
static inline float bls_contact_added(float shadow_f, float shadow_direct) {
    const float value = shadow_f - shadow_direct;
    if (!(value > 0.0f)) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

/* Unit F, the foliage light folded into the first lit program: the material ids, the class weights, the setting range
   and the back-light formula of shaders/bls_lit.frag and foliage_math.h. Pure C. */
#define BLS_FOLIAGE_ID_LEAF_A 13u
#define BLS_FOLIAGE_ID_LEAF_B 17u
#define BLS_FOLIAGE_ID_LEAF_C 18u
#define BLS_FOLIAGE_ID_GRASS_A 15u
#define BLS_FOLIAGE_ID_GRASS_B 19u
#define BLS_FOLIAGE_ID_BITS 63u
#define BLS_FOLIAGE_DISTORTION 0.2f
#define BLS_FOLIAGE_POWER 6.0f
#define BLS_FOLIAGE_TRANSMISSION 0.5f
#define BLS_FOLIAGE_LEAF_WEIGHT 1.0f
#define BLS_FOLIAGE_GRASS_WEIGHT 0.7f
#define BLS_FOLIAGE_EPSILON 1e-9f
#define BLS_FOLIAGE_DEBUG_SCALE 4.0f
#define BLS_FOLIAGE_STRENGTH_MIN 0.0f
#define BLS_FOLIAGE_STRENGTH_MAX 2.0f
#define BLS_FOLIAGE_STRENGTH_DEFAULT 0.80f

/* 1 for a leaf id: 13, 17 and 18. */
static inline int bls_foliage_is_leaf(uint32_t id) {
    return id == BLS_FOLIAGE_ID_LEAF_A || id == BLS_FOLIAGE_ID_LEAF_B || id == BLS_FOLIAGE_ID_LEAF_C;
}

/* 1 for a grass id: 15 and 19. */
static inline int bls_foliage_is_grass(uint32_t id) {
    return id == BLS_FOLIAGE_ID_GRASS_A || id == BLS_FOLIAGE_ID_GRASS_B;
}

/* The class weight of an id: the leaf weight, the grass weight, or 0 for any other id. */
static inline float bls_foliage_weight(uint32_t id) {
    if (bls_foliage_is_leaf(id)) return BLS_FOLIAGE_LEAF_WEIGHT;
    if (bls_foliage_is_grass(id)) return BLS_FOLIAGE_GRASS_WEIGHT;
    return 0.0f;
}

/* The foliage light strength held to 0..2; a NaN gives the default 0.80. */
static inline float bls_foliage_strength_clamp(float value) {
    if (isnan(value)) return BLS_FOLIAGE_STRENGTH_DEFAULT;
    if (value < BLS_FOLIAGE_STRENGTH_MIN) return BLS_FOLIAGE_STRENGTH_MIN;
    if (value > BLS_FOLIAGE_STRENGTH_MAX) return BLS_FOLIAGE_STRENGTH_MAX;
    return value;
}

/* The back light of an id from unit normal N, unit view V and unit light direction T: the view lobe plus the
   transmission weight times the transmission. A NULL pointer or a zero half vector gives 0. */
static inline float bls_foliage_back(const float N[3], const float V[3], const float T[3], uint32_t id) {
    if (N == NULL || V == NULL || T == NULL) return 0.0f;
    float nf[3] = {N[0], N[1], N[2]};
    if (bls_foliage_is_leaf(id) && N[0] * V[0] + N[1] * V[1] + N[2] * V[2] < 0.0f) {
        nf[0] = -nf[0];
        nf[1] = -nf[1];
        nf[2] = -nf[2];
    }
    const float half[3] = {-T[0] + nf[0] * BLS_FOLIAGE_DISTORTION, -T[1] + nf[1] * BLS_FOLIAGE_DISTORTION,
                           -T[2] + nf[2] * BLS_FOLIAGE_DISTORTION};
    const float half_len = sqrtf(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
    if (!(half_len > BLS_FOLIAGE_EPSILON)) return 0.0f;
    const float h[3] = {half[0] / half_len, half[1] / half_len, half[2] / half_len};
    float facing = -(V[0] * h[0] + V[1] * h[1] + V[2] * h[2]);
    if (facing < 0.0f) facing = 0.0f;
    if (facing > 1.0f) facing = 1.0f;
    float transmission = nf[0] * T[0] + nf[1] * T[1] + nf[2] * T[2];
    if (transmission < 0.0f) transmission = 0.0f;
    if (transmission > 1.0f) transmission = 1.0f;
    return powf(facing, BLS_FOLIAGE_POWER) + BLS_FOLIAGE_TRANSMISSION * transmission;
}

/* The second lit variant's foliage debug grey for a view: view 1 the class mask, view 2 the clamped back light of a
   foliage pixel, and views 3 and 4 black (0) because the variant has no sun shadow mask slot 0xC. */
static inline float bls_foliage_debug_grey_second(uint32_t fmode, uint32_t id, float back) {
    if (fmode == 1u) {
        if (bls_foliage_is_leaf(id)) return 1.0f;
        if (bls_foliage_is_grass(id)) return 0.5f;
        return 0.0f;
    }
    if (!bls_foliage_is_leaf(id) && !bls_foliage_is_grass(id)) return 0.0f;
    if (fmode == 2u) {
        if (!(back > 0.0f)) return 0.0f;
        if (back > 1.0f) return 1.0f;
        return back;
    }
    return 0.0f;
}

#endif
