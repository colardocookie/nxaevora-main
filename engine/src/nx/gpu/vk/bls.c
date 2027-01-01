/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Better Lighting System's program substitution: the game's lit fragment program is drawn as a host program (a
   debug view, or the lit program when the debug view is Off), with the same ShaderInfo, textures, banks, render scale
   and push constants. The substitution copies the game program's interface, keeps sh.fs0 so the other hooks still see
   the game's program, and adds nothing to guest memory. The host modules live for the process: the g_pcache key holds
   the handle. The rules are in bls_math.h. */
#include <stdlib.h>
#include <string.h>

#include "nx/gpu/vk/bls.h"
#include "nx/gpu/vk/bls_fast_4k.h"
#include "nx/gpu/vk/bls_math.h"
#include "nx/gpu/vk/vfog_math.h"
#include "nx/gpu/vk/vk.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"

/* One debug view's host program: the module and the VkSh the renderer draws it by. made is set on the first try, so a
   failed make is not retried. */
typedef struct {
    VkShaderModule mod;
    VkSh sh;
    int made;
    int failed;
} BlsView;

static BlsView g_bls_views[BLS_VIEW_TERRAIN + 1];
/* The lit program's host object, made once like a view's. */
static BlsView g_bls_lit;
/* The second lit program's host object (fddd1ce88da11da0), made once like a view's. */
static BlsView g_bls_lit_second;
/* Set by a refused interface or a failed make: the session draws the game program. */
static int g_bls_off;
/* Set by a failed SNX_BLS_DIFF stage: the diagnostic runs no more this run. */
static int g_bls_diff_off;
/* The game program object whose interface was compared last, and the result for it. */
static const VkSh* g_bls_checked;
static int g_bls_checked_ok;
/* The same for the second lit program, with its own table. */
static const VkSh* g_bls_checked_second;
static int g_bls_checked_second_ok;

/* The generated SPIR-V of a view's fragment program, NULL for none. */
static const u32* bls_view_spv(int view) {
    switch (view) {
        case BLS_VIEW_MATERIAL: return bls_debug_material_spv;
        case BLS_VIEW_NORMAL: return bls_debug_normal_spv;
        case BLS_VIEW_ROUGHNESS: return bls_debug_roughness_spv;
        case BLS_VIEW_METALNESS: return bls_debug_metalness_spv;
        case BLS_VIEW_OCCLUSION: return bls_debug_occlusion_spv;
        case BLS_VIEW_SHADOW: return bls_debug_shadow_spv;
        case BLS_VIEW_TERRAIN: return bls_debug_terrain_spv;
        default: return NULL;
    }
}

/* The size, in bytes, of a view's generated SPIR-V; 0 for none. */
static u64 bls_view_spv_size(int view) {
    switch (view) {
        case BLS_VIEW_MATERIAL: return bls_debug_material_spv_size;
        case BLS_VIEW_NORMAL: return bls_debug_normal_spv_size;
        case BLS_VIEW_ROUGHNESS: return bls_debug_roughness_spv_size;
        case BLS_VIEW_METALNESS: return bls_debug_metalness_spv_size;
        case BLS_VIEW_OCCLUSION: return bls_debug_occlusion_spv_size;
        case BLS_VIEW_SHADOW: return bls_debug_shadow_spv_size;
        case BLS_VIEW_TERRAIN: return bls_debug_terrain_spv_size;
        default: return 0;
    }
}

int vk_bls_on(void) { return __atomic_load_n(&g_settings.better_lighting, __ATOMIC_RELAXED) != 0; }

int vk_bls_debug_view(void) {
    if (!vk_bls_on()) return BLS_VIEW_OFF; /* the sub-option needs the main one, as volumetric_light needs fog */
    return bls_debug_view(__atomic_load_n(&g_settings.bls_debug_view, __ATOMIC_RELAXED));
}

int vk_bls_contact_view(void) { return vk_bls_debug_view() == BLS_VIEW_CONTACT; }

float vk_bls_terrain_shine(void) {
    float value;
    __atomic_load((const float*)&g_settings.terrain_shine, &value, __ATOMIC_RELAXED);
    return bls_terrain_shine_clamp(value);
}

float vk_bls_sky_ambient(void) {
    float value;
    __atomic_load((const float*)&g_settings.sky_ambient, &value, __ATOMIC_RELAXED);
    return bls_sky_ambient_clamp(value);
}

float vk_bls_contact_shadows(void) {
    float value;
    __atomic_load((const float*)&g_settings.contact_shadows, &value, __ATOMIC_RELAXED);
    return bls_contact_clamp(value);
}

int vk_bls_session_off(void) { return g_bls_off; }

int vk_bls_lit_program(const VkSh* s) {
    return s != NULL && (s == &g_bls_lit.sh || s == &g_bls_lit_second.sh);
}

int vk_bls_first_lit_program(const VkSh* s) { return s != NULL && s == &g_bls_lit.sh; }

int vk_bls_is_lit_mod(VkShaderModule mod) {
    if (mod == VK_NULL_HANDLE) return 0;
    const VkShaderModule m0 = __atomic_load_n(&g_bls_lit.mod, __ATOMIC_ACQUIRE);
    const VkShaderModule m1 = __atomic_load_n(&g_bls_lit_second.mod, __ATOMIC_ACQUIRE);
    return mod == m0 || mod == m1;
}

static int g_bls_fast_4k = -1; /* -1 unread, 0..3 parsed bitmask */

