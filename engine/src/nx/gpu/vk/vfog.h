/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The volumetric fog: it captures the game's fog constants, removes the game's fog mix from the lit draws, fills two
   host density volumes with a compute pass, integrates the current one into a third 3D image, and applies the fog to
   the lit scene (Off). The noise moves with time and a jittered depth, a two-image history calms it, and a camera cut
   drops the history. The debug views rebuild the game fog (Replica), write a flat colour, show the density volume
   (Density) or the fog over black (Fog only). All images, views, pipelines and descriptor sets are the host's; nothing
   is written to guest memory. With the setting off, nothing is captured, muted or drawn. The rules are in
   vfog_math.h. */
#ifndef SNX_VK_VFOG_H
#define SNX_VK_VFOG_H
#include "nx/gpu/vk/asagiri_effects.h"
#include "nx/gpu/vk/vk.h"

/* The pass's fragment program (shaders/vfog_apply.frag) and compute programs (shaders/vfog_inject.comp and
   shaders/vfog_integrate.comp), in generated/spirv/. */
extern const u32 vfog_apply_spv[];
extern const u64 vfog_apply_spv_size;
extern const u32 vfog_inject_spv[];
extern const u64 vfog_inject_spv_size;
extern const u32 vfog_integrate_spv[];
extern const u64 vfog_integrate_spv_size;
extern const u32 vfog_shaft_spv[];
extern const u64 vfog_shaft_spv_size;
extern const u32 vfog_shaft_apply_spv[];
extern const u64 vfog_shaft_apply_spv_size;

/* The first draw latches the setting until present or reset. A make failure always returns 0. */
int vk_vfog_on(void);
/* One draw of the frame, at its setup and before its textures are resolved. It captures the lit draw's inputs and
   records the apply on the first later pass with the same colour target 0 and depth. fs0 is the draw's first fragment
   program (NULL without one), rt its colour targets, n their count and zt its depth target. Called on the draw's
   thread. */
void vk_vfog_before(GpuChannel* ch, const VkSh* fs0, Surf* const* rt, u32 n, Surf* zt);
/* The host copy of fragment bank 3 with the fog alpha moved to 0, for one lit draw. 1 when buffer and offset hold
   the copy; 0 and no change for a NULL output, no address, a read larger than the bank or a bank shorter than the mute
   needs. The guest's bytes are read and changed on the host only. */
int vfog_bank_mute_block(u64 address, u32 bound, u32 size, VkBuffer* buffer, u64* offset);
/* Ends the frame state at the present. */
void vk_vfog_present(void);
/* Drops the pass's objects at a renderer reset. */
void vk_vfog_free(void);
/* Records the volumetric fog passes directly into cb for one Asagiri effect point, with the targets and the submission's
   captured guest state, and restores each borrowed target to its entry layout. 1 when recorded, 0 when skipped. */
int vk_vfog_record_direct(VkCommandBuffer cb, const AsagiriEffectTargets* t, const AsagiriEffectFrameState* s);
/* 1 when the direct path is disabled for the run. A lock-free atomic load; takes no lock. */
int vk_vfog_direct_disabled(void);
/* Destroys the direct-path objects of one submission slot with direct Vulkan destroys. */
void vk_vfog_direct_slot_destroy(struct VfogDirectSlot* slot);
/* Destroys the device-owned cross-frame history images and state of the direct path. */
void vk_vfog_direct_shutdown(void);

#endif
