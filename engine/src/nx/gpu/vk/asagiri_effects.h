/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri effect-point context of Asagiri Unit 6 b1: the submission scanner that splices the scene target binds
   and the AO effect-point markers, the submission-time guest state ring, and the direct-CB dispatch into ao.c. The
   context owns only its pools, uniform buffers and views, guarded by the leaf lock g_asagiri_effect_lock. */
#ifndef SNX_VK_ASAGIRI_EFFECTS_H
#define SNX_VK_ASAGIRI_EFFECTS_H
#include "common/filesystem/host.h"
#include "nx/gpu/nvn/nvn_cmdlist.h"
#include "nx/gpu/vk/vk.h"

#define ASAGIRI_EFFECT_RING_SLOTS 8u
#define ASAGIRI_EFFECT_SLOT_VIEW_MAX 16u
#define ASAGIRI_EFFECT_UBO_BYTES 65536u
#define ASAGIRI_EFFECT_CALLBACK_TARGET_MAX 32u

/* The lit draw's fog constants and G-buffer normal as captured at submission time, and the camera numbers the AO
   direct pass needs. */
typedef struct {
    float c[4];
    float e64[4];
    float e19[4];
    float m[4][4];
    float b1;
    int valid;
} AsagiriEffectFog;

typedef struct {
    float view[9];
    float scale;
    int valid;
} AsagiriEffectNormal;

typedef struct {
    AsagiriEffectFog fog;
    AsagiriEffectNormal normal;
    float projection[16];
    float viewport[4];
    float depth_translate;
    float depth_scale;
    VkFormat scene_color_format;
    VkFormat scene_depth_format;
    VkFormat gbuffer_normal_format;
    uint32_t scene_width, scene_height;
    uint32_t depth_width, depth_height;
    uint32_t normal_width, normal_height;
    uint8_t has_projection;
    uint8_t has_viewport;
    uint8_t has_depth_range;
    uint8_t has_gbuffer_normal;
    uint8_t pre_lit;
    uint8_t post_lit;
    uint8_t valid;
} AsagiriEffectFrameState;

/* One target of the Asagiri effect_point callback, copied from the v4 asagiri_target. */
typedef struct {
    const char* name;
    uint64_t image;
    uint64_t semaphore;
    uint32_t layout;
    uint32_t width;
    uint32_t height;
} AsagiriEffectTargetDesc;

/* One resolved named target with the format derived from the captured NVN target. */
typedef struct {
    uint8_t valid;
    VkImage image;
    VkImageLayout layout;
    VkFormat format;
    uint32_t width;
    uint32_t height;
} AsagiriEffectTarget;

typedef struct {
    AsagiriEffectTarget scene_color;
    AsagiriEffectTarget scene_depth;
    AsagiriEffectTarget gbuffer_normal;
} AsagiriEffectTargets;

typedef struct {
    VkImage image;
    VkFormat format;
    VkImageAspectFlags aspect;
    VkImageView view;
} AsagiriEffectViewEntry;

struct AoDirectSlot;

typedef struct {
    uint8_t used;
    uint8_t recorded;
    uint64_t sync_token;
    uint64_t frame_number;
    AsagiriEffectFrameState state;
    VkDescriptorPool pool;
    VkBuffer ubo;
    VmaAllocation ubo_mem;
    uint8_t* ubo_map;
    VkDeviceSize ubo_cap;
    VkDeviceSize ubo_used;
    AsagiriEffectViewEntry views[ASAGIRI_EFFECT_SLOT_VIEW_MAX];
    uint32_t view_count;
    struct AoDirectSlot* ao_direct;
} AsagiriEffectSlot;

typedef struct {
    AsagiriEffectSlot slots[ASAGIRI_EFFECT_RING_SLOTS];
    uint32_t active_slot;
    uint8_t active_slot_valid;
    uint64_t scene_color_gva;
    uint64_t scene_depth_gva;
    uint32_t log_flags;
} AsagiriEffectCtx;

/* The leaf lock of AsagiriEffectCtx. Never held across an Asagiri call or another engine lock. */
extern PMutex g_asagiri_effect_lock;
/* The engine's single context; callers hold g_asagiri_effect_lock at the helper calls below. */
AsagiriEffectCtx* asagiri_effects_ctx(void);
/* Scans buffers[0..count-1] and splices the scene binds and the AO effect-point markers before the draws that own
   them. Fills out_state for the later asagiri_effects_store_frame call. 1 when the scan finished (also when it emitted
   nothing), 0 when an allocation failed (buffers stay unchanged and one warning is logged). */
int asagiri_effects_prepare_submission(NvnAsagiriBuffer* buffers, uint32_t count, AsagiriEffectFrameState* out_state);
/* Stores the frame state of one accepted submission in the ring, keyed by sync_token and frame_number. */
void asagiri_effects_store_frame(uint64_t sync_token, uint64_t frame_number, const AsagiriEffectFrameState* state);
/* Marks the submission slot of sync_token recorded, when its command buffers are ready for submission. */
void asagiri_effects_mark_recorded(uint64_t sync_token);
/* Retires the submission slot of sync_token: destroys its direct AO state and views, resets its descriptor pool and
   uniform ring. */
void asagiri_effects_retire_submission(uint64_t sync_token);
/* Dispatches one Asagiri effect point to the direct-CB adapters. Unknown point names are ignored. */
void asagiri_effects_on_effect_point(const char* point_name, VkCommandBuffer cb,
                                     const AsagiriEffectTargetDesc* targets, uint32_t target_count);
/* Destroys every object the context owns. Called after asagiri_destroy joins the renderer threads. */
void asagiri_effects_shutdown(void);
/* The active submission slot of ctx, or NULL. Caller holds g_asagiri_effect_lock. */
AsagiriEffectSlot* asagiri_effects_active_slot(AsagiriEffectCtx* ctx);
/* View of a borrowed image, owned by the active submission slot. Caller holds g_asagiri_effect_lock. NULL on failure
   (logs). */
VkImageView asagiri_effects_view(AsagiriEffectCtx* ctx, VkImage image, VkFormat format, VkImageAspectFlags aspect);
/* Descriptor set from the active submission slot's pool. Caller holds g_asagiri_effect_lock. */
VkDescriptorSet asagiri_effects_desc_alloc(AsagiriEffectCtx* ctx, VkDescriptorSetLayout layout);
/* Copies size bytes into the active submission slot's mapped uniform ring. Caller holds g_asagiri_effect_lock. */
int asagiri_effects_ubo_write(AsagiriEffectCtx* ctx, const void* data, VkDeviceSize size, VkBuffer* out_buf,
                              VkDeviceSize* out_offset);

#ifdef SNX_ASAGIRI_EFFECTS_TEST
/* Test hook: -1 uses the real ao_prelit_ok gate, 0 and 1 override it. */
extern int g_asagiri_effects_prelit_override;
#endif

#endif