uint32_t vk_bls_fast_4k_flags(void) {
    const int cur = __atomic_load_n(&g_bls_fast_4k, __ATOMIC_ACQUIRE);
    if (cur >= 0) return (uint32_t)cur;
    const char* text = getenv("SNX_ARCEUS_BLS_FAST_4K");
    int bad = 0;
    const int parsed = (int)bls_fast_4k_parse(text, &bad);
    int expected = -1;
    if (__atomic_compare_exchange_n(&g_bls_fast_4k, &expected, parsed, 0, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
        if (bad)
            LOG("bls: fast 4k off: switch: SNX_ARCEUS_BLS_FAST_4K=%s is not 0..3\n", text ? text : "");
        else if (parsed)
            LOG("bls: fast 4k on: flags=%d\n", parsed);
        return (uint32_t)parsed;
    }
    return (uint32_t)expected;
}

int vk_bls_ao_target(void) {
    return bls_ao_target_clamp(__atomic_load_n(&g_settings.bls_ao_target, __ATOMIC_RELAXED));
}

/* 1 when the game program's interface is the table's. Compared once for each program object; a difference refuses the
   substitution for the session and writes one line with the first one. */
static int bls_iface(const VkSh* game) {
    if (g_bls_checked == game) return g_bls_checked_ok;
    uint32_t handle[BLS_SLOT_COUNT];
    uint8_t type[BLS_SLOT_COUNT];
    uint8_t array[BLS_SLOT_COUNT];
    for (int i = 0; i < BLS_SLOT_COUNT; ++i) {
        const int have = i < game->si.ntex;
        handle[i] = have ? game->si.tex[i].cbuf_off : 0u;
        type[i] = have ? game->si.tex[i].type : 0u;
        array[i] = have ? game->si.tex[i].array : 0u;
    }
    const int diff = bls_iface_diff(handle, type, array, game->si.cbuf_mask);
    g_bls_checked = game;
    g_bls_checked_ok = diff == BLS_IFACE_OK;
    if (!g_bls_checked_ok) {
        g_bls_off = 1;
        if (diff == BLS_IFACE_BANKS)
            LOG("bls: lit program %llx refuses the interface: constant bank mask %x, the table has %x\n",
                (unsigned long long)game->hash, game->si.cbuf_mask, bls_bank_mask());
        else
            LOG("bls: lit program %llx refuses the interface: slot %d is handle %x type %u array %u, the table has %x "
                "type %u array 0\n",
                (unsigned long long)game->hash, diff, handle[diff], (unsigned)type[diff], (unsigned)array[diff],
                bls_slot_handle(diff), (unsigned)bls_slot_type(diff));
    }
    return g_bls_checked_ok;
}

/* 1 when the second lit program's interface is its own table's. Compared once for each program object; a difference
   logs one line with the first one and the second draw keeps the game program. It does not refuse the first program. */
static int bls_iface_second(const VkSh* game) {
    if (g_bls_checked_second == game) return g_bls_checked_second_ok;
    uint32_t handle[BLS_SLOT_COUNT_SECOND];
    uint8_t type[BLS_SLOT_COUNT_SECOND];
    uint8_t array[BLS_SLOT_COUNT_SECOND];
    for (int i = 0; i < BLS_SLOT_COUNT_SECOND; ++i) {
        const int have = i < game->si.ntex;
        handle[i] = have ? game->si.tex[i].cbuf_off : 0u;
        type[i] = have ? game->si.tex[i].type : 0u;
        array[i] = have ? game->si.tex[i].array : 0u;
    }
    const int diff = bls_iface_diff_second(handle, type, array, game->si.cbuf_mask, game->si.cbuf_max[1]);
    g_bls_checked_second = game;
    g_bls_checked_second_ok = diff == BLS_IFACE_OK;
    if (!g_bls_checked_second_ok) {
        if (diff == BLS_IFACE_BANKS)
            LOG("bls: second lit program %llx refuses the interface: constant banks %x and bank 1 bytes 0x%x, the table "
                "has %x and at least %x\n",
                (unsigned long long)game->hash, game->si.cbuf_mask, game->si.cbuf_max[1], bls_bank_mask_second(),
                (unsigned)BLS_BANK1_SECOND_MIN);
        else
            LOG("bls: second lit program %llx refuses the interface: slot %d is handle %x type %u array %u, the table "
                "has %x type %u array %u\n",
                (unsigned long long)game->hash, diff, handle[diff], (unsigned)type[diff], (unsigned)array[diff],
                bls_second_slot_handle(diff), (unsigned)bls_second_slot_type(diff),
                (unsigned)bls_second_slot_array(diff));
    }
    return g_bls_checked_second_ok;
}

/* Makes a module once from a SPIR-V array and fills a VkSh, which copies the game program's interface. 0 when the
   module cannot be made, and the session keeps the game program. */
static int bls_made_from_spv(BlsView* v, const u32* spv, u64 bytes, const VkSh* game, int off_on_failure) {
    v->made = 1;
    VkShaderModule mod = spv && bytes ? vk_module_spv(spv, (size_t)(bytes / 4)) : VK_NULL_HANDLE;
    if (!mod) {
        v->failed = 1;
        if (off_on_failure) g_bls_off = 1;
        return 0;
    }
    __atomic_store_n(&v->mod, mod, __ATOMIC_RELEASE);
    memset(&v->sh, 0, sizeof v->sh);
    v->sh.hash = game->hash;
    v->sh.stage = ST_FS;
    v->sh.si = game->si;
    v->sh.indexed = game->indexed;
    v->sh.mod = mod;
    v->sh.failed = 0;
    return 1;
}

/* Makes a view's module once and fills its VkSh, which copies the game program's interface. 0 and one log line when the
   module cannot be made, and the session keeps the game program. */
static int bls_view_make(int view, const VkSh* game) {
    BlsView* v = &g_bls_views[view];
    if (v->made) return !v->failed;
    if (!bls_made_from_spv(v, bls_view_spv(view), bls_view_spv_size(view), game, 1)) {
        LOG("bls: the debug view %d cannot make its fragment module: the game's lit program is drawn\n", view);
        return 0;
    }
    return 1;
}

/* Makes the lit program's module once and fills its VkSh, which copies the game program's interface. 0 and one log line
   when the module cannot be made, and the session keeps the game program. */
static int bls_lit_make(const VkSh* game) {
    BlsView* v = &g_bls_lit;
    if (v->made) return !v->failed;
    if (!bls_made_from_spv(v, bls_lit_spv, bls_lit_spv_size, game, 1)) {
        LOG("bls: the lit program cannot make its fragment module: the game's lit program is drawn\n");
        return 0;
    }
    return 1;
}

/* Makes the second lit program's module once and fills its VkSh, which copies the game program's interface. 0 and one
   log line when the module cannot be made, and the session keeps the game program. */
static int bls_lit_second_make(const VkSh* game) {
    BlsView* v = &g_bls_lit_second;
    if (v->made) return !v->failed;
    if (!bls_made_from_spv(v, bls_lit_second_spv, bls_lit_second_spv_size, game, 0)) {
        LOG("bls: the second lit program cannot make its fragment module: the game's lit program is drawn\n");
        return 0;
    }
    return 1;
}

VkSh* vk_bls_substitute(const VkSh* game) {
    if (game == NULL) return NULL;
    if (!vk_bls_on() || g_bls_off) return (VkSh*)game;
    if (game->hash != BLS_LIT_HASH && game->hash != BLS_LIT_HASH_SECOND) return (VkSh*)game;
    const int view = vk_bls_debug_view();
    const int second = game->hash == BLS_LIT_HASH_SECOND;
    const int iface_ok = second ? bls_iface_second(game) : bls_iface(game);
    switch (bls_select(1, view, game->hash, 1, iface_ok)) {
        case BLS_PROGRAM_DEBUG:
            if (!bls_view_make(view, game)) return (VkSh*)game;
            return &g_bls_views[view].sh;
        case BLS_PROGRAM_LIT:
            if (!bls_lit_make(game)) return (VkSh*)game;
            return &g_bls_lit.sh;
        case BLS_PROGRAM_LIT_SECOND:
            if (!bls_lit_second_make(game)) return (VkSh*)game;
            return &g_bls_lit_second.sh;
        default: return (VkSh*)game;
    }
}

/* Reads SNX_BLS_DIFF one time. An invalid text writes one line and leaves the diagnostic off for the run. */
int vk_bls_diff_mode(void) {
    static int mode = BLS_DIFF_INVALID + 1; /* unread: outside the enum */
    if (mode != BLS_DIFF_INVALID + 1) return mode;
    const char* text = getenv("SNX_BLS_DIFF");
    const int parsed = (int)bls_diff_mode(text);
    if (parsed == BLS_DIFF_INVALID) {
        LOG("bls: diff off: switch: SNX_BLS_DIFF=%s is not 0, 1 or self\n", text ? text : "");
        mode = BLS_DIFF_OFF;
    } else {
        mode = parsed;
        if (mode == BLS_DIFF_COMPARE || mode == BLS_DIFF_SELF)
            LOG("bls: diff on: mode=%s\n", mode == BLS_DIFF_SELF ? "self" : "1");
    }
    return mode;
}

/* The mode of the first lit draw: the substitution's conditions, or in self mode those without a debug view. The second
   lit program is not measured. */
int vk_bls_diff_measure(const VkSh* game, int fk_zero) {
    if (game == NULL || game->hash != BLS_LIT_HASH) return 0;
    const int mode = vk_bls_diff_mode();
    if (mode == BLS_DIFF_OFF || g_bls_off || g_bls_diff_off || !vk_bls_on()) return 0;
    const int iface_ok = bls_iface(game);
    return bls_diff_measures(mode, 1, vk_bls_debug_view(), game->hash, fk_zero, iface_ok) ? mode : 0;
}

/* ------------------------------------------------------------ SNX_BLS_DIAG2: the material and ambient log */
static int g_bls_diag2_on = -1; /* -1 unread, 0 off, 1 on */
static BlsDiag2Mat g_bls_diag2_mat[BLS_DIAG2_MAX_MAT];
static uint32_t g_bls_diag2_mat_seen;
static int g_bls_diag2_mat_closed;
static BlsDiag2Lit g_bls_diag2_lit_last;
static int g_bls_diag2_lit_have_last;
static uint32_t g_bls_diag2_lit_lines;
static int g_bls_diag2_lit_closed;
static uint32_t g_bls_diag2_s3_lines;
static uint64_t g_bls_diag2_s3_frame;
static uint64_t g_bls_diag2_s3_sky, g_bls_diag2_s3_lit;
static int g_bls_diag2_s3_have_sky, g_bls_diag2_s3_have_lit;
static uint64_t g_bls_diag2_s3_last_sky, g_bls_diag2_s3_last_lit;
static int g_bls_diag2_s3_have_last;

/* Reads SNX_BLS_DIAG2 one time: on when the value is set and is not "0". */
int vk_bls_diag2_on(void) {
    if (g_bls_diag2_on < 0) {
        const char* text = getenv("SNX_BLS_DIAG2");
        g_bls_diag2_on = text != NULL && !(text[0] == '0' && text[1] == '\0');
        if (g_bls_diag2_on) LOG("bls: diag2 on\n");
    }
    return g_bls_diag2_on;
}

/* Writes the material line of a G-buffer draw when its triple is new, and the one limit line when the seen array is
   full. Reads bank 6 only when its address is set and its size covers the two words. */
void vk_bls_diag2_mat(uint64_t fs, uint64_t bank6, uint32_t bank6_size) {
    if (!vk_bls_diag2_on() || g_bls_diag2_mat_closed) return;
    if (bank6 == 0 || bank6_size < BLS_DIAG2_MAT_BANK_MIN) return;
    BlsDiag2Mat triple;
    triple.fs = fs;
    triple.w50 = gmem_r32(bank6 + BLS_DIAG2_MAT_W50_OFF);
    triple.w54 = gmem_r32(bank6 + BLS_DIAG2_MAT_W54_OFF);
    if (bls_diag2_mat_found(g_bls_diag2_mat, g_bls_diag2_mat_seen, &triple)) return;
    const int cap = bls_diag2_mat_cap(g_bls_diag2_mat_seen);
    if (cap == BLS_DIAG2_LOG_LIMIT) {
        LOG("bls: diag2 mat: limit reached\n");
        g_bls_diag2_mat_closed = 1;
        return;
    }
    if (cap != BLS_DIAG2_LOG_LINE) return;
    g_bls_diag2_mat[g_bls_diag2_mat_seen++] = triple;
    char line[BLS_DIAG2_LINE_MAX];
    if (bls_diag2_format_mat(line, sizeof line, vk_frame_id(), &triple, 3u) > 0) LOG("%s", line);
}

/* Writes the lit line when its ten values differ from the last one, and the one limit line at the cap. Each bank 3
   word is read only when the bank address is set and its size covers the word. */
void vk_bls_diag2_lit(uint64_t fs, uint64_t bank3, uint32_t bank3_size, uint64_t img34, uint64_t img08) {
    if (!vk_bls_diag2_on() || g_bls_diag2_lit_closed || fs != BLS_LIT_HASH) return;
    BlsDiag2Lit lit;
    memset(&lit, 0, sizeof lit);
    lit.img34 = img34;
    lit.img08 = img08;
    lit.have = BLS_DIAG2_LIT_HAVE_IMG34 | BLS_DIAG2_LIT_HAVE_IMG08;
    for (uint32_t i = 0; i < BLS_DIAG2_LIT_WORD_COUNT; ++i) {
        const uint32_t off = bls_diag2_lit_off(i);
        if (bank3 == 0 || bank3_size < off + 4u) continue;
        lit.word[i] = gmem_r32(bank3 + off);
        lit.have |= 1u << i;
    }
    if (g_bls_diag2_lit_have_last && !bls_diag2_lit_changed(&g_bls_diag2_lit_last, &lit)) return;
    const int cap = bls_diag2_lit_cap(g_bls_diag2_lit_lines);
    if (cap == BLS_DIAG2_LOG_LIMIT) {
        LOG("bls: diag2 lit: limit reached\n");
        g_bls_diag2_lit_closed = 1;
        return;
    }
    if (cap != BLS_DIAG2_LOG_LINE) return;
    g_bls_diag2_lit_last = lit;
    g_bls_diag2_lit_have_last = 1;
    g_bls_diag2_lit_lines++;
    char line[BLS_DIAG2_LINE_MAX];
    if (bls_diag2_format_lit(line, sizeof line, vk_frame_id(), &lit) > 0) LOG("%s", line);
}

/* Writes the frame's slot-3 pair when it differs from the last written pair. */
static void bls_diag2_s3_flush(void) {
    if (!g_bls_diag2_s3_have_sky && !g_bls_diag2_s3_have_lit) return;
    if (g_bls_diag2_s3_have_last && g_bls_diag2_s3_last_sky == g_bls_diag2_s3_sky &&
        g_bls_diag2_s3_last_lit == g_bls_diag2_s3_lit)
        return;
    const int cap = bls_diag2_s3_cap(g_bls_diag2_s3_lines);
    if (cap == BLS_DIAG2_LOG_LIMIT) {
        LOG("bls: diag2 s3: limit reached\n");
        g_bls_diag2_s3_lines++;
        return;
    }
    if (cap != BLS_DIAG2_LOG_LINE) return;
    BlsDiag2S3 pair;
    memset(&pair, 0, sizeof pair);
    pair.sky = g_bls_diag2_s3_sky;
    pair.lit = g_bls_diag2_s3_lit;
    pair.show_sky = 1;
    pair.show_lit = 1;
    pair.same = g_bls_diag2_s3_have_sky && g_bls_diag2_s3_have_lit && g_bls_diag2_s3_sky == g_bls_diag2_s3_lit;
    char line[BLS_DIAG2_LINE_MAX];
    if (bls_diag2_format_s3(line, sizeof line, g_bls_diag2_s3_frame, &pair) > 0) {
        LOG("%s", line);
        g_bls_diag2_s3_last_sky = g_bls_diag2_s3_sky;
        g_bls_diag2_s3_last_lit = g_bls_diag2_s3_lit;
        g_bls_diag2_s3_have_last = 1;
        g_bls_diag2_s3_lines++;
    }
}

/* Records the slot-3 bank of the frame's first sky draw and first lit draw. A new frame writes the one before it. */
void vk_bls_diag2_s3(uint64_t fs, uint64_t bank3) {
    if (!vk_bls_diag2_on()) return;
    const uint64_t frame = vk_frame_id();
    if (g_bls_diag2_s3_frame != frame) {
        bls_diag2_s3_flush();
        g_bls_diag2_s3_frame = frame;
        g_bls_diag2_s3_sky = 0;
        g_bls_diag2_s3_lit = 0;
        g_bls_diag2_s3_have_sky = 0;
        g_bls_diag2_s3_have_lit = 0;
    }
    if (fs == VFOG_SKY_HASH) {
        if (!g_bls_diag2_s3_have_sky) {
            g_bls_diag2_s3_sky = bank3;
            g_bls_diag2_s3_have_sky = 1;
        }
    } else if (fs == BLS_LIT_HASH) {
        if (!g_bls_diag2_s3_have_lit) {
            g_bls_diag2_s3_lit = bank3;
            g_bls_diag2_s3_have_lit = 1;
        }
    }
}

/* ------------------------------------------------------------ SNX_BLS_DIAG3: the sky and lit slot-3 compare */
static int g_bls_diag3_on = -1; /* -1 unread, 0 off, 1 on */
static uint64_t g_bls_diag3_frame;
static int g_bls_diag3_have_sky, g_bls_diag3_have_lit;
static uint32_t g_bls_diag3_sky[BLS_DIAG3_WORDS];
static uint32_t g_bls_diag3_lit[BLS_DIAG3_WORDS];
static BlsDiag3Mask g_bls_diag3_sky_read, g_bls_diag3_lit_read;
static BlsDiag3Line g_bls_diag3_last;
static int g_bls_diag3_have_last;
static uint32_t g_bls_diag3_lines;
static int g_bls_diag3_closed;

/* The index of the first colour word +0x590 in the diag3 range. */
#define BLS_DIAG3_COLOUR_INDEX ((0x590u - BLS_DIAG3_FIRST) / 4u)

/* Reads SNX_BLS_DIAG3 one time: on when the value is set and is not "0". */
int vk_bls_diag3_on(void) {
    if (g_bls_diag3_on < 0) {
        const char* text = getenv("SNX_BLS_DIAG3");
        g_bls_diag3_on = text != NULL && !(text[0] == '0' && text[1] == '\0');
        if (g_bls_diag3_on) LOG("bls: diag3 on\n");
    }
    return g_bls_diag3_on;
}

/* Reads the range's words that the bank address and its size cover. A word not covered stays 0 and not readable. */
static void bls_diag3_read(uint32_t* word, BlsDiag3Mask* mask, uint64_t bank3, uint32_t bank3_size) {
    memset(word, 0, BLS_DIAG3_WORDS * sizeof *word);
    memset(mask, 0, sizeof *mask);
    if (bank3 == 0) return;
    for (uint32_t i = 0; i < BLS_DIAG3_WORDS; ++i) {
        const uint32_t off = BLS_DIAG3_FIRST + 4u * i;
        if (bank3_size < off + 4u) continue;
        word[i] = gmem_r32(bank3 + off);
        bls_diag3_mask_set(mask, i);
    }
}

/* Makes the frame's one result line when its tuple differs from the last written line, and the one limit line at the
   cap. A frame with no sky or lit draw writes the missing line and does no compare. */
static void bls_diag3_flush(void) {
    if (!g_bls_diag3_have_sky && !g_bls_diag3_have_lit) return;
    if (g_bls_diag3_closed) return;
    BlsDiag3Line line;
    memset(&line, 0, sizeof line);
    if (!g_bls_diag3_have_sky) {
        line.missing = BLS_DIAG3_MISSING_SKY;
    } else if (!g_bls_diag3_have_lit) {
        line.missing = BLS_DIAG3_MISSING_LIT;
    } else {
        BlsDiag3Compare cmp;
        bls_diag3_compare(g_bls_diag3_sky, g_bls_diag3_lit, &g_bls_diag3_sky_read, &g_bls_diag3_lit_read, &cmp);
        line.nread = cmp.nread;
        line.ndiff = cmp.ndiff;
        line.off0 = cmp.off0;
    }
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t w = BLS_DIAG3_COLOUR_INDEX + i;
        if (bls_diag3_mask_test(&g_bls_diag3_sky_read, w)) {
            line.sky[i] = g_bls_diag3_sky[w];
            line.sky_have |= (uint8_t)(1u << i);
        }
        if (bls_diag3_mask_test(&g_bls_diag3_lit_read, w)) {
            line.lit[i] = g_bls_diag3_lit[w];
            line.lit_have |= (uint8_t)(1u << i);
        }
    }
    if (g_bls_diag3_have_last && !bls_diag3_line_changed(&g_bls_diag3_last, &line)) return;
    const int cap = bls_diag3_cap(g_bls_diag3_lines);
    if (cap == BLS_DIAG2_LOG_LIMIT) {
        LOG("bls: diag3: limit reached\n");
        g_bls_diag3_closed = 1;
        return;
    }
    if (cap != BLS_DIAG2_LOG_LINE) return;
    char text[BLS_DIAG3_LINE_MAX];
    const int n = line.missing != BLS_DIAG3_MISSING_NONE
                      ? bls_diag3_format_missing(text, sizeof text, g_bls_diag3_frame, line.missing)
                      : bls_diag3_format_line(text, sizeof text, g_bls_diag3_frame, &line);
    if (n > 0) {
        LOG("%s", text);
        g_bls_diag3_last = line;
        g_bls_diag3_have_last = 1;
        g_bls_diag3_lines++;
    }
}

