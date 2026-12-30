/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Ambient occlusion with XeGTAO (GameTechDev/XeGTAO, MIT): the prefilter of the scene depth, the AO term and its
   edges, the denoise passes and the apply into the lit scene colour. The rules that decide when a frame has AO are in
   ao_math.h; this file owns the images, pipelines and descriptor sets. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nx/gpu/vk/ao.h"
#include "nx/gpu/vk/perf_shaders_4k.h"
#include "nx/gpu/vk/ao_math.h"
#include "nx/gpu/vk/bls.h"
#include "nx/gpu/vk/ao_spv.h"
#include "nx/gpu/vk/post_spv.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"

#define AO_GROUP 16 /* threads of each compute pass, one texel a thread */
#define AO_PIPELINE_COUNT 6 /* the pipelines of one set: prefilter, main, denoise, blur, apply and apply mask */
#define AO_LAYOUT_COUNT 5   /* the set and pipeline layouts: prefilter, main, denoise, blur and apply (both applies) */
#define AO_DEPTH_FORMAT VK_FORMAT_R32_SFLOAT
#define AO_AO_FORMAT VK_FORMAT_R8_UNORM
#define AO_RESOLVED_FORMAT VK_FORMAT_R8_UNORM /* the resolved AO the BLS lit programs sample */
#define AO_WHITE_SIZE 1u                       /* the 1 x 1 white image of a frame the AO does not own */
#define AO_LOG_EVERY 600u
#define AO_ORDER_LOG_DRAWS 32u   /* the draws kept for the lit-order log */
#define AO_ORDER_LOG_EVERY 1800u /* presents between two lit-order logs */
#define AO_ORDER_LOG_TIMES 4u    /* the lit-order logs of a session */

/* Why a frame has no AO. Each cause writes one line the first time and keeps a count. */
enum {
    AO_SKIP_NO_HOOK,
    AO_SKIP_NO_PROBE,
    AO_SKIP_DEPTH_LAYERS,
    AO_SKIP_NO_FORMAT,
    AO_SKIP_NO_FEATURE,
    AO_SKIP_CONSTANTS,
    AO_SKIP_SETUP,
    AO_SKIP_TARGET_MISMATCH,
    AO_SKIP_COUNT
};

typedef struct {
    VkImage img;
    VmaAllocation mem;
    VkFormat fmt;
    u32 w, h, levels;
    VkImageUsageFlags usage;
    VkImageLayout layout;
    VkImageView chain;              /* every level, for sampling */
    VkImageView mips[AO_DEPTH_MIPS]; /* one level each, for storage */
} AoImage;

/* One draw of the lit-order log: the hook's fields, the colour slot of the lit colour and its blend state. */
typedef struct {
    int pass;
    uint64_t program;
    int slot; /* the colour slot that is the lit colour */
    uint64_t depth;
    int depth_write;
    int hook; /* the first draw after the fire */
    AoBlend blend;
} AoLitDraw;

/* The lit draw's fog constants: bank 3 element 63 (C), bank 3 element 64 (e64), bank 1 element 2.x (the floor),
   bank 4 element 19 (e19) and bank 4 elements 12-15 (M). Column then component for M. */
typedef struct {
    float c[4];
    float e64[4];
    float e19[4];
    float m[4][4];
    float b1;
    int valid;
} AoFog;

/* The lit draw's G-buffer 0x2C normal: the surface, the world-to-view 3x3, the scale S and the size. Captured at the
   first lit draw; the main pass reads it in place of the depth normal. */
typedef struct {
    Surf* surface;
    float view[9]; /* ao_normal_view_matrix: row-major V, which a GLSL column-major mat3 reads transposed */
    float scale;
    u32 w, h;
    int valid;
} AoNormal;

/* The main pass's normal uniform at set 0 binding 4: a GLSL mat3 (std140: three columns of four words) and the info
   word. */
typedef struct {
    float view[3][4];
    float info[4]; /* x: the scale, y, z: the normal size, w: 1 when the capture is known */
} AoNormalUbo;
_Static_assert(sizeof(AoNormalUbo) == 64, "the normal uniform is 64 bytes");

/* The sampler, set layouts, pipeline layouts and pipelines of one AO pipeline bank: the legacy g_ao bank and each
   direct-path submission slot have one. */
typedef struct {
    VkSampler point;
    VkDescriptorSetLayout dsl_prefilter, dsl_main, dsl_denoise, dsl_blur, dsl_apply;
    VkPipelineLayout pl_prefilter, pl_main, pl_denoise, pl_blur, pl_apply;
    VkPipeline prefilter, main_pass, denoise, blur, apply, apply_mask, resolve;
    VkFormat apply_format;
} AoPipeBank;

/* One submission slot's direct-path AO images and pipelines, owned by AsagiriEffectSlot and destroyed directly at
   slot retire or shutdown. Replaced objects go on the retire list and stay alive until the slot is destroyed. */
struct AoDirectSlot {
    AoPipeBank pipes;
    AoImage depth_mips, ao, edges, denoised, resolved;
    AoImage* retired_images;
    u32 retired_image_count, retired_image_cap;
    VkPipeline* retired_pipes;
    u32 retired_pipe_count, retired_pipe_cap;
};

static struct {
    int active;      /* images exist for the settings of the last frame */
    int support;     /* -1 not asked, 0 not supported, 1 supported */
    u32 frame;       /* the frame of the hook state (0 before the first draw) */
    u32 ran_frame;    /* the frame the passes were recorded in */
    int prelit_tested; /* the frame's pre-lit ownership test ran */
    u32 owned_frame;  /* the frame the pre-lit AO owns, 0 none */
    int lit_writes;      /* the draws that write the lit colour at the G-buffer depth from the lit draw on */
    int bls_lit_writes;  /* the BLS host lit draws among them */
    u64 prelit_reason[AO_PRELIT_REASON_COUNT]; /* the reason of each frame's one pre-lit ownership test */
    u64 prelit_failed;   /* the pre-lit runs that returned 0 */
    u64 owned;           /* the frames the pre-lit AO owned */
    u64 mixed;           /* the owned frames with a mix of BLS and other lit writes */
    int mixed_said;      /* the one mixed-frame line of the session */
    int fired_said;
    AoLitDraw order[AO_ORDER_LOG_DRAWS]; /* the frame's draws on the lit colour, from its lit draw to the present */
    u32 order_count;          /* the draws kept in order */
    u32 order_all;            /* the draws on the lit colour, kept or not */
    int order_active;         /* the frame's lit draw is known */
    int order_fired;          /* a draw fired the hook: the present writes the list */
    int order_hook_pass;      /* the pass of the draw that fired the hook */
    int order_hook_pending;   /* the next kept draw comes after the fire */
    u32 order_times;          /* the lit-order logs written this session */
    int gbuffer_said; /* the one line of the frame's G-buffer draw */
    int lit_said;     /* the one line of the frame's lit draw */
    AoHook hook;
    AoPassKey last_pass;
    u32 pass_count;
    u64 skip[AO_SKIP_COUNT];
    u64 skip_said[AO_SKIP_COUNT];
    u64 frames;
    AoImage depth_mips, ao, edges, denoised, resolved, white;
    VkSampler white_sampler; /* the sampler of the 1 x 1 white image, made on first use and freed at vk_ao_free */
    AoPipeBank pipes;
    AoFog fog;
    int fog_said; /* the one line of a lit draw whose fog banks do not fit */
    int normal_said;         /* the one line of a lit draw whose G-buffer normal is not captured */
    const char* normal_why;  /* why the last normal capture failed; the fire's one line names it */
    int normal_ok_said;      /* the one line of the first lit draw whose G-buffer normal is captured */
    AoNormal normal;
} g_ao = {.support = -1, .pipes = {.apply_format = VK_FORMAT_UNDEFINED}};

/* the port passes' push block: AoConstants (ao_math.h) then the size word and the quality */
typedef struct {
    AoConstants consts;
    int32_t size[4];    /* x: 1 at half size; y, z: scene width and height */
    int32_t quality[4]; /* x: slices; y: steps; z, w: the AO area's origin x and y */
} AoPortPush;
_Static_assert(sizeof(AoPortPush) == 128, "the port passes' push is 128 bytes");

/* the denoise pass's push block: AoConstants then the final flag and the pass's blur beta */
typedef struct {
    AoConstants consts;
    int32_t final_pass;
    float denoise_beta;
} AoDenoisePush;
_Static_assert(sizeof(AoDenoisePush) == 104, "the denoise push is 104 bytes");

/* the wide blur's push block: 0 runs the horizontal pass, else the vertical one */
typedef struct {
    int32_t direction;
} AoBlurPush;
_Static_assert(sizeof(AoBlurPush) == 4, "the blur push is 4 bytes");

typedef struct {
    float depth[4];    /* DepthUnpackConsts x and y, the strength's power, 1 at half size */
    float size[4];     /* AO width, AO height, scene width, scene height */
    float viewport[4]; /* x, y: the AO area's origin in scene pixels */
    float area[4];     /* the AO area's x, y, width, height in AO pixels */
} AoApplyPush;
_Static_assert(sizeof(AoApplyPush) == 64, "the apply push is 64 bytes");

/* The apply's fog uniform buffer at set 0 binding 2: the same numbers, the scene viewport and the known flag. */
typedef struct {
    float c[4];
    float e64[4];
    float e19[4];
    float m[4][4];
    float viewport[4];
    float b1[4]; /* x: the floor; y: 1 when the factor is known */
} AoApplyFog;
_Static_assert(sizeof(AoApplyFog) == 144, "the apply fog uniform is 144 bytes");

/* The live AO strength, read the way ao_run and vk_ao_on read it. */
static float ao_strength_live(void) {
    float strength;
    __atomic_load((const float*)&g_settings.ao_strength, &strength, __ATOMIC_RELAXED);
    return strength;
}

int vk_ao_on(void) {
    const int mode = __atomic_load_n(&g_settings.ambient_occlusion, __ATOMIC_RELAXED);
    return ao_active(mode, ao_strength_live());
}

/* One line for a cause, the first time, and its count. The text is the cause's own, without a path or a log excerpt. */
static void ao_skip(int cause, const char* text) {
    g_ao.skip[cause]++;
    if (!g_ao.skip_said[cause]++) LOG("ao: %s; the AO is skipped (count %llu)\n", text, (unsigned long long)g_ao.skip[cause]);
}

/* The probe reads another scene colour or depth than the hook's: the passes would use other surfaces. One line holds
   both pairs of addresses and the count. */
static void ao_skip_target(const VkAoProbe* probe) {
    const int cause = AO_SKIP_TARGET_MISMATCH;
    g_ao.skip[cause]++;
    if (!g_ao.skip_said[cause]++)
        LOG("ao: the probe's colour %llx and depth %llx are not the hook's %llx and %llx; the AO is skipped (count "
            "%llu)\n",
            (unsigned long long)probe->scene->gva, (unsigned long long)probe->depth->gva,
            (unsigned long long)g_ao.hook.lit, (unsigned long long)g_ao.hook.depth,
            (unsigned long long)g_ao.skip[cause]);
}

/* The channel count of a Vulkan format, for the hook's lit test (3 or more marks a colour target that can be lit). */
static int ao_channels(VkFormat fmt) {
    switch (fmt) {
        case VK_FORMAT_R8_UNORM:
        case VK_FORMAT_R8_SNORM:
        case VK_FORMAT_R8_UINT:
        case VK_FORMAT_R8_SINT:
        case VK_FORMAT_R16_UNORM:
        case VK_FORMAT_R16_SFLOAT:
        case VK_FORMAT_R32_SFLOAT:
            return 1;
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R16G16_SFLOAT:
        case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R32G32_SFLOAT:
            return 2;
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
            return 3;
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_R16G16B16A16_SFLOAT:
        case VK_FORMAT_R16G16B16A16_UNORM:
        case VK_FORMAT_R32G32B32A32_SFLOAT:
            return 4;
        default:
            return 0;
    }
}

/* The depth write state of the draw, from the registers the census reads (the depth's read-only state is known
   later, at the stage's descriptor set, so the hook does not see it). */
static int ao_depth_writes(const GpuChannel* ch, const Surf* zt) {
    if (!zt || !ch) return 0;
    const u32* r = ch->r3d;
    return r[0x4BA] || (r[0x4E0] && ((r[0x4E7] & 0xFF) || (r[0x565] && (r[0x3D6] & 0xFF))));
}

static void ao_image_drop(AoImage* image) {
    for (u32 l = 0; l < image->levels && l < AO_DEPTH_MIPS; ++l)
        if (image->mips[l]) vk_defer_image(VK_NULL_HANDLE, VK_NULL_HANDLE, image->mips[l], VK_NULL_HANDLE);
    if (image->chain) vk_defer_image(VK_NULL_HANDLE, VK_NULL_HANDLE, image->chain, VK_NULL_HANDLE);
    if (image->img) vk_defer_image(image->img, image->mem, VK_NULL_HANDLE, VK_NULL_HANDLE);
    *image = (AoImage){0};
}

