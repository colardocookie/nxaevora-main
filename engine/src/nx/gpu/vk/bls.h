/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Better Lighting System: a host fragment program replaces the game's lit draw when a debug view is on, in the
   same pipeline and with the same resource interface. All modules are the host's; nothing is written to guest memory.
   The rules are in bls_math.h. */
#ifndef SNX_VK_BLS_H
#define SNX_VK_BLS_H
#include "nx/gpu/vk/bls_math.h"
#include "nx/gpu/vk/vk.h"

/* The debug view's fragment programs (shaders/bls_debug.frag built once for each view), in generated/spirv/. */
extern const u32 bls_debug_material_spv[];
extern const u64 bls_debug_material_spv_size;
extern const u32 bls_debug_normal_spv[];
extern const u64 bls_debug_normal_spv_size;
extern const u32 bls_debug_roughness_spv[];
extern const u64 bls_debug_roughness_spv_size;
extern const u32 bls_debug_metalness_spv[];
extern const u64 bls_debug_metalness_spv_size;
extern const u32 bls_debug_occlusion_spv[];
extern const u64 bls_debug_occlusion_spv_size;
extern const u32 bls_debug_shadow_spv[];
extern const u64 bls_debug_shadow_spv_size;

/* The lit program's fragment program (shaders/bls_lit.frag), in generated/spirv/. */
extern const u32 bls_lit_spv[];
extern const u64 bls_lit_spv_size;

/* The diagnostic's compare compute program (shaders/bls_diff.comp), in generated/spirv/. */
extern const u32 bls_diff_spv[];
extern const u64 bls_diff_spv_size;

/* 1 when the Better lighting setting is on. */
int vk_bls_on(void);
/* The debug view of this frame, 0 when the setting is off. */
int vk_bls_debug_view(void);
/* The program a lit draw is drawn by: a host program (a debug view, or the lit program when the view is Off) when it
   replaces this draw, else game unchanged. */
VkSh* vk_bls_substitute(const VkSh* game);

/* The SNX_BLS_DIFF mode of this run: BLS_DIFF_OFF, BLS_DIFF_COMPARE or BLS_DIFF_SELF, read at the first call.
   An invalid value writes one line and leaves it off. */
int vk_bls_diff_mode(void);
/* The mode of a lit draw, 0 when it is not measured, else BLS_DIFF_COMPARE or BLS_DIFF_SELF. fk_zero is 1 when the
   draw has no variant key, as vk_bls_substitute needs. */
int vk_bls_diff_measure(const VkSh* game, int fk_zero);
/* Records the draw state of a measured lit draw in the current frame slot. At most BLS_DIFF_MAX_DRAW_STATES records
   for a frame; later draws are counted and not recorded. */
void vk_bls_diff_record_draw(uint32_t blend_enable, uint64_t img_diffuse, uint64_t img_size, int bank3_ok,
                             uint32_t bank3_word);
/* The sequence of one measured draw: prepare its objects and copy image, begin it, copy the game result of rt,
   compare it with the host result of rt. */
int vk_bls_diff_prepare(Surf* rt);
int vk_bls_diff_begin(void);
int vk_bls_diff_copy(Surf* rt);
int vk_bls_diff_compare(Surf* rt, Surf* base);
/* Turns the diagnostic off for the run with one line: "bls: diff off: <stage>: <reason>". */
int vk_bls_diff_off(const char* stage, const char* reason);

#endif