/* Records the slot-3 bank of the frame's first sky draw and first lit draw. A new frame writes the one before it. */
void vk_bls_diag3(uint64_t fs, uint64_t bank3, uint32_t bank3_size) {
    if (!vk_bls_diag3_on()) return;
    const uint64_t frame = vk_frame_id();
    if (g_bls_diag3_frame != frame) {
        bls_diag3_flush();
        g_bls_diag3_frame = frame;
        g_bls_diag3_have_sky = 0;
        g_bls_diag3_have_lit = 0;
        memset(&g_bls_diag3_sky_read, 0, sizeof g_bls_diag3_sky_read);
        memset(&g_bls_diag3_lit_read, 0, sizeof g_bls_diag3_lit_read);
    }
    if (fs == VFOG_SKY_HASH) {
        if (!g_bls_diag3_have_sky) {
            bls_diag3_read(g_bls_diag3_sky, &g_bls_diag3_sky_read, bank3, bank3_size);
            g_bls_diag3_have_sky = 1;
        }
    } else if (fs == BLS_LIT_HASH) {
        if (!g_bls_diag3_have_lit) {
            bls_diag3_read(g_bls_diag3_lit, &g_bls_diag3_lit_read, bank3, bank3_size);
            g_bls_diag3_have_lit = 1;
        }
    }
}