/* Destroys an image of a direct-path submission slot with direct Vulkan destroys. */
static void ao_image_drop_direct(AoImage* image) {
    for (u32 l = 0; l < image->levels && l < AO_DEPTH_MIPS; ++l)
        if (image->mips[l]) vkDestroyImageView(g_vk.dev, image->mips[l], NULL);
    if (image->chain) vkDestroyImageView(g_vk.dev, image->chain, NULL);
    if (image->img) vk_image_destroy(image->img, image->mem);
    *image = (AoImage){0};
}

/* Puts a replaced direct-path image on the slot's retire list: it stays alive until the slot is destroyed. On a missing
   allocation the image is leaked, never destroyed early. */
static void ao_direct_retire_image(struct AoDirectSlot* d, AoImage* image) {
    if (d->retired_image_count == d->retired_image_cap) {
        const u32 cap = d->retired_image_cap ? d->retired_image_cap * 2u : 8u;
        AoImage* grown = realloc(d->retired_images, cap * sizeof *grown);
        if (!grown) {
            LOG_LIMIT(1, "ao: no memory to retire the old direct image, it is leaked\n");
            *image = (AoImage){0};
            return;
        }
        d->retired_images = grown;
        d->retired_image_cap = cap;
    }
    d->retired_images[d->retired_image_count++] = *image;
    *image = (AoImage){0};
}

/* Puts a replaced direct-path pipeline on the slot's retire list: it stays alive until the slot is destroyed. On a
   missing allocation the pipeline is leaked, never destroyed early. */
static void ao_direct_retire_pipeline(struct AoDirectSlot* d, VkPipeline pipe) {
    if (!pipe) return;
    if (d->retired_pipe_count == d->retired_pipe_cap) {
        const u32 cap = d->retired_pipe_cap ? d->retired_pipe_cap * 2u : 8u;
        VkPipeline* grown = realloc(d->retired_pipes, cap * sizeof *grown);
        if (!grown) {
            LOG_LIMIT(1, "ao: no memory to retire the old direct pipeline, it is leaked\n");
            return;
        }
        d->retired_pipes = grown;
        d->retired_pipe_cap = cap;
    }
    d->retired_pipes[d->retired_pipe_count++] = pipe;
}

static void ao_image_drop_mode(AoImage* image, struct AoDirectSlot* direct) {
    if (direct) ao_direct_retire_image(direct, image);
    else ao_image_drop(image);
}

static int ao_image_ensure_usage_mode(AoImage* image, VkFormat fmt, u32 w, u32 h, u32 levels, VkImageUsageFlags usage,
                                      const char* what, struct AoDirectSlot* direct) {
    if (image->img && image->fmt == fmt && image->w == w && image->h == h && image->levels == levels &&
        image->usage == usage)
        return 1;
    ao_image_drop_mode(image, direct);
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = fmt,
                            .extent = {w, h, 1},
                            .mipLevels = levels,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = usage,
                            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    if (!vk_image_create(&ii, &image->img, &image->mem)) {
        LOG_LIMIT(1, "ao: no memory for the %ux%u %s image\n", w, h, what);
        return 0;
    }
    image->fmt = fmt;
    image->w = w;
    image->h = h;
    image->levels = levels;
    image->usage = usage;
    image->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageViewCreateInfo chain = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                   .image = image->img,
                                   .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                   .format = fmt,
                                   .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
    if (!VK_OK(vkCreateImageView(g_vk.dev, &chain, NULL, &image->chain))) {
        ao_image_drop_mode(image, direct);
        return 0;
    }
    for (u32 l = 0; l < levels && l < AO_DEPTH_MIPS; ++l) {
        VkImageViewCreateInfo one = chain;
        one.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, l, 1, 0, 1};
        if (!VK_OK(vkCreateImageView(g_vk.dev, &one, NULL, &image->mips[l]))) {
            ao_image_drop_mode(image, direct);
            return 0;
        }
    }
    return 1;
}

static int ao_image_ensure_usage(AoImage* image, VkFormat fmt, u32 w, u32 h, u32 levels, VkImageUsageFlags usage,
                                 const char* what) {
    return ao_image_ensure_usage_mode(image, fmt, w, h, levels, usage, what, NULL);
}

static int ao_direct_image_ensure_usage(struct AoDirectSlot* direct, AoImage* image, VkFormat fmt, u32 w, u32 h,
                                        u32 levels, VkImageUsageFlags usage, const char* what) {
    return ao_image_ensure_usage_mode(image, fmt, w, h, levels, usage, what, direct);
}

/* An image of the AO's own: storage and sampled, as the compute passes and the apply use it. */
static int ao_image_ensure(AoImage* image, VkFormat fmt, u32 w, u32 h, u32 levels, const char* what) {
    return ao_image_ensure_usage(image, fmt, w, h, levels, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 what);
}

static int ao_direct_image_ensure(struct AoDirectSlot* direct, AoImage* image, VkFormat fmt, u32 w, u32 h,
                                  u32 levels, const char* what) {
    return ao_direct_image_ensure_usage(direct, image, fmt, w, h, levels,
                                        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, what);
}

static void ao_images_drop(void) {
    AoImage* images[6] = {&g_ao.depth_mips, &g_ao.ao, &g_ao.edges, &g_ao.denoised, &g_ao.resolved, &g_ao.white};
    for (int i = 0; i < 6; ++i) ao_image_drop(images[i]);
    g_ao.active = 0;
}

/* The lit draw's fog constants from its fragment banks 3, 1 and 4. Each byte range must fit its bank. A missing or short
   bank leaves the factor unknown, so the apply keeps the AO as now; one line says why. */
static void ao_fog_capture(const GpuChannel* ch) {
    AoFog* fog = &g_ao.fog;
    *fog = (AoFog){0};
    if (!ch) return;
    const u64 bank3 = ch->cbind[ST_FS][3];
    const u64 bank1 = ch->cbind[ST_FS][1];
    const u64 bank4 = ch->cbind[ST_FS][4];
    const u32 size3 = ch->cbind_size[ST_FS][3];
    const u32 size1 = ch->cbind_size[ST_FS][1];
    const u32 size4 = ch->cbind_size[ST_FS][4];
    const char* why = NULL;
    if (!bank3 || size3 < 1040u) why = "bank 3 is missing or shorter than element 64";
    else if (!bank1 || size1 < 36u) why = "bank 1 is missing or shorter than element 2";
    else if (!bank4 || size4 < 320u) why = "bank 4 is missing or shorter than element 19";
    if (why) {
        if (!g_ao.fog_said++) LOG("ao: the lit draw's fog factor is not known: %s; the AO keeps its value\n", why);
        return;
    }
    for (int i = 0; i < 4; ++i) {
        fog->c[i] = vk_gmem_f32(bank3 + 1008u + 4u * (u64)i);
        fog->e64[i] = vk_gmem_f32(bank3 + 1024u + 4u * (u64)i);
        fog->e19[i] = vk_gmem_f32(bank4 + 304u + 4u * (u64)i);
    }
    fog->b1 = vk_gmem_f32(bank1 + 32u);
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            fog->m[col][row] = vk_gmem_f32(bank4 + 192u + 16u * (u64)col + 4u * (u64)row);
    fog->valid = 1;
}

/* Fills the apply's fog uniform once per frame into the frame's staging range. A viewport with no area leaves the
   factor unknown. */
static void ao_fog_fill(const VkAoProbe* probe, AoApplyFog* out) {
    *out = (AoApplyFog){0};
    if (g_ao.fog.valid) {
        memcpy(out->c, g_ao.fog.c, sizeof out->c);
        memcpy(out->e64, g_ao.fog.e64, sizeof out->e64);
        memcpy(out->e19, g_ao.fog.e19, sizeof out->e19);
        memcpy(out->m, g_ao.fog.m, sizeof out->m);
        out->b1[0] = g_ao.fog.b1;
        if (probe->viewport[2] != 0.0f && probe->viewport[3] != 0.0f) {
            memcpy(out->viewport, probe->viewport, sizeof out->viewport);
            out->b1[1] = 1.0f;
        } else if (!g_ao.fog_said++) {
            LOG("ao: the lit draw's fog factor is not known: the scene viewport has no area; the AO keeps its value\n");
        }
    }
}

/* The lit draw's G-buffer normal and its world-to-view matrix from bank 1 and bank 4, captured once a frame at the
   first lit draw that binds the 0x2C surface. A missing bank, slot or scale, or a singular projection, leaves it
   unknown and the main pass keeps the depth normal. */
static void ao_normal_capture(GpuChannel* ch, const VkSh* fs0) {
    AoNormal* normal = &g_ao.normal;
    *normal = (AoNormal){0};
    const u64 bank1 = ch ? ch->cbind[ST_FS][1] : 0;
    const u32 size1 = ch ? ch->cbind_size[ST_FS][1] : 0;
    const u64 bank4 = ch ? ch->cbind[ST_FS][4] : 0;
    const u32 size4 = ch ? ch->cbind_size[ST_FS][4] : 0;
    Surf* surface = NULL;
    float vp[16], p[16], scale = 0.0f;
    const char* why = NULL;
    if (!ch || !fs0) {
        why = "no channel or fragment program";
    } else if (!bank1 || size1 < 4u) {
        why = "bank 1 is missing or shorter than 4 bytes";
    } else if (!bank4 || size4 < 0xC0u) {
        why = "bank 4 is missing or shorter than 0xC0 bytes";
    } else if (!(surface = vk_tex_slot_surface(ch, fs0, 0x2Cu))) {
        why = "no 0x2C surface in the fragment's slots";
    } else {
        for (int i = 0; i < 16; i++) {
            vp[i] = vk_gmem_f32(bank4 + 4u * (u64)i);
            p[i] = vk_gmem_f32(bank4 + 0x80u + 4u * (u64)i);
        }
        if (!ao_normal_view_matrix(vp, p, normal->view)) {
            why = "the projection's 3x3 is singular";
        } else {
            scale = vk_gmem_f32(bank1);
            if (!isfinite(scale) || scale == 0.0f) why = "the scale is not finite or zero";
        }
    }
    if (why) {
        g_ao.normal_why = why;
        return;
    }
    normal->scale = scale;
    normal->surface = surface;
    normal->w = surface->w;
    normal->h = surface->h;
    normal->valid = 1;
    if (!g_ao.normal_ok_said++)
        LOG("ao: the lit draw's G-buffer normal is known: surface %llx, %ux%u, scale %g\n",
            (unsigned long long)surface->gva, surface->w, surface->h, scale);
}

/* Fills the normal uniform once a frame into the frame's staging range. A failed capture writes the zeroed uniform,
   whose w = 0 keeps the main pass on the depth normal. */
static void ao_normal_ubo_fill(AoNormalUbo* out) {
    *out = (AoNormalUbo){0};
    if (g_ao.normal.valid) {
        for (int c = 0; c < 3; c++) {
            out->view[c][0] = g_ao.normal.view[3 * c + 0];
            out->view[c][1] = g_ao.normal.view[3 * c + 1];
            out->view[c][2] = g_ao.normal.view[3 * c + 2];
        }
        out->info[0] = g_ao.normal.scale;
        out->info[1] = (float)g_ao.normal.w;
        out->info[2] = (float)g_ao.normal.h;
        out->info[3] = 1.0f;
    }
}

static VkDescriptorSetLayout ao_dsl_make(const VkDescriptorType* types, u32 n) {
    VkDescriptorSetLayoutBinding b[6];
    for (u32 i = 0; i < n; ++i)
        b[i] = (VkDescriptorSetLayoutBinding){i, types[i], 1, VK_SHADER_STAGE_ALL, NULL};
    VkDescriptorSetLayoutCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = n, .pBindings = b};
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    if (!VK_OK(vkCreateDescriptorSetLayout(g_vk.dev, &ci, NULL, &dsl))) return VK_NULL_HANDLE;
    return dsl;
}

static VkPipelineLayout ao_pl_make(VkDescriptorSetLayout dsl, VkShaderStageFlags stage, u32 push) {
    VkPushConstantRange range = {stage, 0, push};
    VkPipelineLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = 1,
                                     .pSetLayouts = &dsl,
                                     .pushConstantRangeCount = 1,
                                     .pPushConstantRanges = &range};
    VkPipelineLayout pl = VK_NULL_HANDLE;
    if (!VK_OK(vkCreatePipelineLayout(g_vk.dev, &ci, NULL, &pl))) return VK_NULL_HANDLE;
    return pl;
}

static VkPipeline ao_compute_make(VkPipelineLayout pl, const u32* spv, u64 size) {
    VkShaderModule module = vk_module_spv(spv, (size_t)(size / 4));
    if (!module) return VK_NULL_HANDLE;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                                .module = module,
                                                .pName = "main"},
                                      .layout = pl};
    VkPipeline pipe = VK_NULL_HANDLE;
    if (spv == xegtao_main_spv) ci.stage.pSpecializationInfo = vk_shaders_4k(PERF_4K_MAIN);
    if (spv == xegtao_denoise_spv || spv == ao_blur_spv)
        ci.stage.pSpecializationInfo = vk_shaders_4k(PERF_4K_FILTER);
    if (!VK_OK(vkCreateComputePipelines(g_vk.dev, vk_pipeline_cache(), 1, &ci, NULL, &pipe))) pipe = VK_NULL_HANDLE;
    vkDestroyShaderModule(g_vk.dev, module, NULL);
    return pipe;
}

