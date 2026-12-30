/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Ambient occlusion with XeGTAO: the host's passes over the scene depth, and the hook that places them in the game's
   frame. All images, pipelines and descriptor sets are the host's; no byte of guest memory is written. With the
   setting off, nothing is made and no pass is recorded. The rules are in ao_math.h. */
#ifndef SNX_VK_AO_H
#define SNX_VK_AO_H
#include "nx/gpu/vk/asagiri_effects.h"
#include "nx/gpu/vk/vk.h"

/* The AO run's two paths: the apply into the scene colour, or the resolve into the host image before the lit draw. */
enum { AO_RUN_APPLY = 0, AO_RUN_PRELIT = 1 };

/* One colour slot's blend state as the pipeline key reads it, for the lit-order log: the Vulkan enums. */
typedef struct {
    u32 enable, color_src, color_dst, color_op, alpha_src, alpha_dst, alpha_op;
} AoBlend;

/* 1 when the settings run the AO this frame (ambient_occlusion and a strength above 0). */
int vk_ao_on(void);
/* One draw of the frame, at its setup and before its textures are resolved. Records the AO passes when the hook
   fires; fs0 is the draw's first fragment program (NULL without one), rt its colour targets, zt its depth, blends
   the blend state of each colour slot. */
void vk_ao_before(GpuChannel* ch, const VkSh* fs0, Surf* const* rt, u32 n, Surf* zt, const AoBlend* blends);
/* The one-run probe of the lit draw's occlusion input: 1 while the hook holds the frame's lit scene colour, and
   *pass gets the current pass index. Reads only. */
int vk_ao_hook_lit(int* pass);
/* After the draw's substitution: counts the frame's lit writes, and at the first draw that is a BLS host lit program
   on the hook's lit colour and depth runs the AO before it and makes the frame BLS-owned when every condition of
   ao_prelit_ok holds. fs is the final fragment program (NULL without one), rt its colour targets, zt its depth. */
void vk_ao_after_substitute(const VkSh* fs, Surf* const* rt, u32 n, Surf* zt);
/* The image a BLS lit draw samples at binding 47: the resolved AO in a BLS-owned frame, else a 1 x 1 white image. 1
   when set; view, sampler and layout are the binding's. Ends the open render pass before the white image's clear. */
int vk_ao_lit_image(VkImageView* view, VkSampler* sampler, VkImageLayout* layout);
/* The pass counter for a draw_texture (kind 1) so that the pass indices stay the census's own. */
void vk_ao_note_pass(int kind, Surf* const* rt, u32 n, const Surf* zt);
/* A frame was shown: the hook's state and the pass counter end there. */
void vk_ao_present(void);
/* Drops the AO images and their views. Pipelines and layouts stay for the device lifetime, like other internal ones. */
void vk_ao_free(void);
/* Records the AO passes directly into cb for one Asagiri effect point, with the targets and the submission's captured
   guest state, and restores each borrowed target to its entry layout. 1 when recorded, 0 when skipped with a log. */
int vk_ao_record_direct(VkCommandBuffer cb, const AsagiriEffectTargets* t, const AsagiriEffectFrameState* s, int mode);
/* Destroys the direct-path images and pipelines of one submission slot with direct Vulkan destroys. */
void vk_ao_direct_slot_destroy(struct AoDirectSlot* slot);

#endif