/* ------------------------------------------------------------ SNX_BLS_DIAG4: the 0x2E target and its clear */
static int g_bls_diag4_on = -1; /* -1 unread, 0 off, 1 on */
/* The kept 0x2E guest address and bank-3 size, written by a lit draw and read by a clear. Both run on the render
   thread, under vk_lock. */
static uint64_t g_bls_diag4_metal;
static uint32_t g_bls_diag4_bank3_size;
static int g_bls_diag4_have_metal, g_bls_diag4_have_bank3;
static BlsDiag4Clear g_bls_diag4_last_clear;
static int g_bls_diag4_have_clear;

/* Reads SNX_BLS_DIAG4 one time: on when the value is set and is not "0". */
int vk_bls_diag4_on(void) {
    if (g_bls_diag4_on < 0) {
        const char* text = getenv("SNX_BLS_DIAG4");
        g_bls_diag4_on = text != NULL && !(text[0] == '0' && text[1] == '\0');
        if (g_bls_diag4_on) LOG("bls: diag4 on\n");
    }
    return g_bls_diag4_on;
}

/* Keeps the lit draw's 0x2E guest address and its bank-3 size; a changed one writes its line. */
void vk_bls_diag4_lit(uint64_t metal, uint32_t bank3_size) {
    if (!vk_bls_diag4_on()) return;
    if (!g_bls_diag4_have_metal || g_bls_diag4_metal != metal) {
        LOG("bls-diag4: 0x2E target %llx\n", (unsigned long long)metal);
        g_bls_diag4_metal = metal;
        g_bls_diag4_have_metal = 1;
    }
    if (!g_bls_diag4_have_bank3 || g_bls_diag4_bank3_size != bank3_size) {
        LOG("bls-diag4: bank3 size %u (sky words 0x590..0x59C readable: %s)\n", bank3_size,
            bls_terrain_bank3_readable(bank3_size) ? "yes" : "no");
        g_bls_diag4_bank3_size = bank3_size;
        g_bls_diag4_have_bank3 = 1;
    }
}