/* A full-screen fragment pass over a target: the apply blends the target with the fragment's value (source factor
   ZERO, destination factor SRC_COLOR) and keeps the alpha; the mask and the resolve write in place with no blend. */
static VkPipeline ao_frag_make(VkPipelineLayout pl, VkFormat fmt, VkBool32 blend, VkColorComponentFlags write_mask,
                               const u32* fspv, u64 fspv_size) {
    VkPipelineShaderStageCreateInfo st[2] = {{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                              .stage = VK_SHADER_STAGE_VERTEX_BIT,
                                              .pName = "main"},
                                             {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                              .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                                              .pName = "main"}};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vp = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .polygonMode = VK_POLYGON_MODE_FILL,
                                                 .cullMode = VK_CULL_MODE_NONE,
                                                 .lineWidth = 1};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState ba = {.blendEnable = blend,
                                              .srcColorBlendFactor = VK_BLEND_FACTOR_ZERO,
                                              .dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR,
                                              .colorBlendOp = VK_BLEND_OP_ADD,
                                              .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
                                              .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                              .alphaBlendOp = VK_BLEND_OP_ADD,
                                              .colorWriteMask = write_mask};
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = 1,
                                              .pAttachments = &ba};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyn};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                        .colorAttachmentCount = 1,
                                        .pColorAttachmentFormats = &fmt};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &ri,
                                       .stageCount = 2,
                                       .pStages = st,
                                       .pVertexInputState = &vi,
                                       .pInputAssemblyState = &ia,
                                       .pViewportState = &vp,
                                       .pRasterizationState = &rs,
                                       .pMultisampleState = &ms,
                                       .pColorBlendState = &cb,
                                       .pDynamicState = &ds,
                                       .layout = pl};
    VkShaderModule vs = vk_module_spv(post_vs_spv, (size_t)(post_vs_spv_size / 4));
    VkShaderModule fs = vk_module_spv(fspv, (size_t)(fspv_size / 4));
    st[0].module = vs;
    st[1].module = fs;
    st[1].pSpecializationInfo = vk_shaders_4k(PERF_4K_FRAGMENT);
    VkPipeline pipe = VK_NULL_HANDLE;
    if (vs && fs && !VK_OK(vkCreateGraphicsPipelines(g_vk.dev, vk_pipeline_cache(), 1, &ci, NULL, &pipe)))
        pipe = VK_NULL_HANDLE;
    if (vs) vkDestroyShaderModule(g_vk.dev, vs, NULL);
    if (fs) vkDestroyShaderModule(g_vk.dev, fs, NULL);
    return pipe;
}

/* The pipelines with the layouts and set layouts they use, made in one call so that a failure leaves none. */
typedef struct {
    VkDescriptorSetLayout dsl[AO_PIPELINE_COUNT];
    VkPipelineLayout pl[AO_PIPELINE_COUNT];
    VkPipeline pipe[AO_PIPELINE_COUNT];
} AoPipeSet;

/* Destroys what a failed make left. Nothing was bound yet, so no recorded frame uses them. */
static void ao_pipe_set_drop(AoPipeSet* set) {
    for (int i = 0; i < AO_PIPELINE_COUNT; ++i) {
        if (set->pipe[i]) vkDestroyPipeline(g_vk.dev, set->pipe[i], NULL);
        if (set->pl[i]) vkDestroyPipelineLayout(g_vk.dev, set->pl[i], NULL);
        if (set->dsl[i]) vkDestroyDescriptorSetLayout(g_vk.dev, set->dsl[i], NULL);
    }
    *set = (AoPipeSet){0};
}

/* A pipeline that a recorded frame may still use: destroyed after the frames in flight, as the renderer defers its
   images. */
static void ao_pipeline_retire(VkPipeline pipe) {
    if (!pipe) return;
    VkPipeline* hold = malloc(sizeof *hold);
    if (!hold) {
        /* the pipeline can still be in use; a leak on an out-of-memory path is safe, an early destroy is not */
        LOG_LIMIT(1, "ao: no memory to retire the old pipeline, it is leaked\n");
        return;
    }
    *hold = pipe;
    vk_defer_call(vk_defer_pipeline_destroy, hold);
}

/* The sampler, the set layouts and the pipeline layouts a recorded frame may still use: destroyed after the frames
   in flight. */
typedef struct {
    VkSampler sampler;
    VkDescriptorSetLayout dsl[AO_LAYOUT_COUNT];
    VkPipelineLayout pl[AO_LAYOUT_COUNT];
} AoHold;

static void ao_hold_destroy(AoHold* hold) {
    for (int i = 0; i < AO_LAYOUT_COUNT; ++i) {
        if (hold->pl[i]) vkDestroyPipelineLayout(g_vk.dev, hold->pl[i], NULL);
        if (hold->dsl[i]) vkDestroyDescriptorSetLayout(g_vk.dev, hold->dsl[i], NULL);
    }
    if (hold->sampler) vkDestroySampler(g_vk.dev, hold->sampler, NULL);
}

static void ao_hold_destroy_deferred(void* arg) {
    AoHold* hold = arg;
    ao_hold_destroy(hold);
    free(hold);
}

/* Releases the pipelines, the layouts and the sampler; the next enable makes them again. */
static void ao_objects_drop(void) {
    if (!g_ao.pipes.point && !g_ao.pipes.dsl_prefilter && !g_ao.pipes.pl_prefilter && !g_ao.pipes.prefilter) return;
    AoHold* hold = malloc(sizeof *hold);
    if (!hold) {
        LOG_LIMIT(1, "ao: no memory for the deferred drop, the drop is deferred to the next call\n");
        return;
    }
    ao_pipeline_retire(g_ao.pipes.prefilter);
    ao_pipeline_retire(g_ao.pipes.main_pass);
    ao_pipeline_retire(g_ao.pipes.denoise);
    ao_pipeline_retire(g_ao.pipes.blur);
    ao_pipeline_retire(g_ao.pipes.apply);
    ao_pipeline_retire(g_ao.pipes.apply_mask);
    ao_pipeline_retire(g_ao.pipes.resolve);
    g_ao.pipes.prefilter = g_ao.pipes.main_pass = g_ao.pipes.denoise = g_ao.pipes.blur = g_ao.pipes.apply = g_ao.pipes.apply_mask = VK_NULL_HANDLE;
    g_ao.pipes.resolve = VK_NULL_HANDLE;
    g_ao.pipes.apply_format = VK_FORMAT_UNDEFINED;
    *hold = (AoHold){.sampler = g_ao.pipes.point,
                     .dsl = {g_ao.pipes.dsl_prefilter, g_ao.pipes.dsl_main, g_ao.pipes.dsl_denoise, g_ao.pipes.dsl_blur, g_ao.pipes.dsl_apply},
                     .pl = {g_ao.pipes.pl_prefilter, g_ao.pipes.pl_main, g_ao.pipes.pl_denoise, g_ao.pipes.pl_blur, g_ao.pipes.pl_apply}};
    g_ao.pipes.point = VK_NULL_HANDLE;
    g_ao.pipes.dsl_prefilter = g_ao.pipes.dsl_main = g_ao.pipes.dsl_denoise = g_ao.pipes.dsl_blur = g_ao.pipes.dsl_apply = VK_NULL_HANDLE;
    g_ao.pipes.pl_prefilter = g_ao.pipes.pl_main = g_ao.pipes.pl_denoise = g_ao.pipes.pl_blur = g_ao.pipes.pl_apply = VK_NULL_HANDLE;
    vk_defer_call(ao_hold_destroy_deferred, hold);
}

static int ao_pipe_bank_ensure(AoPipeBank* b, VkFormat scene_format, struct AoDirectSlot* direct) {
    if (!b->point) {
        VkSamplerCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                   .magFilter = VK_FILTER_NEAREST,
                                   .minFilter = VK_FILTER_NEAREST,
                                   .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                                   .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                   .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                   .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                   .minLod = 0.0f,
                                   .maxLod = (float)AO_DEPTH_MIPS};
        if (!VK_OK(vkCreateSampler(g_vk.dev, &sci, NULL, &b->point))) b->point = VK_NULL_HANDLE;
        if (!b->point) return 0;
    }
    if (!b->prefilter) {
        const VkDescriptorType prefilter[6] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                               VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                               VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
        const VkDescriptorType main_types[5] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
        const VkDescriptorType denoise_types[3] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                   VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                   VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
        const VkDescriptorType blur_types[3] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
        const VkDescriptorType apply_types[4] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                 VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
        AoPipeSet made = {0};
        made.dsl[0] = ao_dsl_make(prefilter, 6);
        made.dsl[1] = ao_dsl_make(main_types, 5);
        made.dsl[2] = ao_dsl_make(denoise_types, 3);
        made.dsl[3] = ao_dsl_make(apply_types, 4);
        made.dsl[4] = ao_dsl_make(blur_types, 3);
        if (!made.dsl[0] || !made.dsl[1] || !made.dsl[2] || !made.dsl[3] || !made.dsl[4]) {
            ao_pipe_set_drop(&made);
            return 0;
        }
        made.pl[0] = ao_pl_make(made.dsl[0], VK_SHADER_STAGE_COMPUTE_BIT, sizeof(AoPortPush));
        made.pl[1] = ao_pl_make(made.dsl[1], VK_SHADER_STAGE_COMPUTE_BIT, sizeof(AoPortPush));
        made.pl[2] = ao_pl_make(made.dsl[2], VK_SHADER_STAGE_COMPUTE_BIT, sizeof(AoDenoisePush));
        made.pl[3] = ao_pl_make(made.dsl[3], VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(AoApplyPush));
        made.pl[4] = ao_pl_make(made.dsl[4], VK_SHADER_STAGE_COMPUTE_BIT, sizeof(AoBlurPush));
        if (!made.pl[0] || !made.pl[1] || !made.pl[2] || !made.pl[3] || !made.pl[4]) {
            ao_pipe_set_drop(&made);
            return 0;
        }
        made.pipe[0] = ao_compute_make(made.pl[0], xegtao_prefilter_spv, xegtao_prefilter_spv_size);
        made.pipe[1] = ao_compute_make(made.pl[1], xegtao_main_spv, xegtao_main_spv_size);
        made.pipe[2] = ao_compute_make(made.pl[2], xegtao_denoise_spv, xegtao_denoise_spv_size);
        made.pipe[3] = ao_frag_make(made.pl[3], scene_format, VK_TRUE, 0xF, ao_apply_spv, ao_apply_spv_size);
        made.pipe[4] = ao_frag_make(made.pl[3], scene_format, VK_FALSE, 0x7, ao_apply_spv, ao_apply_spv_size);
        made.pipe[5] = ao_compute_make(made.pl[4], ao_blur_spv, ao_blur_spv_size);
        if (!made.pipe[0] || !made.pipe[1] || !made.pipe[2] || !made.pipe[3] || !made.pipe[4] || !made.pipe[5]) {
            ao_pipe_set_drop(&made);
            return 0;
        }
        VkPipeline resolve = ao_frag_make(made.pl[3], AO_RESOLVED_FORMAT, VK_FALSE, VK_COLOR_COMPONENT_R_BIT,
                                          ao_resolve_spv, ao_resolve_spv_size);
        if (!resolve) {
            ao_pipe_set_drop(&made);
            return 0;
        }
        b->dsl_prefilter = made.dsl[0];
        b->dsl_main = made.dsl[1];
        b->dsl_denoise = made.dsl[2];
        b->dsl_blur = made.dsl[4];
        b->dsl_apply = made.dsl[3];
        b->pl_prefilter = made.pl[0];
        b->pl_main = made.pl[1];
        b->pl_denoise = made.pl[2];
        b->pl_blur = made.pl[4];
        b->pl_apply = made.pl[3];
        b->prefilter = made.pipe[0];
        b->main_pass = made.pipe[1];
        b->denoise = made.pipe[2];
        b->blur = made.pipe[5];
        b->apply = made.pipe[3];
        b->apply_mask = made.pipe[4];
        b->resolve = resolve;
        b->apply_format = scene_format;
    }
    if (b->apply_format != scene_format) {
        VkPipeline apply = ao_frag_make(b->pl_apply, scene_format, VK_TRUE, 0xF, ao_apply_spv, ao_apply_spv_size);
        VkPipeline mask = ao_frag_make(b->pl_apply, scene_format, VK_FALSE, 0x7, ao_apply_spv, ao_apply_spv_size);
        if (!apply || !mask) {
            if (direct) {
                ao_direct_retire_pipeline(direct, apply);
                ao_direct_retire_pipeline(direct, mask);
            } else {
                if (apply) vkDestroyPipeline(g_vk.dev, apply, NULL);
                if (mask) vkDestroyPipeline(g_vk.dev, mask, NULL);
            }
            return 0;
        }
        if (direct) {
            ao_direct_retire_pipeline(direct, b->apply);
            ao_direct_retire_pipeline(direct, b->apply_mask);
        } else {
            ao_pipeline_retire(b->apply);
            ao_pipeline_retire(b->apply_mask);
        }
        b->apply = apply;
        b->apply_mask = mask;
        b->apply_format = scene_format;
    }
    return 1;
}

