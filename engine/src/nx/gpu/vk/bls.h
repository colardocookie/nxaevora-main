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
extern const u32 bls_debug_terrain_spv[];
extern const u64 bls_debug_terrain_spv_size;

/* The lit program's fragment program (shaders/bls_lit.frag), in generated/spirv/. */
extern const u32 bls_lit_spv[];
extern const u64 bls_lit_spv_size;
/* The second lit program's fragment program (shaders/bls_lit.frag with BLS_LIT_SECOND=1), in generated/spirv/. */
extern const u32 bls_lit_second_spv[];
extern const u64 bls_lit_second_spv_size;

/* The diagnostic's compare compute program (shaders/bls_diff.comp), in generated/spirv/. */
extern const u32 bls_diff_spv[];
extern const u64 bls_diff_spv_size;

/* 1 when the Better lighting setting is on. */
int vk_bls_on(void);
/* The debug view of this frame, 0 when the setting is off. */
int vk_bls_debug_view(void);
/* 1 when the debug view shows the contact shadows in the lit program (scale[1].w is 1). */
int vk_bls_contact_view(void);
/* The terrain shine of this frame, held to 0..1 (the default for a NaN). Read atomically, so it applies at the next
   frame. */
float vk_bls_terrain_shine(void);
/* The sky ambient of this frame, held to 0..1 (the default for a NaN). Read atomically, so it applies at the next
   frame. */
float vk_bls_sky_ambient(void);
/* The contact shadows of this frame, held to 0..1 (the default for a NaN). Read atomically, so it applies at the
   next frame. */
float vk_bls_contact_shadows(void);
/* 1 when a refused interface or a failed make turned BLS off for the session. */
int vk_bls_session_off(void);
/* 1 when s is one of the two host lit programs (not a debug view). */
int vk_bls_lit_program(const VkSh* s);
/* 1 when s is the first host lit program (not the second lit program and not a debug view). */
int vk_bls_first_lit_program(const VkSh* s);
/* 1 when mod is one of the two host lit fragment VkShaderModules. */
int vk_bls_is_lit_mod(VkShaderModule mod);
/* SNX_ARCEUS_BLS_FAST_4K specialization bitmask (0..3, default 1), parsed once. */
uint32_t vk_bls_fast_4k_flags(void);
/* The AO target of this frame held to Indirect only or As before. Read atomically, so it applies at the next frame. */
int vk_bls_ao_target(void);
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

/* SNX_BLS_DIAG2, the material and ambient log: 1 when the switch is on, read once; 0 makes the three record calls do
   nothing. */
int vk_bls_diag2_on(void);
/* The three line kinds: the material triple of a G-buffer draw (bank 6), the lit draw's set (bank 3 and the two image
   identities), and the frame's first sky and lit slot-3 banks. Each call does nothing when the switch is off. */
void vk_bls_diag2_mat(uint64_t fs, uint64_t bank6, uint32_t bank6_size);
void vk_bls_diag2_lit(uint64_t fs, uint64_t bank3, uint32_t bank3_size, uint64_t img34, uint64_t img08);
void vk_bls_diag2_s3(uint64_t fs, uint64_t bank3);

/* SNX_BLS_DIAG3, the sky and lit bank-3 compare: 1 when the switch is on, read once; 0 makes the record call do
   nothing. */
int vk_bls_diag3_on(void);
/* Records the bank-3 words of the frame's first sky draw or first lit draw, and writes the frame's one result line. */
void vk_bls_diag3(uint64_t fs, uint64_t bank3, uint32_t bank3_size);

/* SNX_BLS_DIAG4, the 0x2E target and clear log: 1 when the switch is on, read once. The lit record keeps the 0x2E
   guest address and logs a changed one; the clear call logs a changed clear of that address. Both run on the render
   thread. */
int vk_bls_diag4_on(void);
/* Records the lit draw's 0x2E guest address and its bank-3 size, and logs each change. */
void vk_bls_diag4_lit(uint64_t metal, uint32_t bank3_size);
/* Logs a clear of the kept 0x2E target when its address or its four value words differ from the last line. */
void vk_bls_diag4_clear(uint32_t slot, uint64_t target, const uint32_t value[4]);

#endif