/* Logs a clear of the kept 0x2E target when its address or its four words differ from the last line. The slot is the
   one the clear writes; it does not take part in the changed test. */
void vk_bls_diag4_clear(uint32_t slot, uint64_t target, const uint32_t value[4]) {
    if (!vk_bls_diag4_on() || value == NULL) return;
    if (!g_bls_diag4_have_metal || g_bls_diag4_metal != target) return;
    BlsDiag4Clear line;
    line.target = target;
    for (uint32_t i = 0; i < BLS_DIAG4_CLEAR_WORDS; ++i) line.value[i] = value[i];
    if (g_bls_diag4_have_clear && !bls_diag4_clear_changed(&g_bls_diag4_last_clear, &line)) return;
    LOG("bls-diag4: 0x2E clear slot %u target %llx value %08x,%08x,%08x,%08x\n", slot,
        (unsigned long long)target, line.value[0], line.value[1], line.value[2], line.value[3]);
    g_bls_diag4_last_clear = line;
    g_bls_diag4_have_clear = 1;
}

/* ------------------------------------------------------------ SNX_BLS_DIFF: the GPU compare */
/* The counters of shaders/bls_diff.comp's storage buffer, one block for each frame slot. The CPU reads a slot after
   its frame wait and sums the draws of that frame. */