static int ao_pipelines(VkFormat scene_format) { return ao_pipe_bank_ensure(&g_ao.pipes, scene_format, NULL); }
/* The device's features and formats. One answer for the session: a missing one keeps the AO off, with one line. */
static int ao_supported(VkFormat scene_format) {
    if (g_ao.support == 0) return 0;
    if (g_ao.support == 1) return 1;
    if (!g_vk.feat.shaderStorageImageExtendedFormats) {
        g_ao.support = 0;
        ao_skip(AO_SKIP_NO_FEATURE, "the device does not enable shaderStorageImageExtendedFormats");
        return 0;
    }
    const VkFormat formats[2] = {AO_DEPTH_FORMAT, AO_AO_FORMAT};
    for (int i = 0; i < 2; ++i) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(g_vk.phys, formats[i], &props);
        if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
            g_ao.support = 0;
            char why[96];
            snprintf(why, sizeof why, "format %d is no storage image", (int)formats[i]);
            ao_skip(AO_SKIP_NO_FORMAT, why);
            return 0;
        }
    }
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(g_vk.phys, scene_format, &props);
    if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) {
        g_ao.support = 0;
        char why[96];
        snprintf(why, sizeof why, "the scene colour's format %d cannot blend", (int)scene_format);
        ao_skip(AO_SKIP_NO_FORMAT, why);
        return 0;
    }
    g_ao.support = 1;
    return 1;
}

static VkDescriptorSet ao_set_make(VkDescriptorSetLayout dsl) { return vk_desc_alloc(dsl); }

/* Writes n image bindings into a fresh set; sampled ones read, the rest are storage images. */
static void ao_set_write_sampler(VkDescriptorSet set, const VkDescriptorType* types, const VkImageView* views, u32 n,
                                 VkSampler sampler) {
    VkDescriptorImageInfo di[6];
    VkWriteDescriptorSet wr[6];
    for (u32 i = 0; i < n; ++i) {
        const int sampled = types[i] == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        di[i] = (VkDescriptorImageInfo){sampled ? sampler : VK_NULL_HANDLE, views[i],
                                        sampled ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL};
        wr[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                       .dstSet = set,
                                       .dstBinding = i,
                                       .descriptorCount = 1,
                                       .descriptorType = types[i],
                                       .pImageInfo = &di[i]};
    }
    vkUpdateDescriptorSets(g_vk.dev, n, wr, 0, NULL);
}

static void ao_set_write(VkDescriptorSet set, const VkDescriptorType* types, const VkImageView* views, u32 n) {
    ao_set_write_sampler(set, types, views, n, g_ao.pipes.point);
}

static void ao_use_storage(VkCommandBuffer cb, AoImage* image) {
    if (image->layout == VK_IMAGE_LAYOUT_GENERAL) return;
    vk_barrier(cb, image->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
               image->layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT, image->layout,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
               VK_IMAGE_LAYOUT_GENERAL);
    image->layout = VK_IMAGE_LAYOUT_GENERAL;
}

