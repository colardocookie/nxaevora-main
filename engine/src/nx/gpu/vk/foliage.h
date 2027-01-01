/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The foliage light: a back light from a lobe and a transmission for leaves and grass on the lit scene colour. All
   images, views, pipelines and descriptor sets are the host's; nothing is written to guest memory. With the setting
   off, nothing is captured and no pass is recorded. The rules are in foliage_math.h. */
#ifndef SNX_VK_FOLIAGE_H
#define SNX_VK_FOLIAGE_H
#include "nx/gpu/vk/asagiri_effects.h"
#include "nx/gpu/vk/vk.h"

/* The pass's fragment program (shaders/foliage_apply.frag), in generated/spirv/foliage_apply_spv.c. */
extern const u32 foliage_apply_spv[];
extern const u64 foliage_apply_spv_size;

/* 1 when the setting runs the pass this frame. */
int vk_foliage_on(void);
/* Sets the foliage_on value staged into frame_consts. Called by frame_consts in render.c when it writes the buffer. */
void vk_foliage_set_staged_on(int on);
/* The foliage_on value staged into frame_consts, so the cancellation and the shader use the same value. */
int vk_foliage_staged_on(void);
/* The foliage light strength of this frame, held to 0..2 (0.80 for a NaN). Read atomically. */
float vk_foliage_strength(void);
/* The foliage debug view of this frame, 0 to 4, 0 when the value is out of range. Read atomically. */
int vk_foliage_debug_view(void);
/* One draw of the frame, at its setup and before its textures are resolved. It captures the lit draw's inputs and
   records the pass on the first draw of a later pass with the same colour target 0 and depth. fs0 is the draw's first
   fragment program (NULL without one), rt its colour targets, n their count and zt its depth target. Called on the
   draw's thread. */
void vk_foliage_before(GpuChannel* ch, const VkSh* fs0, Surf* const* rt, u32 n, Surf* zt);
/* The substitution result of this draw: when the first BLS lit program draws and the setting is on, the folded light
   replaces the separate pass, so the capture is cancelled and the frame counts a match. */
void vk_foliage_after_substitute(const VkSh* fs);
/* Releases the foliage objects at the state reset and when the setting goes off; the next enable makes them again. */
void vk_foliage_free(void);
/* Records the foliage pass directly into cb for one Asagiri effect point, with the targets and the submission's
   captured guest state, and restores each borrowed target to its entry layout. 1 when recorded, 0 when skipped. */
int vk_foliage_record_direct(VkCommandBuffer cb, const AsagiriEffectTargets* t, const AsagiriEffectFrameState* s);
/* Destroys the direct-path objects of one submission slot with direct Vulkan destroys. */
void vk_foliage_direct_slot_destroy(struct FoliageDirectSlot* slot);

#endif