typedef struct {
    uint32_t bucket[BLS_DIFF_BUCKETS];
    uint32_t nan;
    uint32_t max_abs;
    uint32_t cls[BLS_DIFF_CLASSES];
} BlsDiffCounters;

/* One measured lit draw's state, for the fault log of its frame. */
typedef struct {
    uint32_t draw;      /* the draw index in the frame */
    uint32_t blend;     /* attachment 0's colour blend enable */
    uint64_t img34;     /* the image of the texture at handle 0x34 */
    uint64_t img36;     /* the image of the texture at handle 0x36 */
    uint32_t bank3_49c; /* bank 3 +0x49C as raw bits */
    uint32_t have_bank3;
} BlsDiffDrawState;

static int g_bls_diff_tried, g_bls_diff_ok;
static VkSampler g_bls_diff_sampler;
static VkDescriptorSetLayout g_bls_diff_dsl;
static VkPipelineLayout g_bls_diff_pl;
static VkPipeline g_bls_diff_pipe;
static VkBuffer g_bls_diff_buf[VK_FRAMES_MAX];
static VmaAllocation g_bls_diff_buf_mem[VK_FRAMES_MAX];
static BlsDiffCounters* g_bls_diff_counters[VK_FRAMES_MAX];
static VkImage g_bls_diff_img;
static VmaAllocation g_bls_diff_img_mem;
static VkImageView g_bls_diff_img_view;
static u64 g_bls_diff_img_bytes;
static VkImageLayout g_bls_diff_img_layout;
static u32 g_bls_diff_w, g_bls_diff_h;
static VkFormat g_bls_diff_fmt;
static u64 g_bls_diff_slot_frame[VK_FRAMES_MAX];
static u32 g_bls_diff_draws[VK_FRAMES_MAX];
static u64 g_bls_diff_index[VK_FRAMES_MAX];
static int g_bls_diff_frame_mode[VK_FRAMES_MAX];
static u64 g_bls_diff_frames;
static u32 g_bls_diff_lines;
static u32 g_bls_diff_fault_lines;
static BlsDiffDrawState g_bls_diff_states[VK_FRAMES_MAX][BLS_DIFF_MAX_DRAW_STATES];
static u32 g_bls_diff_state_total[VK_FRAMES_MAX];

/* Turns the diagnostic off for the run with one line: the lit draw then runs as without it. */
int vk_bls_diff_off(const char* stage, const char* reason) {
    if (!g_bls_diff_off) {
        g_bls_diff_off = 1;
        LOG("bls: diff off: %s: %s\n", stage, reason);
    }
    return 0;
}

/* Makes the sampler, the layout, the pipeline and the result buffer of each frame slot, once. */
static int bls_diff_objects(void) {
    if (g_bls_diff_tried) return g_bls_diff_ok;
    g_bls_diff_tried = 1;
    VkSamplerCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                               .magFilter = VK_FILTER_NEAREST,
                               .minFilter = VK_FILTER_NEAREST,
                               .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                               .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                               .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                               .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                               .minLod = 0.0f,
                               .maxLod = 0.0f};
    if (!VK_OK(vkCreateSampler(g_vk.dev, &sci, NULL, &g_bls_diff_sampler)))
        return vk_bls_diff_off("sampler", "the sampler could not be made");
    VkDescriptorSetLayoutBinding bind[4] = {
        {.binding = 0,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 2,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 3,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}};
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .bindingCount = 4,
                                            .pBindings = bind};
    if (!VK_OK(vkCreateDescriptorSetLayout(g_vk.dev, &dci, NULL, &g_bls_diff_dsl)))
        return vk_bls_diff_off("layout", "the descriptor set layout could not be made");
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t)};
    VkPipelineLayoutCreateInfo pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                      .setLayoutCount = 1,
                                      .pSetLayouts = &g_bls_diff_dsl,
                                      .pushConstantRangeCount = 1,
                                      .pPushConstantRanges = &range};
    if (!VK_OK(vkCreatePipelineLayout(g_vk.dev, &pli, NULL, &g_bls_diff_pl)))
        return vk_bls_diff_off("layout", "the pipeline layout could not be made");
    VkShaderModule mod = vk_module_spv(bls_diff_spv, (size_t)(bls_diff_spv_size / 4));
    if (!mod) return vk_bls_diff_off("pipeline", "the compare module could not be made");
    VkComputePipelineCreateInfo cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                       .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                                 .module = mod,
                                                 .pName = "main"},
                                       .layout = g_bls_diff_pl};
    const VkResult made = vkCreateComputePipelines(g_vk.dev, vk_pipeline_cache(), 1, &cpi, NULL, &g_bls_diff_pipe);
    vkDestroyShaderModule(g_vk.dev, mod, NULL);
    if (!VK_OK(made) || !g_bls_diff_pipe)
        return vk_bls_diff_off("pipeline", "the compare pipeline could not be made");
    for (u32 i = 0; i < g_vk_frames; ++i) {
        VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                  .size = sizeof(BlsDiffCounters),
                                  .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
        VmaAllocationCreateInfo aci = {.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT |
                                                VMA_ALLOCATION_CREATE_MAPPED_BIT,
                                       .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST};
        VmaAllocationInfo info;
        if (!VK_OK(vmaCreateBuffer(g_vk.vma, &bci, &aci, &g_bls_diff_buf[i], &g_bls_diff_buf_mem[i], &info)))
            return vk_bls_diff_off("result", "the result buffer could not be made");
        g_bls_diff_counters[i] = info.pMappedData;
        if (!g_bls_diff_counters[i]) return vk_bls_diff_off("result", "the result buffer is not mapped");
        memset(g_bls_diff_counters[i], 0, sizeof(BlsDiffCounters));
        vmaFlushAllocation(g_vk.vma, g_bls_diff_buf_mem[i], 0, VK_WHOLE_SIZE);
    }
    g_bls_diff_ok = 1;
    return 1;
}