static void ao_use_sampled(VkCommandBuffer cb, AoImage* image, VkPipelineStageFlags2 stage) {
    if (image->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return;
    vk_barrier(cb, image->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
               image->layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT, image->layout, stage,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

/* The resolve's target: the host image as a colour attachment. */
static void ao_use_color_attachment(VkCommandBuffer cb, AoImage* image) {
    if (image->layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) return;
    vk_barrier(cb, image->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
               image->layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT, image->layout,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    image->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

/* The 1 x 1 white image a BLS lit draw samples when the AO does not own the frame: made once, then sampled as it is.
   Its sampler lives for the process, so that the image and its clear are made once. The clear ends any open render
   pass first, as vk_surf_use does, so that it is recorded outside a pass. */
static int ao_white_ensure(VkCommandBuffer cb) {
    if (!g_ao.white_sampler) {
        VkSamplerCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                   .magFilter = VK_FILTER_NEAREST,
                                   .minFilter = VK_FILTER_NEAREST,
                                   .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                                   .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                   .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                   .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                   .minLod = 0.0f,
                                   .maxLod = 0.0f};
        if (!VK_OK(vkCreateSampler(g_vk.dev, &sci, NULL, &g_ao.white_sampler))) {
            g_ao.white_sampler = VK_NULL_HANDLE;
            return 0;
        }
    }
    if (g_ao.white.img && g_ao.white.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return 1;
    if (!ao_image_ensure_usage(&g_ao.white, AO_RESOLVED_FORMAT, AO_WHITE_SIZE, AO_WHITE_SIZE, 1,
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, "white"))
        return 0;
    /* The set's build is before the draw's own pass begins (render.c:3754, 3793 and 4118), but an earlier draw's pass
       can still be open, so it ends here before the barrier and the clear like vk_surf_use (surface.c:185). */
    vk_render_end();
    vk_barrier(cb, g_ao.white.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
               VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    g_ao.white.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    const VkClearColorValue one = {.float32 = {1.0f, 1.0f, 1.0f, 1.0f}};
    const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    rec_CmdClearColorImage(cb, g_ao.white.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1, &range);
    vk_barrier(cb, g_ao.white.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_ao.white.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return 1;
}

static void ao_dispatch(VkCommandBuffer cb, VkPipeline pipe, VkPipelineLayout pl, VkDescriptorSet set, const void* push,
                        u32 push_size, int w, int h) {
    rec_CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    rec_CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, NULL);
    rec_CmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, push_size, push);
    rec_CmdDispatch(cb, (u32)ao_groups(w, AO_GROUP), (u32)ao_groups(h, AO_GROUP), 1);
}

/* The passes, in the design's order, then the apply into the scene colour. The caller ended the game's pass. */
static int ao_record(const VkAoProbe* probe, int aw, int ah, int half, const AoConstants* consts, const AoQuality* q,
                     int mode) {
    Surf* scene = (Surf*)probe->scene;
    Surf* depth = (Surf*)probe->depth;
    const int debug_mask = ao_debug_mask(__atomic_load_n(&g_settings.ao_debug_view, __ATOMIC_RELAXED));
    const VkComponentMapping identity = {0};
    const VkImageView depth_view = vk_tex_view(depth, VK_IMAGE_VIEW_TYPE_2D, 0, &identity, 0);
    if (!depth_view) {
        ao_skip(AO_SKIP_SETUP, "no view of the scene depth");
        return 0;
    }
    const int origin_x = probe->use_area ? probe->area_x : 0;
    const int origin_y = probe->use_area ? probe->area_y : 0;
    VkCommandBuffer cb = vk_cmd();
    vk_surf_use(cb, depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    AoPortPush push = {.consts = *consts};
    push.size[0] = half;
    push.size[1] = (int)scene->sw;
    push.size[2] = (int)scene->sh;
    push.quality[0] = q->slices;
    push.quality[1] = q->steps;
    push.quality[2] = origin_x;
    push.quality[3] = origin_y;
    /* 1. the prefilter */
    ao_use_storage(cb, &g_ao.depth_mips);
    const VkDescriptorType prefilter[6] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                           VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                           VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    const VkImageView prefilter_views[6] = {depth_view,           g_ao.depth_mips.mips[0], g_ao.depth_mips.mips[1],
                                            g_ao.depth_mips.mips[2], g_ao.depth_mips.mips[3], g_ao.depth_mips.mips[4]};
    VkDescriptorSet set = ao_set_make(g_ao.pipes.dsl_prefilter);
    if (!set) return 0;
    ao_set_write(set, prefilter, prefilter_views, 6);
    ao_dispatch(cb, g_ao.pipes.prefilter, g_ao.pipes.pl_prefilter, set, &push, sizeof push, aw, ah);
    /* 2. the main pass: the depth mips, the AO and edges images, the lit draw's G-buffer normal and its uniform */
    ao_use_sampled(cb, &g_ao.depth_mips, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    ao_use_storage(cb, &g_ao.ao);
    ao_use_storage(cb, &g_ao.edges);
    VkImageView normal_view = depth_view;
    if (g_ao.normal.valid && g_ao.normal.surface) {
        vk_surf_use(cb, g_ao.normal.surface, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        normal_view = vk_tex_view(g_ao.normal.surface, VK_IMAGE_VIEW_TYPE_2D, 0, &identity, 0);
        if (!normal_view) {
            normal_view = depth_view;
            g_ao.normal.valid = 0; /* the uniform then keeps the main pass on the depth normal */
        }
    }
    const VkDescriptorType main_types[5] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
    const VkImageView main_views[4] = {g_ao.depth_mips.chain, g_ao.ao.mips[0], g_ao.edges.mips[0], normal_view};
    set = ao_set_make(g_ao.pipes.dsl_main);
    if (!set) return 0;
    ao_set_write(set, main_types, main_views, 4);
    VkBuffer normal_buf;
    u64 normal_off;
    u8* normal_bytes = vk_stage(sizeof(AoNormalUbo), vk_stage_align(), &normal_buf, &normal_off);
    if (!normal_bytes) {
        ao_skip(AO_SKIP_SETUP, "the normal uniform buffer could not be staged");
        return 0;
    }
    ao_normal_ubo_fill((AoNormalUbo*)normal_bytes);
    vk_set_write_ubo(set, 4, normal_buf, normal_off, sizeof(AoNormalUbo));
    ao_dispatch(cb, g_ao.pipes.main_pass, g_ao.pipes.pl_main, set, &push, sizeof push, aw, ah);
    /* 3. the denoise: ping-pong between the AO and denoised images, the last pass writes denoised */
    ao_use_sampled(cb, &g_ao.edges, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    const VkDescriptorType denoise_types[3] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    for (int pass = 0; pass < AO_DENOISE_PASSES; ++pass) {
        AoImage* in = pass % 2 == 0 ? &g_ao.ao : &g_ao.denoised;
        AoImage* out = pass % 2 == 0 ? &g_ao.denoised : &g_ao.ao;
        ao_use_sampled(cb, in, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        ao_use_storage(cb, out);
        const VkImageView denoise_views[3] = {in->mips[0], g_ao.edges.mips[0], out->mips[0]};
        set = ao_set_make(g_ao.pipes.dsl_denoise);
        if (!set) return 0;
        ao_set_write(set, denoise_types, denoise_views, 3);
        const int final = ao_denoise_final(pass);
        AoDenoisePush dp = {.consts = *consts, .final_pass = final,
                            .denoise_beta = ao_denoise_beta(consts->DenoiseBlurBeta, final)};
        ao_dispatch(cb, g_ao.pipes.denoise, g_ao.pipes.pl_denoise, set, &dp, sizeof dp, aw, ah);
    }
    /* 4. the wide blur after the denoise: horizontal into ao, then vertical into denoised, a 7-tap depth-stopped
       Gaussian */
    const VkDescriptorType blur_types[3] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    for (int dir = 0; dir < 2; ++dir) {
        AoImage* in = dir == 0 ? &g_ao.denoised : &g_ao.ao;
        AoImage* out = dir == 0 ? &g_ao.ao : &g_ao.denoised;
        ao_use_sampled(cb, in, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        ao_use_sampled(cb, &g_ao.depth_mips, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        ao_use_storage(cb, out);
        const VkImageView blur_views[3] = {in->mips[0], g_ao.depth_mips.mips[0], out->mips[0]};
        set = ao_set_make(g_ao.pipes.dsl_blur);
        if (!set) return 0;
        ao_set_write(set, blur_types, blur_views, 3);
        const AoBlurPush bp = {.direction = dir};
        ao_dispatch(cb, g_ao.pipes.blur, g_ao.pipes.pl_blur, set, &bp, sizeof bp, aw, ah);
    }
    const VkDescriptorType apply_types[4] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                             VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
    const VkImageView apply_views[3] = {g_ao.denoised.mips[0], depth_view, g_ao.depth_mips.mips[0]};
    if (mode == AO_RUN_PRELIT) {
        /* 5. the resolve into the host image at the scene's size: no blend, the area at its origin, 1 outside it */
        ao_use_sampled(cb, &g_ao.denoised, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        vk_barrier(cb, g_ao.depth_mips.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                   VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        ao_use_color_attachment(cb, &g_ao.resolved);
        const int area_w = probe->use_area ? probe->area_w : (int)scene->sw;
        const int area_h = probe->use_area ? probe->area_h : (int)scene->sh;
        AoApplyPush rp = {0};
        rp.depth[0] = consts->DepthUnpackConsts[0];
        rp.depth[1] = consts->DepthUnpackConsts[1];
        rp.depth[2] = consts->FinalValuePower;
        rp.depth[3] = (float)half;
        rp.size[0] = (float)aw;
        rp.size[1] = (float)ah;
        rp.size[2] = (float)scene->sw;
        rp.size[3] = (float)scene->sh;
        rp.viewport[0] = (float)origin_x;
        rp.viewport[1] = (float)origin_y;
        rp.area[0] = (float)origin_x;
        rp.area[1] = (float)origin_y;
        rp.area[2] = (float)area_w;
        rp.area[3] = (float)area_h;
        set = ao_set_make(g_ao.pipes.dsl_apply);
        if (!set) return 0;
        ao_set_write(set, apply_types, apply_views, 3);
        VkBuffer rfog_buf;
        u64 rfog_off;
        u8* rfog_bytes = vk_stage(sizeof(AoApplyFog), vk_stage_align(), &rfog_buf, &rfog_off);
        if (!rfog_bytes) {
            ao_skip(AO_SKIP_SETUP, "the fog uniform buffer could not be staged");
            return 0;
        }
        ao_fog_fill(probe, (AoApplyFog*)rfog_bytes);
        vk_set_write_ubo(set, 3, rfog_buf, rfog_off, sizeof(AoApplyFog));
        VkRenderingAttachmentInfo rat = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                         .imageView = g_ao.resolved.mips[0],
                                         .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                         .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                         .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        VkRect2D rsc = {{0, 0}, {scene->sw, scene->sh}};
        VkRenderingInfo rri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                               .renderArea = rsc,
                               .layerCount = 1,
                               .colorAttachmentCount = 1,
                               .pColorAttachments = &rat};
        VkViewport rvp = {0, 0, (float)scene->sw, (float)scene->sh, 0, 1};
        rec_CmdBeginRendering(cb, &rri);
        vk_render_forget_state();
        rec_CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_ao.pipes.resolve);
        rec_CmdSetViewport(cb, 0, 1, &rvp);
        rec_CmdSetScissor(cb, 0, 1, &rsc);
        rec_CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_ao.pipes.pl_apply, 0, 1, &set, 0, NULL);
        rec_CmdPushConstants(cb, g_ao.pipes.pl_apply, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
        rec_CmdDraw(cb, 3, 1, 0, 0);
        rec_CmdEndRendering(cb);
        vk_render_forget_state();
        ao_use_sampled(cb, &g_ao.resolved, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        return 1;
    }
    /* 5. the apply into the scene colour, at the scene's size: the blur's output is read directly */
    ao_use_sampled(cb, &g_ao.denoised, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    /* the apply reads the AO texel's view depth in the prefilter's mip 0, already shader-read */
    vk_barrier(cb, g_ao.depth_mips.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
               VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vk_surf_use(cb, scene, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    AoApplyPush ap = {0};
    ap.depth[0] = consts->DepthUnpackConsts[0];
    ap.depth[1] = consts->DepthUnpackConsts[1];
    ap.depth[2] = consts->FinalValuePower;
    ap.depth[3] = (float)half;
    ap.size[0] = (float)aw;
    ap.size[1] = (float)ah;
    ap.size[2] = (float)scene->sw;
    ap.size[3] = (float)scene->sh;
    ap.viewport[0] = (float)origin_x;
    ap.viewport[1] = (float)origin_y;
    ap.area[0] = probe->use_area ? (float)probe->area_x : 0.0f;
    ap.area[1] = probe->use_area ? (float)probe->area_y : 0.0f;
    ap.area[2] = (float)aw;
    ap.area[3] = (float)ah;
    set = ao_set_make(g_ao.pipes.dsl_apply);
    if (!set) return 0;
    ao_set_write(set, apply_types, apply_views, 3);
    VkBuffer fog_buf;
    u64 fog_off;
    u8* fog_bytes = vk_stage(sizeof(AoApplyFog), vk_stage_align(), &fog_buf, &fog_off);
    if (!fog_bytes) {
        ao_skip(AO_SKIP_SETUP, "the fog uniform buffer could not be staged");
        return 0;
    }
    ao_fog_fill(probe, (AoApplyFog*)fog_bytes);
    vk_set_write_ubo(set, 3, fog_buf, fog_off, sizeof(AoApplyFog));
    VkRenderingAttachmentInfo at = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                    .imageView = scene->att,
                                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                    .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    VkRect2D sc = {{0, 0}, {scene->sw, scene->sh}};
    if (probe->use_area) sc = (VkRect2D){{probe->area_x, probe->area_y}, {(u32)probe->area_w, (u32)probe->area_h}};
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                          .renderArea = sc,
                          .layerCount = 1,
                          .colorAttachmentCount = 1,
                          .pColorAttachments = &at};
    VkViewport vp = {0, 0, (float)scene->sw, (float)scene->sh, 0, 1};
    rec_CmdBeginRendering(cb, &ri);
    vk_render_forget_state();
    rec_CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, debug_mask ? g_ao.pipes.apply_mask : g_ao.pipes.apply);
    rec_CmdSetViewport(cb, 0, 1, &vp);
    rec_CmdSetScissor(cb, 0, 1, &sc);
    rec_CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_ao.pipes.pl_apply, 0, 1, &set, 0, NULL);
    rec_CmdPushConstants(cb, g_ao.pipes.pl_apply, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof ap, &ap);
    rec_CmdDraw(cb, 3, 1, 0, 0);
    rec_CmdEndRendering(cb);
    /* 6. the scene colour changed, and the game's next draw sets its state again */
    vk_surf_wrote(scene);
    vk_rt_drawn(scene);
    vk_render_forget_state();
    return 1;
}

static void ao_frame_begin(void) {
    const u32 frame = g_vk_present + 1;
    if (g_ao.frame == frame) return;
    g_ao.frame = frame;
    g_ao.ran_frame = 0;
    g_ao.pass_count = 0;
    g_ao.last_pass.valid = 0;
    g_ao.fog = (AoFog){0};
    g_ao.normal = (AoNormal){0};
    g_ao.normal_why = NULL;
    g_ao.prelit_tested = 0;
    g_ao.owned_frame = 0;
    g_ao.lit_writes = 0;
    g_ao.bls_lit_writes = 0;
    ao_hook_reset(&g_ao.hook);
}

void vk_ao_note_pass(int kind, Surf* const* rt, u32 n, const Surf* zt) {
    if (!vk_ao_on()) return;
    ao_frame_begin();
    AoPassKey key = {0};
    key.valid = 1;
    key.kind = kind;
    key.n = n > AO_PASS_TARGETS ? AO_PASS_TARGETS : (int)n;
    key.has_depth = zt != NULL;
    key.depth = zt ? zt->gva : 0;
    for (int i = 0; i < key.n; ++i) key.color[i] = rt && rt[i] ? rt[i]->gva : 0;
    if (ao_pass_changed(&g_ao.last_pass, &key)) {
        g_ao.last_pass = key;
        g_ao.pass_count++;
    }
}

/* 1 when the session's next lit-order log is due: one after each AO_ORDER_LOG_EVERY presents, AO_ORDER_LOG_TIMES a
   session. Checked at the present only: the draws are kept in each frame, so the due frame's list is complete. */
static int ao_lit_order_due(void) {
    return g_ao.order_times < AO_ORDER_LOG_TIMES &&
           (u64)g_vk_present + 1 >= (u64)(g_ao.order_times + 1) * AO_ORDER_LOG_EVERY;
}

/* Drops the frame's kept draws, so that the next lit draw starts the list again. */
static void ao_lit_order_reset(void) {
    g_ao.order_count = 0;
    g_ao.order_all = 0;
    g_ao.order_active = 0;
    g_ao.order_fired = 0;
    g_ao.order_hook_pass = AO_NO_PASS;
    g_ao.order_hook_pending = 0;
}

/* Starts the frame's list at its lit draw: lit is the hook's lit colour, 0 when a G-buffer draw of the frame ends the
   other list's colour. */
static void ao_lit_order_start(uint64_t lit) {
    ao_lit_order_reset();
    g_ao.order_active = lit != 0;
}

/* The colour slot that holds the lit colour, or -1: the log's draws are the ones with any target equal to it. */
static int ao_lit_slot(uint64_t lit, Surf* const* rt, u32 n) {
    for (u32 i = 0; i < n; ++i)
        if (lit && rt[i] && rt[i]->gva == lit) return (int)i;
    return -1;
}

/* Keeps a draw on the lit colour for the frame's lit-order log: the first AO_ORDER_LOG_DRAWS entries in order, a count
   of the rest, and the hook's mark on the first draw after the fire. */
static void ao_lit_order_note(const AoDraw* draw, uint64_t program, int slot, const AoBlend* blends, int fired) {
    int hook = 0;
    if (fired) {
        g_ao.order_fired = 1;
        g_ao.order_hook_pass = draw->pass;
        g_ao.order_hook_pending = 1;
    }
    if (!g_ao.order_active || slot < 0 || g_ao.order_times >= AO_ORDER_LOG_TIMES) return;
    if (g_ao.order_hook_pending) {
        hook = 1;
        g_ao.order_hook_pending = 0;
    }
    if (g_ao.order_count < AO_ORDER_LOG_DRAWS) {
        AoLitDraw* e = &g_ao.order[g_ao.order_count++];
        e->pass = draw->pass;
        e->program = program;
        e->slot = slot;
        e->depth = draw->depth;
        e->depth_write = draw->depth_write;
        e->hook = hook;
        e->blend = blends[slot];
    }
    g_ao.order_all++;
}

/* Writes the frame's kept draws when the log is due and the frame fired, and counts the log. */
static void ao_lit_order_say(void) {
    if (!g_ao.order_fired || !ao_lit_order_due()) return;
    LOG("ao: lit order at present %llu: lit draw pass %d, hook pass %d, %d draws on the lit colour, %d not listed\n",
        (unsigned long long)g_vk_present, g_ao.hook.lit_pass, g_ao.order_hook_pass, (int)g_ao.order_all,
        (int)(g_ao.order_all - g_ao.order_count));
    for (u32 i = 0; i < g_ao.order_count; ++i) {
        const AoLitDraw* e = &g_ao.order[i];
        LOG("ao: lit order %d: pass %d, fragment program %llx, colour slot %d, depth %llx (write %d), blend %d: color %d "
            "%d op %d, alpha %d %d op %d%s\n",
            (int)i, e->pass, (unsigned long long)e->program, e->slot, (unsigned long long)e->depth, e->depth_write,
            (int)e->blend.enable, (int)e->blend.color_src, (int)e->blend.color_dst, (int)e->blend.color_op,
            (int)e->blend.alpha_src, (int)e->blend.alpha_dst, (int)e->blend.alpha_op, e->hook ? " hook" : "");
    }
    g_ao.order_times++;
}

/* One AO run: the probe's numbers, the settings and the passes, ending in the apply or the pre-lit resolve. A refusal
   writes one line and changes nothing. */
static int ao_run(const VkSh* fs0, const Surf* prelit_scene, int mode) {
    VkAoProbe probe;
    const int have = mode == AO_RUN_PRELIT ? vk_temporal_probe_read_prelit(&probe, prelit_scene)
                                           : vk_temporal_probe_read(&probe);
    if (!have || !probe.scene || !probe.depth) {
        ao_skip(AO_SKIP_NO_PROBE, "the scene colour, the depth or the camera of the frame is not known");
        return 0;
    }
    if (probe.scene->gva != g_ao.hook.lit || probe.depth->gva != g_ao.hook.depth) {
        ao_skip_target(&probe);
        return 0;
    }
    if (probe.scene->layers != 1 || probe.scene->group || probe.depth->layers != 1 || probe.depth->group) {
        ao_skip(AO_SKIP_DEPTH_LAYERS, "the scene colour or the depth is layered or part of an array");
        return 0;
    }
    if (probe.scene->sw != probe.depth->sw || probe.scene->sh != probe.depth->sh) {
        ao_skip(AO_SKIP_NO_PROBE, "the scene colour and the depth are of different sizes");
        return 0;
    }
    if (!ao_supported(probe.scene->f.vk)) return 0;
    const int quality_level = __atomic_load_n(&g_settings.ao_quality, __ATOMIC_RELAXED);
    const int resolution = __atomic_load_n(&g_settings.ao_resolution, __ATOMIC_RELAXED);
    float radius;
    __atomic_load((const float*)&g_settings.ao_radius, &radius, __ATOMIC_RELAXED);
    const float strength = ao_strength_live();
    const int half = resolution == 1;
    const int source_w = probe.use_area ? probe.area_w : (int)probe.scene->sw;
    const int source_h = probe.use_area ? probe.area_h : (int)probe.scene->sh;
    int aw = 0, ah = 0;
    ao_size(source_w, source_h, half, &aw, &ah);
    const AoQuality quality = ao_quality(quality_level);
    if (aw < 1 || ah < 1 || quality.slices < 1 || quality.steps < 1) {
        ao_skip(AO_SKIP_SETUP, "the AO size or the quality has no rays");
        return 0;
    }
    const int temporal = probe.jitter[0] != 0.0f || probe.jitter[1] != 0.0f;
    float source_jitter[2] = {0.0f, 0.0f};
    if (temporal &&
        ao_jitter_source(probe.jitter, probe.viewport, source_w, source_h, source_jitter) != AO_JITTER_OK) {
        source_jitter[0] = 0.0f;
        source_jitter[1] = 0.0f;
    }
    AoConstants constants;
    const int code = ao_constants(probe.projection, probe.depth_translate, probe.depth_scale, aw, ah, radius, strength,
                                  temporal, source_jitter, &constants);
    if (code != TEMPORAL_PROJECTION_OK) {
        char why[80];
        snprintf(why, sizeof why, "the camera's projection is refused (code %d)", code);
        ao_skip(AO_SKIP_CONSTANTS, why);
        return 0;
    }
    if (!ao_pipelines(probe.scene->f.vk) ||
        !ao_image_ensure(&g_ao.depth_mips, AO_DEPTH_FORMAT, (u32)aw, (u32)ah, AO_DEPTH_MIPS, "depth") ||
        !ao_image_ensure(&g_ao.ao, AO_AO_FORMAT, (u32)aw, (u32)ah, 1, "AO") ||
        !ao_image_ensure(&g_ao.edges, AO_AO_FORMAT, (u32)aw, (u32)ah, 1, "edges") ||
        !ao_image_ensure(&g_ao.denoised, AO_AO_FORMAT, (u32)aw, (u32)ah, 1, "AO")) {
        ao_skip(AO_SKIP_SETUP, "a pipeline or an image could not be made");
        return 0;
    }
    if (mode == AO_RUN_PRELIT &&
        !ao_image_ensure_usage(&g_ao.resolved, AO_RESOLVED_FORMAT, probe.scene->sw, probe.scene->sh, 1,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, "resolved")) {
        ao_skip(AO_SKIP_SETUP, "the resolved image could not be made");
        return 0;
    }
    vk_render_end();
    if (!ao_record(&probe, aw, ah, half, &constants, &quality, mode)) return 0;
    g_ao.active = 1;
    g_ao.ran_frame = g_ao.frame;
    if (!g_ao.fired_said++) {
        LOG("ao: scene colour %llx (%ux%u, format %d), depth %llx (%ux%u, format %d), AO %ux%u at %s size, fragment "
            "program %llx: the passes run here\n",
            (unsigned long long)probe.scene->gva, probe.scene->sw, probe.scene->sh, (int)probe.scene->f.vk,
            (unsigned long long)probe.depth->gva, probe.depth->sw, probe.depth->sh, (int)probe.depth->f.vk, aw, ah,
            half ? "half" : "full", (unsigned long long)(fs0 ? fs0->hash : 0));
    }
    return 1;
}

void vk_ao_before(GpuChannel* ch, const VkSh* fs0, Surf* const* rt, u32 n, Surf* zt, const AoBlend* blends) {
    if (!vk_ao_on()) return;
    vk_ao_note_pass(0, rt, n, zt);
    const Surf* colour = n ? rt[0] : NULL;
    u32 colours = 0;
    for (u32 i = 0; i < n; ++i)
        if (rt[i]) colours++;
    AoDraw draw;
    draw.color0 = colour ? colour->gva : 0;
    draw.w = colour ? (int)colour->sw : 0;
    draw.h = colour ? (int)colour->sh : 0;
    draw.components = colour ? ao_channels(colour->f.vk) : 0;
    draw.depth = zt ? zt->gva : 0;
    draw.depth_w = zt ? (int)zt->sw : 0;
    draw.depth_h = zt ? (int)zt->sh : 0;
    draw.depth_write = ao_depth_writes(ch, zt);
    draw.pass = (int)g_ao.pass_count;
    draw.gbuffer = vk_temporal_gbuffer_draw(zt, colours);
    if (draw.gbuffer && !g_ao.gbuffer_said++)
        LOG("ao: G-buffer draw in pass %d: colour 0 %llx (%dx%d), depth %llx (%dx%d)\n", draw.pass,
            (unsigned long long)draw.color0, draw.w, draw.h, (unsigned long long)draw.depth, draw.depth_w,
            draw.depth_h);
    const uint64_t lit_before = g_ao.hook.lit;
    const int fired = ao_hook_step(&g_ao.hook, &draw);
    if (lit_before != g_ao.hook.lit) ao_lit_order_start(g_ao.hook.lit);
    ao_lit_order_note(&draw, fs0 ? fs0->hash : 0, ao_lit_slot(g_ao.hook.lit, rt, n), blends, fired);
    if (lit_before == 0 && g_ao.hook.lit != 0) {
        ao_fog_capture(ch);
    }
    if (g_ao.hook.lit != 0 && !g_ao.normal.valid) ao_normal_capture(ch, fs0);
    if (lit_before == 0 && g_ao.hook.lit != 0 && !g_ao.lit_said++)
        LOG("ao: lit draw in pass %d: colour 0 %llx (%dx%d), depth %llx (write %d); the hook keeps depth %llx "
            "(%dx%d)\n",
            draw.pass, (unsigned long long)draw.color0, draw.w, draw.h, (unsigned long long)draw.depth,
            draw.depth_write, (unsigned long long)g_ao.hook.depth, g_ao.hook.depth_w, g_ao.hook.depth_h);
    if (!fired) return;
    if (!g_ao.normal.valid && !g_ao.normal_said++)
        LOG("ao: the lit draw's G-buffer normal is not known: %s; the AO keeps the depth normal\n",
            g_ao.normal_why ? g_ao.normal_why : "no draw on the lit colour bound the 0x2C surface");
    g_ao.ran_frame = g_ao.frame;
    if (g_ao.owned_frame == g_ao.frame) return; /* the pre-lit run owns this frame's AO */
    ao_run(fs0, NULL, AO_RUN_APPLY);
}

/* After the substitution: counts the frame's lit writes, and at the first draw that is a BLS host lit program on the
   hook's lit colour and depth runs the AO before it and makes the frame BLS-owned when every condition of
   ao_prelit_ok holds. A failed run leaves the old path. */
void vk_ao_after_substitute(const VkSh* fs, Surf* const* rt, u32 n, Surf* zt) {
    if (!vk_ao_on()) return;
    const Surf* colour = n ? rt[0] : NULL;
    const int bls_lit = vk_bls_lit_program(fs);
    const int lit_target = colour && g_ao.hook.lit != 0 && colour->gva == g_ao.hook.lit;
    const int depth_target = zt && g_ao.hook.depth != 0 && zt->gva == g_ao.hook.depth;
    if (lit_target && depth_target) {
        g_ao.lit_writes++;
        if (bls_lit) g_ao.bls_lit_writes++;
    }
    if (!ao_prelit_draw(g_ao.prelit_tested, g_ao.hook.fired, bls_lit, lit_target, depth_target)) return;
    g_ao.prelit_tested = 1;
    if (g_ao.owned_frame == g_ao.frame) return;
    const int ao_debug = __atomic_load_n(&g_settings.ao_debug_view, __ATOMIC_RELAXED);
    const int reason = ao_prelit_reason(1, ao_debug, vk_bls_on(), vk_bls_session_off(), vk_bls_debug_view(),
                                        vk_bls_ao_target(), bls_lit);
    g_ao.prelit_reason[reason]++;
    if (reason != AO_PRELIT_OK) return;
    if (ao_run(fs, colour, AO_RUN_PRELIT)) {
        g_ao.owned_frame = g_ao.frame;
        g_ao.owned++;
    } else {
        g_ao.prelit_failed++;
    }
}

/* The AO image of the lit draw's binding 47: the resolved AO in a BLS-owned frame, else the 1 x 1 white. 0 when the
   image cannot be made. */
int vk_ao_lit_image(VkImageView* view, VkSampler* sampler, VkImageLayout* layout) {
    if (g_ao.owned_frame != 0 && g_ao.owned_frame == g_ao.frame && g_ao.resolved.img) {
        *view = g_ao.resolved.mips[0];
        *sampler = g_ao.pipes.point;
        *layout = g_ao.resolved.layout;
        return 1;
    }
    if (!ao_white_ensure(vk_cmd())) return 0;
    *view = g_ao.white.mips[0];
    *sampler = g_ao.white_sampler;
    *layout = g_ao.white.layout;
    return 1;
}

/* The probe of the lit draw's inputs (render.c ao_probe): 1 while the hook holds this frame's lit scene colour,
   *pass the current pass index. Reads g_ao only. */
int vk_ao_hook_lit(int* pass) {
    if (!g_ao.hook.lit) return 0;
    if (pass) *pass = (int)g_ao.pass_count;
    return 1;
}

void vk_ao_present(void) {
    if (!vk_ao_on()) {
        if (g_ao.active) ao_images_drop();
        ao_objects_drop();
    }
    if (vk_ao_on() && g_ao.frame && g_ao.frame == g_vk_present && g_ao.ran_frame != g_ao.frame)
        ao_skip(AO_SKIP_NO_HOOK, "no draw fired the hook in the frame");
    if (g_ao.owned_frame != 0 && g_ao.owned_frame == g_ao.frame &&
        ao_mixed_frame(g_ao.lit_writes, g_ao.bls_lit_writes)) {
        g_ao.mixed++;
        if (!g_ao.mixed_said) {
            g_ao.mixed_said = 1;
            LOG("ao: frame %u has %d lit writes and %d BLS lit writes: the draws that are not BLS get no AO\n",
                g_ao.frame, g_ao.lit_writes, g_ao.bls_lit_writes);
        }
    }
    /* one reason per frame: with BLS on, the lit draws had no BLS host lit program on the hook's lit colour and
       depth. With BLS off the setting is not the frame's reason, so nothing is counted and the line stays silent. */
    if (vk_bls_on() && !g_ao.prelit_tested && g_ao.lit_writes > 0) {
        const int ao_debug = __atomic_load_n(&g_settings.ao_debug_view, __ATOMIC_RELAXED);
        const int reason = ao_prelit_reason(vk_ao_on(), ao_debug, vk_bls_on(), vk_bls_session_off(),
                                            vk_bls_debug_view(), vk_bls_ao_target(), 0);
        g_ao.prelit_reason[reason]++;
        g_ao.prelit_tested = 1;
    }
    g_ao.frames++;
    if (g_ao.frames % AO_LOG_EVERY == 0) {
        for (int cause = 0; cause < AO_SKIP_COUNT; ++cause)
            if (g_ao.skip[cause])
                LOG("ao: skip cause %d: %llu frames in %llu\n", cause, (unsigned long long)g_ao.skip[cause],
                    (unsigned long long)g_ao.frames);
        int reasons = 0;
        for (int r = 0; r < AO_PRELIT_REASON_COUNT; ++r)
            if (g_ao.prelit_reason[r]) reasons = 1;
        if (vk_bls_on() || reasons || g_ao.owned || g_ao.prelit_failed || g_ao.mixed) {
            LOG("ao: bls owned=%llu prelit_failed=%llu mixed=%llu reasons=ok:%llu,ao_off:%llu,ao_debug:%llu,"
                "bls_off:%llu,bls_session_off:%llu,bls_debug:%llu,target_as_before:%llu,not_bls_lit:%llu target=%d "
                "strength=%g frames=%llu\n",
                (unsigned long long)g_ao.owned, (unsigned long long)g_ao.prelit_failed,
                (unsigned long long)g_ao.mixed, (unsigned long long)g_ao.prelit_reason[AO_PRELIT_OK],
                (unsigned long long)g_ao.prelit_reason[AO_PRELIT_AO_OFF],
                (unsigned long long)g_ao.prelit_reason[AO_PRELIT_AO_DEBUG],
                (unsigned long long)g_ao.prelit_reason[AO_PRELIT_BLS_OFF],
                (unsigned long long)g_ao.prelit_reason[AO_PRELIT_BLS_SESSION_OFF],
                (unsigned long long)g_ao.prelit_reason[AO_PRELIT_BLS_DEBUG],
                (unsigned long long)g_ao.prelit_reason[AO_PRELIT_TARGET_AS_BEFORE],
                (unsigned long long)g_ao.prelit_reason[AO_PRELIT_NOT_BLS_LIT], vk_bls_ao_target(),
                (double)ao_strength_live(), (unsigned long long)g_ao.frames);
            for (int r = 0; r < AO_PRELIT_REASON_COUNT; ++r) g_ao.prelit_reason[r] = 0;
            g_ao.owned = 0;
            g_ao.prelit_failed = 0;
            g_ao.mixed = 0;
        }
    }
    ao_lit_order_say();
    ao_hook_reset(&g_ao.hook);
    ao_lit_order_reset();
    g_ao.frame = 0;
    g_ao.pass_count = 0;
    g_ao.last_pass.valid = 0;
    g_ao.prelit_tested = 0;
    g_ao.owned_frame = 0;
    g_ao.lit_writes = 0;
    g_ao.bls_lit_writes = 0;
}

/* One borrowed target during an Asagiri effect point: its tracked layout and the view of its image. */
typedef struct {
    VkImage image;
    VkImageLayout entry, cur;
    VkImageAspectFlags aspect;
    VkImageView view;
    int tracked;
} AoDirectTarget;

#define AO_DIRECT_SRC_ACCESS (VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT)

/* One transition of an image with a barrier recorded straight into cb. */
static void ao_direct_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect,
                              VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkImageLayout from,
                              VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access, VkImageLayout to) {
    VkImageMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                               .srcStageMask = src_stage,
                               .srcAccessMask = src_access,
                               .dstStageMask = dst_stage,
                               .dstAccessMask = dst_access,
                               .oldLayout = from,
                               .newLayout = to,
                               .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .image = img,
                               .subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, 1}};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                          .imageMemoryBarrierCount = 1,
                          .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cb, &d);
}

/* Moves an internal AO image to a layout for a direct use. cb and image must be valid. */
static void ao_direct_use_storage(VkCommandBuffer cb, AoImage* image) {
    if (image->layout == VK_IMAGE_LAYOUT_GENERAL) return;
    ao_direct_barrier(cb, image->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                      image->layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT, image->layout,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_IMAGE_LAYOUT_GENERAL);
    image->layout = VK_IMAGE_LAYOUT_GENERAL;
}

static void ao_direct_use_sampled(VkCommandBuffer cb, AoImage* image, VkPipelineStageFlags2 stage) {
    if (image->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return;
    ao_direct_barrier(cb, image->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                      image->layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT, image->layout,
                      stage, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

static void ao_direct_use_color_attachment(VkCommandBuffer cb, AoImage* image) {
    if (image->layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) return;
    ao_direct_barrier(cb, image->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                      image->layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT, image->layout,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    image->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

/* Moves a borrowed target to a layout for a direct use and remembers its current layout. */
static void ao_direct_target_use(VkCommandBuffer cb, AoDirectTarget* target, VkImageLayout want,
                                 VkPipelineStageFlags2 stage, VkAccessFlags2 access) {
    if (!target->tracked || target->cur == want) return;
    ao_direct_barrier(cb, target->image, target->aspect, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, AO_DIRECT_SRC_ACCESS,
                      target->cur, stage, access, want);
    target->cur = want;
}

/* Returns a borrowed target to the layout it had on entry, when the pass moved it. */
static void ao_direct_target_restore(VkCommandBuffer cb, AoDirectTarget* target) {
    if (!target->tracked || target->cur == target->entry) return;
    ao_direct_barrier(cb, target->image, target->aspect, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, AO_DIRECT_SRC_ACCESS,
                      target->cur, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, AO_DIRECT_SRC_ACCESS, target->entry);
    target->cur = target->entry;
}

static void ao_direct_dispatch(VkCommandBuffer cb, VkPipeline pipe, VkPipelineLayout pl, VkDescriptorSet set,
                               const void* push, u32 push_size, int w, int h) {
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, push_size, push);
    vkCmdDispatch(cb, (u32)ao_groups(w, AO_GROUP), (u32)ao_groups(h, AO_GROUP), 1);
}

/* Fills the apply's fog uniform from the captured frame state. A viewport with no area leaves the factor unknown. */
static void ao_fog_fill_state(const AsagiriEffectFrameState* s, AoApplyFog* out) {
    *out = (AoApplyFog){0};
    if (!s->fog.valid) return;
    memcpy(out->c, s->fog.c, sizeof out->c);
    memcpy(out->e64, s->fog.e64, sizeof out->e64);
    memcpy(out->e19, s->fog.e19, sizeof out->e19);
    memcpy(out->m, s->fog.m, sizeof out->m);
    out->b1[0] = s->fog.b1;
    if (s->has_viewport && s->viewport[2] != 0.0f && s->viewport[3] != 0.0f) {
        memcpy(out->viewport, s->viewport, sizeof out->viewport);
        out->b1[1] = 1.0f;
    } else {
        LOG_LIMIT(1, "ao: direct pre-lit/apply fog factor is not known: the scene viewport has no area\n");
    }
}

/* Fills the main pass's normal uniform from the captured frame state. */
static void ao_normal_ubo_fill_state(const AsagiriEffectFrameState* s, int normal_w, int normal_h,
                                     AoNormalUbo* out) {
    *out = (AoNormalUbo){0};
    if (!s->normal.valid) return;
    for (int c = 0; c < 3; c++) {
        out->view[c][0] = s->normal.view[3 * c + 0];
        out->view[c][1] = s->normal.view[3 * c + 1];
        out->view[c][2] = s->normal.view[3 * c + 2];
    }
    out->info[0] = s->normal.scale;
    out->info[1] = (float)normal_w;
    out->info[2] = (float)normal_h;
    out->info[3] = 1.0f;
}

/* The descriptor sets and uniform slices of one direct AO recording, allocated before any command is recorded. */
typedef struct {
    VkDescriptorSet prefilter, main, denoise[AO_DENOISE_PASSES], blur[2], apply;
    VkBuffer normal_buf, fog_buf;
    VkDeviceSize normal_off, fog_off;
} AoDirectSets;

/* The direct-path state of the active slot; created on first use inside the slot. Caller holds g_asagiri_effect_lock. */
static struct AoDirectSlot* ao_direct_slot_ensure(AsagiriEffectSlot* slot) {
    if (slot->ao_direct) return slot->ao_direct;
    struct AoDirectSlot* d = calloc(1, sizeof *d);
    if (!d) {
        WARN_LIMIT(1, "asagiri: no memory for the direct AO slot\n");
        return NULL;
    }
    d->pipes.apply_format = VK_FORMAT_UNDEFINED;
    slot->ao_direct = d;
    return d;
}

/* Destroys one submission slot's direct-path images and pipelines with direct Vulkan destroys. */
void vk_ao_direct_slot_destroy(struct AoDirectSlot* d) {
    if (!d) return;
    ao_image_drop_direct(&d->depth_mips);
    ao_image_drop_direct(&d->ao);
    ao_image_drop_direct(&d->edges);
    ao_image_drop_direct(&d->denoised);
    ao_image_drop_direct(&d->resolved);
    AoPipeBank* b = &d->pipes;
    if (b->prefilter) vkDestroyPipeline(g_vk.dev, b->prefilter, NULL);
    if (b->main_pass) vkDestroyPipeline(g_vk.dev, b->main_pass, NULL);
    if (b->denoise) vkDestroyPipeline(g_vk.dev, b->denoise, NULL);
    if (b->blur) vkDestroyPipeline(g_vk.dev, b->blur, NULL);
    if (b->apply) vkDestroyPipeline(g_vk.dev, b->apply, NULL);
    if (b->apply_mask) vkDestroyPipeline(g_vk.dev, b->apply_mask, NULL);
    if (b->resolve) vkDestroyPipeline(g_vk.dev, b->resolve, NULL);
    if (b->pl_prefilter) vkDestroyPipelineLayout(g_vk.dev, b->pl_prefilter, NULL);
    if (b->pl_main) vkDestroyPipelineLayout(g_vk.dev, b->pl_main, NULL);
    if (b->pl_denoise) vkDestroyPipelineLayout(g_vk.dev, b->pl_denoise, NULL);
    if (b->pl_blur) vkDestroyPipelineLayout(g_vk.dev, b->pl_blur, NULL);
    if (b->pl_apply) vkDestroyPipelineLayout(g_vk.dev, b->pl_apply, NULL);
    if (b->dsl_prefilter) vkDestroyDescriptorSetLayout(g_vk.dev, b->dsl_prefilter, NULL);
    if (b->dsl_main) vkDestroyDescriptorSetLayout(g_vk.dev, b->dsl_main, NULL);
    if (b->dsl_denoise) vkDestroyDescriptorSetLayout(g_vk.dev, b->dsl_denoise, NULL);
    if (b->dsl_blur) vkDestroyDescriptorSetLayout(g_vk.dev, b->dsl_blur, NULL);
    if (b->dsl_apply) vkDestroyDescriptorSetLayout(g_vk.dev, b->dsl_apply, NULL);
    if (b->point) vkDestroySampler(g_vk.dev, b->point, NULL);
    for (u32 i = 0; i < d->retired_image_count; ++i) ao_image_drop_direct(&d->retired_images[i]);
    free(d->retired_images);
    for (u32 i = 0; i < d->retired_pipe_count; ++i)
        if (d->retired_pipes[i]) vkDestroyPipeline(g_vk.dev, d->retired_pipes[i], NULL);
    free(d->retired_pipes);
    free(d);
}

/* Allocates all sets and uniform slices and writes them. 0 leaves cb untouched and logs one warning. */
static int ao_direct_sets_prepare(AsagiriEffectCtx* ctx, const struct AoDirectSlot* d,
                                  const AsagiriEffectTargets* t, const AsagiriEffectFrameState* s,
                                  VkImageView depth_view, VkImageView normal_view, int use_normal,
                                  AoDirectSets* out) {
    if (!ctx || !d) {
        LOG_LIMIT(1, "ao: direct record skipped: the effect context is not available\n");
        return 0;
    }
    const VkDescriptorType prefilter_types[6] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    const VkDescriptorType main_types[5] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
    const VkDescriptorType denoise_types[3] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    const VkDescriptorType blur_types[3] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    const VkDescriptorType apply_types[4] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                             VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
    const AoPipeBank* pipes = &d->pipes;
    out->prefilter = asagiri_effects_desc_alloc(ctx, pipes->dsl_prefilter);
    out->main = asagiri_effects_desc_alloc(ctx, pipes->dsl_main);
    for (int i = 0; i < AO_DENOISE_PASSES; ++i) out->denoise[i] = asagiri_effects_desc_alloc(ctx, pipes->dsl_denoise);
    for (int i = 0; i < 2; ++i) out->blur[i] = asagiri_effects_desc_alloc(ctx, pipes->dsl_blur);
    out->apply = asagiri_effects_desc_alloc(ctx, pipes->dsl_apply);
    if (!out->prefilter || !out->main || !out->denoise[0] || !out->denoise[1] || !out->denoise[2] || !out->blur[0] ||
        !out->blur[1] || !out->apply) {
        LOG_LIMIT(1, "ao: direct record skipped: a descriptor set could not be allocated\n");
        return 0;
    }
    AoApplyFog fog;
    ao_fog_fill_state(s, &fog);
    AoNormalUbo normal_ubo;
    if (use_normal)
        ao_normal_ubo_fill_state(s, (int)t->gbuffer_normal.width, (int)t->gbuffer_normal.height, &normal_ubo);
    else
        normal_ubo = (AoNormalUbo){0};
    if (!asagiri_effects_ubo_write(ctx, &normal_ubo, sizeof normal_ubo, &out->normal_buf, &out->normal_off) ||
        !asagiri_effects_ubo_write(ctx, &fog, sizeof fog, &out->fog_buf, &out->fog_off)) {
        LOG_LIMIT(1, "ao: direct record skipped: the uniform buffer slice could not be made\n");
        return 0;
    }
    const VkImageView prefilter_views[6] = {depth_view,           d->depth_mips.mips[0], d->depth_mips.mips[1],
                                            d->depth_mips.mips[2], d->depth_mips.mips[3], d->depth_mips.mips[4]};
    ao_set_write_sampler(out->prefilter, prefilter_types, prefilter_views, 6, pipes->point);
    const VkImageView main_views[4] = {d->depth_mips.chain, d->ao.mips[0], d->edges.mips[0], normal_view};
    ao_set_write_sampler(out->main, main_types, main_views, 4, pipes->point);
    vk_set_write_ubo(out->main, 4, out->normal_buf, out->normal_off, sizeof normal_ubo);
    for (int pass = 0; pass < AO_DENOISE_PASSES; ++pass) {
        const AoImage* in = pass % 2 == 0 ? &d->ao : &d->denoised;
        const AoImage* dst = pass % 2 == 0 ? &d->denoised : &d->ao;
        const VkImageView denoise_views[3] = {in->mips[0], d->edges.mips[0], dst->mips[0]};
        ao_set_write_sampler(out->denoise[pass], denoise_types, denoise_views, 3, pipes->point);
    }
    for (int dir = 0; dir < 2; ++dir) {
        const AoImage* in = dir == 0 ? &d->denoised : &d->ao;
        const AoImage* dst = dir == 0 ? &d->ao : &d->denoised;
        const VkImageView blur_views[3] = {in->mips[0], d->depth_mips.mips[0], dst->mips[0]};
        ao_set_write_sampler(out->blur[dir], blur_types, blur_views, 3, pipes->point);
    }
    const VkImageView apply_views[3] = {d->denoised.mips[0], depth_view, d->depth_mips.mips[0]};
    ao_set_write_sampler(out->apply, apply_types, apply_views, 3, pipes->point);
    vk_set_write_ubo(out->apply, 3, out->fog_buf, out->fog_off, sizeof fog);
    return 1;
}
int vk_ao_record_direct(VkCommandBuffer cb, const AsagiriEffectTargets* t, const AsagiriEffectFrameState* s,
                        int mode) {
    if (!cb || !t || !s || !s->valid) {
        LOG_LIMIT(1, "ao: direct record skipped: missing command buffer, targets or frame state\n");
        return 0;
    }
    if (!vk_ao_on()) return 0;
    const AsagiriEffectTarget* sc = &t->scene_color;
    const AsagiriEffectTarget* sd = &t->scene_depth;
    const AsagiriEffectTarget* gn = &t->gbuffer_normal;
    if (!sc->valid || !sd->valid || !sc->image || !sd->image || !sc->width || !sc->height || !sd->width ||
        !sd->height || sc->width != sd->width || sc->height != sd->height) {
        LOG_LIMIT(1, "ao: direct record skipped: the scene color and depth targets are missing or of different sizes\n");
        return 0;
    }
    if (sc->format == VK_FORMAT_UNDEFINED || sd->format == VK_FORMAT_UNDEFINED) {
        LOG_LIMIT(1, "ao: direct record skipped: a target format is unknown\n");
        return 0;
    }
    if (sc->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR || sd->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        LOG_LIMIT(1, "ao: direct record skipped: a target is in the present layout\n");
        return 0;
    }
    const int use_normal = gn->valid && gn->image && gn->width && gn->height && gn->format != VK_FORMAT_UNDEFINED &&
                           s->has_gbuffer_normal && s->normal.valid;
    if (use_normal && gn->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        LOG_LIMIT(1, "ao: direct record skipped: the G-buffer normal target is in the present layout\n");
        return 0;
    }
    if (!s->has_projection) {
        LOG_LIMIT(1, "ao: direct record skipped: the lit draw's projection is not captured\n");
        return 0;
    }
    if (!ao_supported(sc->format)) return 0;
    const int quality_level = __atomic_load_n(&g_settings.ao_quality, __ATOMIC_RELAXED);
    const int resolution = __atomic_load_n(&g_settings.ao_resolution, __ATOMIC_RELAXED);
    float radius;
    __atomic_load((const float*)&g_settings.ao_radius, &radius, __ATOMIC_RELAXED);
    const float strength = ao_strength_live();
    const int half = resolution == 1;
    int aw = 0, ah = 0;
    ao_size((int)sc->width, (int)sc->height, half, &aw, &ah);
    const AoQuality quality = ao_quality(quality_level);
    if (aw < 1 || ah < 1 || quality.slices < 1 || quality.steps < 1) {
        LOG_LIMIT(1, "ao: direct record skipped: the AO size or the quality has no rays\n");
        return 0;
    }
    const float jitter[2] = {0.0f, 0.0f};
    AoConstants constants;
    const int code = ao_constants(s->projection, s->depth_translate, s->depth_scale, aw, ah, radius, strength, 0,
                                  jitter, &constants);
    if (code != TEMPORAL_PROJECTION_OK) {
        LOG_LIMIT(1, "ao: direct record skipped: the captured projection is refused (code %d)\n", code);
        return 0;
    }
    AsagiriEffectCtx* ctx = asagiri_effects_ctx();
    AsagiriEffectSlot* slot = asagiri_effects_active_slot(ctx);
    if (!slot) {
        LOG_LIMIT(1, "ao: direct record skipped: there is no active submission slot\n");
        return 0;
    }
    struct AoDirectSlot* d = ao_direct_slot_ensure(slot);
    if (!d) {
        LOG_LIMIT(1, "ao: direct record skipped: no memory for the submission slot state\n");
        return 0;
    }
    if (!ao_pipe_bank_ensure(&d->pipes, sc->format, d)) {
        LOG_LIMIT(1, "ao: direct record skipped: the pipelines could not be made\n");
        return 0;
    }
    if (!ao_direct_image_ensure(d, &d->depth_mips, AO_DEPTH_FORMAT, (u32)aw, (u32)ah, AO_DEPTH_MIPS, "depth") ||
        !ao_direct_image_ensure(d, &d->ao, AO_AO_FORMAT, (u32)aw, (u32)ah, 1, "AO") ||
        !ao_direct_image_ensure(d, &d->edges, AO_AO_FORMAT, (u32)aw, (u32)ah, 1, "edges") ||
        !ao_direct_image_ensure(d, &d->denoised, AO_AO_FORMAT, (u32)aw, (u32)ah, 1, "AO")) {
        LOG_LIMIT(1, "ao: direct record skipped: an AO image could not be made\n");
        return 0;
    }
    if (mode == AO_RUN_PRELIT &&
        !ao_direct_image_ensure_usage(d, &d->resolved, AO_RESOLVED_FORMAT, sc->width, sc->height, 1,
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, "resolved")) {
        LOG_LIMIT(1, "ao: direct record skipped: the resolved image could not be made\n");
        return 0;
    }
    const VkImageView color_view = asagiri_effects_view(ctx, sc->image, sc->format, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView depth_view = asagiri_effects_view(ctx, sd->image, sd->format, VK_IMAGE_ASPECT_DEPTH_BIT);
    const VkImageView normal_view =
        use_normal ? asagiri_effects_view(ctx, gn->image, gn->format, VK_IMAGE_ASPECT_COLOR_BIT) : VK_NULL_HANDLE;
    if (!color_view || !depth_view || (use_normal && !normal_view)) {
        LOG_LIMIT(1, "ao: direct record skipped: an image view could not be made\n");
        return 0;
    }
    AoDirectSets sets;
    memset(&sets, 0, sizeof sets);
    if (!ao_direct_sets_prepare(ctx, d, t, s, depth_view, use_normal ? normal_view : depth_view, use_normal, &sets))
        return 0;
    AoDirectTarget color = {.image = sc->image, .entry = sc->layout, .cur = sc->layout,
                            .aspect = VK_IMAGE_ASPECT_COLOR_BIT, .view = color_view, .tracked = 1};
    const int depth_has_stencil = sd->format == VK_FORMAT_D24_UNORM_S8_UINT ||
                                  sd->format == VK_FORMAT_D32_SFLOAT_S8_UINT;
    AoDirectTarget depth = {.image = sd->image, .entry = sd->layout, .cur = sd->layout,
                            .aspect = depth_has_stencil ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                                        : VK_IMAGE_ASPECT_DEPTH_BIT,
                            .view = depth_view, .tracked = 1};
    AoDirectTarget normal = {.image = use_normal ? gn->image : VK_NULL_HANDLE,
                             .entry = use_normal ? gn->layout : VK_IMAGE_LAYOUT_UNDEFINED,
                             .cur = use_normal ? gn->layout : VK_IMAGE_LAYOUT_UNDEFINED,
                             .aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                             .view = normal_view,
                             .tracked = use_normal};
    ao_direct_target_use(cb, &depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                         VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    AoPortPush push = {.consts = constants};
    push.size[0] = half;
    push.size[1] = (int)sc->width;
    push.size[2] = (int)sc->height;
    push.quality[0] = quality.slices;
    push.quality[1] = quality.steps;
    push.quality[2] = 0;
    push.quality[3] = 0;
    ao_direct_use_storage(cb, &d->depth_mips);
    ao_direct_dispatch(cb, d->pipes.prefilter, d->pipes.pl_prefilter, sets.prefilter, &push, sizeof push, aw, ah);
    ao_direct_use_sampled(cb, &d->depth_mips, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    ao_direct_use_storage(cb, &d->ao);
    ao_direct_use_storage(cb, &d->edges);
    if (use_normal) {
        ao_direct_target_use(cb, &normal, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                             VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    ao_direct_dispatch(cb, d->pipes.main_pass, d->pipes.pl_main, sets.main, &push, sizeof push, aw, ah);
    ao_direct_use_sampled(cb, &d->edges, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    for (int pass = 0; pass < AO_DENOISE_PASSES; ++pass) {
        AoImage* in = pass % 2 == 0 ? &d->ao : &d->denoised;
        AoImage* dst = pass % 2 == 0 ? &d->denoised : &d->ao;
        ao_direct_use_sampled(cb, in, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        ao_direct_use_storage(cb, dst);
        const int final = ao_denoise_final(pass);
        AoDenoisePush dp = {.consts = constants, .final_pass = final,
                            .denoise_beta = ao_denoise_beta(constants.DenoiseBlurBeta, final)};
        ao_direct_dispatch(cb, d->pipes.denoise, d->pipes.pl_denoise, sets.denoise[pass], &dp, sizeof dp, aw, ah);
    }
    for (int dir = 0; dir < 2; ++dir) {
        AoImage* in = dir == 0 ? &d->denoised : &d->ao;
        AoImage* dst = dir == 0 ? &d->ao : &d->denoised;
        ao_direct_use_sampled(cb, in, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        ao_direct_use_sampled(cb, &d->depth_mips, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        ao_direct_use_storage(cb, dst);
        const AoBlurPush bp = {.direction = dir};
        ao_direct_dispatch(cb, d->pipes.blur, d->pipes.pl_blur, sets.blur[dir], &bp, sizeof bp, aw, ah);
    }
    if (mode == AO_RUN_PRELIT) {
        ao_direct_use_sampled(cb, &d->denoised, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        ao_direct_barrier(cb, d->depth_mips.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        ao_direct_use_color_attachment(cb, &d->resolved);
        AoApplyPush rp = {0};
        rp.depth[0] = constants.DepthUnpackConsts[0];
        rp.depth[1] = constants.DepthUnpackConsts[1];
        rp.depth[2] = constants.FinalValuePower;
        rp.depth[3] = (float)half;
        rp.size[0] = (float)aw;
        rp.size[1] = (float)ah;
        rp.size[2] = (float)sc->width;
        rp.size[3] = (float)sc->height;
        rp.viewport[0] = 0.0f;
        rp.viewport[1] = 0.0f;
        rp.area[0] = 0.0f;
        rp.area[1] = 0.0f;
        rp.area[2] = (float)sc->width;
        rp.area[3] = (float)sc->height;
        VkRenderingAttachmentInfo rat = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                         .imageView = d->resolved.mips[0],
                                         .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                         .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                         .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        VkRect2D rsc = {{0, 0}, {sc->width, sc->height}};
        VkRenderingInfo rri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                               .renderArea = rsc,
                               .layerCount = 1,
                               .colorAttachmentCount = 1,
                               .pColorAttachments = &rat};
        VkViewport rvp = {0, 0, (float)sc->width, (float)sc->height, 0, 1};
        vkCmdBeginRendering(cb, &rri);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipes.resolve);
        vkCmdSetViewport(cb, 0, 1, &rvp);
        vkCmdSetScissor(cb, 0, 1, &rsc);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipes.pl_apply, 0, 1, &sets.apply, 0, NULL);
        vkCmdPushConstants(cb, d->pipes.pl_apply, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRendering(cb);
        ao_direct_use_sampled(cb, &d->resolved, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    } else {
        const int debug_mask = ao_debug_mask(__atomic_load_n(&g_settings.ao_debug_view, __ATOMIC_RELAXED));
        ao_direct_use_sampled(cb, &d->denoised, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
        ao_direct_barrier(cb, d->depth_mips.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        ao_direct_target_use(cb, &color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                             VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        AoApplyPush ap = {0};
        ap.depth[0] = constants.DepthUnpackConsts[0];
        ap.depth[1] = constants.DepthUnpackConsts[1];
        ap.depth[2] = constants.FinalValuePower;
        ap.depth[3] = (float)half;
        ap.size[0] = (float)aw;
        ap.size[1] = (float)ah;
        ap.size[2] = (float)sc->width;
        ap.size[3] = (float)sc->height;
        ap.area[2] = (float)aw;
        ap.area[3] = (float)ah;
        VkRenderingAttachmentInfo at = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                        .imageView = color_view,
                                        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                        .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        VkRect2D scissor = {{0, 0}, {sc->width, sc->height}};
        VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                              .renderArea = scissor,
                              .layerCount = 1,
                              .colorAttachmentCount = 1,
                              .pColorAttachments = &at};
        VkViewport vp = {0, 0, (float)sc->width, (float)sc->height, 0, 1};
        vkCmdBeginRendering(cb, &ri);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, debug_mask ? d->pipes.apply_mask : d->pipes.apply);
        vkCmdSetViewport(cb, 0, 1, &vp);
        vkCmdSetScissor(cb, 0, 1, &scissor);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipes.pl_apply, 0, 1, &sets.apply, 0, NULL);
        vkCmdPushConstants(cb, d->pipes.pl_apply, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof ap, &ap);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRendering(cb);
    }
    ao_direct_target_restore(cb, &color);
    ao_direct_target_restore(cb, &depth);
    ao_direct_target_restore(cb, &normal);
    return 1;
}
/* Frees the white image's sampler after the frames in flight, as ao_objects_drop defers g_ao.pipes.point. A submitted
   command buffer may still use it: vk_ao_free is called without a wait for the GPU idle. */
static void ao_white_sampler_destroy(void* arg) {
    VkSampler* hold = arg;
    if (*hold) vkDestroySampler(g_vk.dev, *hold, NULL);
    free(hold);
}

static void ao_white_sampler_drop(void) {
    if (!g_ao.white_sampler) return;
    VkSampler* hold = malloc(sizeof *hold);
    if (!hold) {
        LOG_LIMIT(1, "ao: no memory for the deferred white sampler drop, it stays until the process ends\n");
        return;
    }
    *hold = g_ao.white_sampler;
    g_ao.white_sampler = VK_NULL_HANDLE;
    vk_defer_call(ao_white_sampler_destroy, hold);
}

void vk_ao_free(void) {
    ao_images_drop();
    ao_objects_drop();
    ao_white_sampler_drop();
    g_ao.fog = (AoFog){0};
    g_ao.normal = (AoNormal){0};
    g_ao.hook = (AoHook){0};
    g_ao.frame = 0;
    g_ao.owned_frame = 0;
    g_ao.prelit_tested = 0;
    g_ao.lit_writes = 0;
    g_ao.bls_lit_writes = 0;
}