/* Makes the copy image for the target's size and format, again when either changes. The old image goes after the
   frames in flight (vk_defer_image). */
static int bls_diff_image(Surf* rt) {
    const u32 w = rt->sw, h = rt->sh;
    if (!w || !h) return vk_bls_diff_off("copy", "the colour target has no area");
    if (g_bls_diff_img && g_bls_diff_w == w && g_bls_diff_h == h && g_bls_diff_fmt == rt->f.vk) return 1;
    if (g_bls_diff_img) {
        vk_defer_image(g_bls_diff_img, g_bls_diff_img_mem, g_bls_diff_img_view, VK_NULL_HANDLE);
        vk_defer_bytes(g_bls_diff_img_bytes);
        g_bls_diff_img = VK_NULL_HANDLE;
        g_bls_diff_img_mem = NULL;
        g_bls_diff_img_view = VK_NULL_HANDLE;
        g_bls_diff_img_bytes = 0;
    }
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = rt->f.vk,
                            .extent = {w, h, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                            .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VkViewFormats vf;
    vk_view_formats(&ii, &vf);
    if (!vk_cache_image_create(&ii, &g_bls_diff_img, &g_bls_diff_img_mem, &g_bls_diff_img_bytes))
        return vk_bls_diff_off("copy", "the copy image could not be made");
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = g_bls_diff_img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = vk_srgb_as(rt->f.vk, 0),
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (!VK_OK(vkCreateImageView(g_vk.dev, &vi, NULL, &g_bls_diff_img_view))) {
        vk_defer_image(g_bls_diff_img, g_bls_diff_img_mem, VK_NULL_HANDLE, VK_NULL_HANDLE);
        vk_defer_bytes(g_bls_diff_img_bytes);
        g_bls_diff_img = VK_NULL_HANDLE;
        g_bls_diff_img_mem = NULL;
        g_bls_diff_img_bytes = 0;
        return vk_bls_diff_off("copy", "the copy view could not be made");
    }
    g_bls_diff_img_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    g_bls_diff_w = w;
    g_bls_diff_h = h;
    g_bls_diff_fmt = rt->f.vk;
    return 1;
}

/* Records one measured lit draw in the current frame slot: the first BLS_DIFF_MAX_DRAW_STATES records, then a count. */
void vk_bls_diff_record_draw(uint32_t blend_enable, uint64_t img_diffuse, uint64_t img_size, int bank3_ok,
                             uint32_t bank3_word) {
    if (g_bls_diff_off) return;
    const u32 slot = vk_frame_slot();
    const u32 total = g_bls_diff_state_total[slot];
    if (total < BLS_DIFF_MAX_DRAW_STATES) {
        BlsDiffDrawState* s = &g_bls_diff_states[slot][total];
        s->draw = total;
        s->blend = blend_enable;
        s->img34 = img_diffuse;
        s->img36 = img_size;
        s->bank3_49c = bank3_word;
        s->have_bank3 = bank3_ok ? 1u : 0u;
    }
    g_bls_diff_state_total[slot] = total + 1;
}

/* Writes one line for each recorded draw state of a fault frame, and the count of the draws not recorded. */
static void bls_diff_flush_states(u32 slot) {
    const u32 total = g_bls_diff_state_total[slot];
    const u32 stored = total < BLS_DIFF_MAX_DRAW_STATES ? total : BLS_DIFF_MAX_DRAW_STATES;
    for (u32 i = 0; i < stored; ++i) {
        const BlsDiffDrawState* s = &g_bls_diff_states[slot][i];
        if (s->have_bank3)
            LOG("bls: diff fault draw=%u blend=%u img34=%llx img36=%llx bank3_49c=%x\n", s->draw, s->blend,
                (unsigned long long)s->img34, (unsigned long long)s->img36, s->bank3_49c);
        else
            LOG("bls: diff fault draw=%u blend=%u img34=%llx img36=%llx\n", s->draw, s->blend,
                (unsigned long long)s->img34, (unsigned long long)s->img36);
    }
    if (total > BLS_DIFF_MAX_DRAW_STATES)
        LOG("bls: diff fault draw states not recorded=%u\n", total - BLS_DIFF_MAX_DRAW_STATES);
}

/* Reads the slot's last use after its frame wait and writes its line when the schedule wants it. */
static void bls_diff_flush(u32 slot) {
    if (g_bls_diff_draws[slot] == 0 || g_bls_diff_off) return;
    vmaInvalidateAllocation(g_vk.vma, g_bls_diff_buf_mem[slot], 0, VK_WHOLE_SIZE);
    const BlsDiffCounters* c = g_bls_diff_counters[slot];
    uint64_t hist[BLS_DIFF_BUCKETS], cls[BLS_DIFF_CLASSES];
    for (u32 i = 0; i < BLS_DIFF_BUCKETS; ++i) hist[i] = c->bucket[i];
    for (u32 i = 0; i < BLS_DIFF_CLASSES; ++i) cls[i] = c->cls[i];
    if (bls_diff_logs(g_bls_diff_index[slot], g_bls_diff_lines)) {
        char line[BLS_DIFF_LINE_MAX];
        if (bls_diff_format(line, sizeof line, g_bls_diff_index[slot], g_bls_diff_frame_mode[slot],
                            g_bls_diff_draws[slot], hist, c->nan, c->max_abs, cls) > 0) {
            LOG("%s", line);
            g_bls_diff_lines++;
        }
    }
    if (!bls_diff_is_fault(hist, c->nan)) return;
    const int fault = bls_diff_fault_logs(g_bls_diff_fault_lines);
    if (fault == BLS_DIFF_FAULT_LIMIT) {
        LOG("bls: diff fault: line limit reached\n");
        g_bls_diff_fault_lines++;
        return;
    }
    if (fault != BLS_DIFF_FAULT_FRAME) return;
    char line[BLS_DIFF_LINE_MAX];
    if (bls_diff_format_fault(line, sizeof line, g_bls_diff_index[slot], c->max_abs, c->nan, cls) > 0) {
        LOG("%s", line);
        g_bls_diff_fault_lines++;
        bls_diff_flush_states(slot);
    }
}

/* Makes the host objects and the copy image for the target, before the pass opens. One line and off on failure. */
int vk_bls_diff_prepare(Surf* rt) {
    if (g_bls_diff_off) return 0;
    if (!bls_diff_objects()) return 0;
    if (!rt || !rt->img) return vk_bls_diff_off("copy", "the colour target has no image");
    if (rt->f.depth || rt->f.stencil) return vk_bls_diff_off("copy", "the colour target is not a colour image");
    if (rt->f.is_int) return vk_bls_diff_off("copy", "the colour target has an integer format");
    if (rt->layers != 1) return vk_bls_diff_off("copy", "the colour target has more than one layer");
    return bls_diff_image(rt);
}

/* Starts one measured draw: the slot's buffer is cleared at its first draw of the frame, after the slot's last use. */
int vk_bls_diff_begin(void) {
    if (g_bls_diff_off) return 0;
    if (!bls_diff_objects()) return 0;
    vk_cmd(); /* the slot's previous use is done before its buffer is touched */
    const u32 slot = vk_frame_slot();
    const u64 frame = vk_frame_id() + 1; /* 0 is empty, so a measured draw on frame 0 is not mistaken for it */
    if (g_bls_diff_slot_frame[slot] != frame) {
        if (g_bls_diff_slot_frame[slot] != 0) bls_diff_flush(slot);
        memset(g_bls_diff_counters[slot], 0, sizeof(BlsDiffCounters));
        vmaFlushAllocation(g_vk.vma, g_bls_diff_buf_mem[slot], 0, VK_WHOLE_SIZE);
        g_bls_diff_slot_frame[slot] = frame;
        g_bls_diff_draws[slot] = 0;
        g_bls_diff_index[slot] = ++g_bls_diff_frames;
        g_bls_diff_frame_mode[slot] = vk_bls_diff_mode();
        memset(g_bls_diff_states[slot], 0, sizeof g_bls_diff_states[slot]);
        g_bls_diff_state_total[slot] = 0;
    }
    return 1;
}

/* Copies the game program's colour target into the host copy image, in the copy path's layouts. */
int vk_bls_diff_copy(Surf* rt) {
    if (g_bls_diff_off) return 0;
    if (!rt || !rt->img) return vk_bls_diff_off("copy", "the colour target has no image");
    if (rt->f.depth || rt->f.stencil) return vk_bls_diff_off("copy", "the colour target is not a colour image");
    if (rt->f.is_int) return vk_bls_diff_off("copy", "the colour target has an integer format");
    if (rt->layers != 1) return vk_bls_diff_off("copy", "the colour target has more than one layer");
    if (!bls_diff_image(rt)) return 0;
    VkCommandBuffer cb = vk_cmd();
    vk_surf_use(cb, rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT);
    const int first = g_bls_diff_img_layout == VK_IMAGE_LAYOUT_UNDEFINED;
    vk_barrier(cb, g_bls_diff_img, VK_IMAGE_ASPECT_COLOR_BIT,
               first ? 0 : VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT,
               first ? 0 : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
               g_bls_diff_img_layout, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy region = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, rt->base_layer, 1},
                          .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                          .extent = {g_bls_diff_w, g_bls_diff_h, 1}};
    rec_CmdCopyImage(cb, rt->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_bls_diff_img,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    vk_barrier(cb, g_bls_diff_img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_bls_diff_img_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return 1;
}

/* Runs the compare program over the full target: the copy is the game, rt is the host, base is the class source. */
int vk_bls_diff_compare(Surf* rt, Surf* base) {
    if (g_bls_diff_off) return 0;
    if (!rt || !g_bls_diff_img) return vk_bls_diff_off("compare", "there is no copy image");
    const VkComponentMapping identity = {0};
    VkImageView host_view = vk_tex_view(rt, VK_IMAGE_VIEW_TYPE_2D, 0, &identity, 0);
    if (!host_view) return vk_bls_diff_off("compare", "no image view of the colour target");
    /* the class texelFetch must stay in bounds: the class extent must equal the target's */
    VkImageView class_view = NULL;
    if (base && !base->f.depth && !base->f.stencil && !base->f.is_int && base->sw == rt->sw && base->sh == rt->sh)
        class_view = vk_tex_view(base, VK_IMAGE_VIEW_TYPE_2D, 0, &identity, 0);
    VkCommandBuffer cb = vk_cmd();
    vk_surf_use(cb, rt, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    if (class_view)
        vk_surf_use(cb, base, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    const u32 slot = vk_frame_slot();
    VkDescriptorSet set = vk_desc_alloc(g_bls_diff_dsl);
    if (!set) return vk_bls_diff_off("set", "a descriptor set could not be made");
    VkDescriptorImageInfo img[3] = {
        {g_bls_diff_sampler, g_bls_diff_img_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {g_bls_diff_sampler, host_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {g_bls_diff_sampler, class_view ? class_view : g_bls_diff_img_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkDescriptorBufferInfo buf = {g_bls_diff_buf[slot], 0, sizeof(BlsDiffCounters)};
    VkWriteDescriptorSet wr[4] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set,
         .dstBinding = 0,
         .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .pImageInfo = &img[0]},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set,
         .dstBinding = 1,
         .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .pImageInfo = &img[1]},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set,
         .dstBinding = 2,
         .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .pImageInfo = &img[2]},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set,
         .dstBinding = 3,
         .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         .pBufferInfo = &buf}};
    vkUpdateDescriptorSets(g_vk.dev, 4, wr, 0, NULL);
    rec_CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_bls_diff_pipe);
    rec_CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_bls_diff_pl, 0, 1, &set, 0, NULL);
    const uint32_t class_on = class_view ? 1u : 0u;
    rec_CmdPushConstants(cb, g_bls_diff_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof class_on, &class_on);
    rec_CmdDispatch(cb, (g_bls_diff_w + 7) / 8, (g_bls_diff_h + 7) / 8, 1);
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                           .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_HOST_BIT,
                           .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_HOST_READ_BIT};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    rec_CmdPipelineBarrier2(cb, &di);
    g_bls_diff_draws[slot]++; /* only a compared draw counts */
    return 1;
}
