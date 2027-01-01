/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The foliage light: a back light from a lobe and a transmission for leaves and grass on the lit scene colour. The
   pass captures the lit draw's G-buffer and lighting inputs and draws after the game's lighting, at the first later
   pass with the same colour target 0 and depth. It reads tex 4, the normal, the depth and the sun shadow mask, and
   never reads the colour. All images, views, pipelines and descriptor sets are the host's, nothing to guest memory. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nx/gpu/vk/ao_math.h"
#include "nx/gpu/vk/bls.h"
#include "nx/gpu/vk/foliage.h"
#include "nx/gpu/vk/perf_shaders_4k.h"
#include "nx/gpu/vk/foliage_math.h"
#include "nx/gpu/vk/post_spv.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"

/* The lit draw's fragment texture slots, by the constant-buffer word (render.c:1214). */
#define FOLIAGE_TEX_ALBEDO 0x2Au
#define FOLIAGE_TEX_NORMAL 0x2Cu
#define FOLIAGE_TEX_SHADOW 0x0Cu
/* The captured words of the lit draw's fragment banks 1, 3 and 4. */
#define FOLIAGE_BANK1_SCALE_OFF 0x000u
#define FOLIAGE_BANK3_SUN_OFF 0x490u
#define FOLIAGE_BANK3_COLOUR_OFF 0x950u
#define FOLIAGE_BANK3_INTENSITY_OFF 0x95Cu
#define FOLIAGE_BANK4_WORLD_OFF 0xC0u
#define FOLIAGE_BANK4_CAMERA_OFF 0x130u
/* The descriptor set: four sampled inputs and the scene uniform. */
#define FOLIAGE_BINDINGS 5u
#define FOLIAGE_SCENE_BINDING 4u

typedef struct {
    float world[16]; /* bank 4 +0xC0: four columns of four floats */
    float camera[4]; /* xyz: bank 4 +0x130 */
} FoliageScene;
_Static_assert(sizeof(FoliageScene) == 80, "the foliage scene uniform is 80 bytes");

typedef struct {
    float sun[4];      /* xyz: T, the light direction; w: the intensity times the strength */
    float colour[4];   /* rgb: the sun colour; a: the normal decode scale */
    float params[4];   /* x: distortion, y: power, z: the leaves weight, w: the grass weight */
    uint32_t leaf[2];  /* the low and the high words of the leaf material mask */
    uint32_t grass[2]; /* the low and the high words of the grass material mask */
    float viewport[4]; /* x, y, width, height of the lit draw's scene viewport */
    uint32_t mode[4];  /* x: the debug view, 0 to 4; y: the transmission weight, as float bits */
} FoliagePush;
_Static_assert(sizeof(FoliagePush) == 96, "the foliage push is 96 bytes");

/* The lit draw's inputs, valid for the frame of the capture only. */
typedef struct {
    Surf* albedo;
    Surf* normal;
    Surf* shadow;
    uint64_t depth_gva;
    uint64_t scene_gva;
    int pass;
    float sun[3]; /* normalized T */
    float colour[3];
    float intensity;
    float normal_scale;
    float world[16];
    float camera[3];
    float viewport[4]; /* x, y, width, height of the lit draw's scene viewport */
} FoliageLit;

/* Why a frame has no foliage light. A reason writes one line when it changes. */
enum {
    FOLIAGE_SKIP_NONE,
    FOLIAGE_SKIP_TARGET,
    FOLIAGE_SKIP_ALBEDO,
    FOLIAGE_SKIP_NORMAL,
    FOLIAGE_SKIP_SHADOW,
    FOLIAGE_SKIP_BANK1,
    FOLIAGE_SKIP_BANK3,
    FOLIAGE_SKIP_BANK4,
    FOLIAGE_SKIP_SIZE,
    FOLIAGE_SKIP_SUN,
    FOLIAGE_SKIP_SCALE,
    FOLIAGE_SKIP_VIEWPORT,
    FOLIAGE_SKIP_PIPELINE,
    FOLIAGE_SKIP_VIEW,
    FOLIAGE_SKIP_SET,
    FOLIAGE_SKIP_LIGHT,
    FOLIAGE_SKIP_NO_INJECT,
    FOLIAGE_SKIP_COUNT
};

/* One submission slot's direct-path foliage objects, owned by AsagiriEffectSlot and destroyed directly at slot
   retire or shutdown. Replaced pipelines stay alive on the retire list until the slot is destroyed. */
struct FoliageDirectSlot {
    VkSampler sampler;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkPipeline pipe;
    VkPipeline pipe_debug;
    VkFormat format;
    VkPipeline* retired_pipes;
    uint32_t retired_pipe_count, retired_pipe_cap;
};

static struct {
    int frame_valid;
    uint32_t frame;
    int have_lit;
    FoliageLit lit;
    int reason;
    AoPassKey last_pass;
    int pass_count;
    int ran_frame;   /* the pass injected this frame */
    int had_capture; /* a capture passed all checks this frame */
    int had_inject;  /* the pass injected this frame */
    int had_match;   /* a later pass matched the lit draw's target and depth this frame */
    uint32_t frames;   /* the presented frames in the stats period */
    uint32_t lit_draws; /* the lit draws seen in the stats period */
    uint32_t captured; /* the captures that passed all checks in the stats period */
    uint32_t injected; /* the injections in the stats period */
    uint32_t no_inject; /* the frames with a capture and no injection in the stats period */
    uint32_t other_lit; /* the later lit draws with another colour 0 or depth in the stats period */
    float last_sun_i;
    float last_sun_rgb[3];
    float last_strength;
    /* The shadow surface of the last log line: a new surface or a change of its size or format writes a line. */
    int shadow_logged;
    int shadow_period_logged; /* a shadow line is already in this stats period */
    int other_lit_logged;     /* the other lit draw's line is already in this stats period */
    u64 shadow_gva;
    u32 shadow_w, shadow_h;
    VkFormat shadow_format;
    VkSampler sampler;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkPipeline pipe;
    VkPipeline pipe_debug;
    VkFormat format;
} g_foliage = {.format = VK_FORMAT_UNDEFINED};

int vk_foliage_on(void) {
    return __atomic_load_n(&g_settings.foliage_light, __ATOMIC_RELAXED) != 0;
}

/* The foliage_on value staged into frame_consts, set by frame_consts in render.c when it writes the buffer.
   vk_foliage_after_substitute reads this so the cancellation and the shader use the same value. */
static int g_staged_foliage_on = 0;

void vk_foliage_set_staged_on(int on) {
    g_staged_foliage_on = on;
}

int vk_foliage_staged_on(void) {
    return g_staged_foliage_on;
}

float vk_foliage_strength(void) {
    float value;
    __atomic_load((const float*)&g_settings.foliage_light_strength, &value, __ATOMIC_RELAXED);
    return bls_foliage_strength_clamp(value);
}

int vk_foliage_debug_view(void) {
    return foliage_debug_mode(__atomic_load_n(&g_settings.foliage_debug_view, __ATOMIC_RELAXED));
}

/* The text of a skip reason, for the one line a change writes. */
static const char* foliage_reason_text(int reason) {
    switch (reason) {
        case FOLIAGE_SKIP_TARGET: return "the lit draw's colour target 0 or depth is missing";
        case FOLIAGE_SKIP_ALBEDO: return "the albedo and mask surface (tex 4) is missing";
        case FOLIAGE_SKIP_NORMAL: return "the normal surface (0x2C) is missing";
        case FOLIAGE_SKIP_SHADOW: return "the sun shadow surface (0xC) is missing";
        case FOLIAGE_SKIP_BANK1: return "fragment bank 1 is missing or shorter than 4 bytes";
        case FOLIAGE_SKIP_BANK3: return "fragment bank 3 is missing or shorter than 0x960 bytes";
        case FOLIAGE_SKIP_BANK4: return "fragment bank 4 is missing or shorter than 0x140 bytes";
        case FOLIAGE_SKIP_SIZE: return "the albedo and mask surface and the depth are of different sizes";
        case FOLIAGE_SKIP_SUN: return "the sun direction is zero or shorter than the epsilon";
        case FOLIAGE_SKIP_SCALE: return "the normal decode scale is zero or not finite";
        case FOLIAGE_SKIP_VIEWPORT: return "the scene viewport has no area";
        case FOLIAGE_SKIP_PIPELINE: return "the pipeline could not be made";
        case FOLIAGE_SKIP_VIEW: return "a surface view could not be made";
        case FOLIAGE_SKIP_SET: return "the descriptor set or its uniform buffer could not be made";
        case FOLIAGE_SKIP_LIGHT: return "the sun colour or intensity is not a finite value of 0 or more";
        case FOLIAGE_SKIP_NO_INJECT: return "no later pass used the lit draw's colour target and depth";
        case FOLIAGE_SKIP_NONE: return "none";
        default: return "the reason is not known";
    }
}

/* One line for a reason, the first time and when it changes. NONE resets the reason without a line. */
static void foliage_reason(int reason) {
    if (reason == g_foliage.reason) return;
    g_foliage.reason = reason;
    if (reason != FOLIAGE_SKIP_NONE)
        LOG("foliage: %s; the foliage light is skipped\n", foliage_reason_text(reason));
}

/* The draw's pass, from the pass census's key (ao_math.h): the same source as the AO hook's pass. */
static int foliage_pass(Surf* const* rt, u32 n, const Surf* zt) {
    AoPassKey key = {0};
    key.valid = 1;
    key.kind = 0;
    key.n = n > AO_PASS_TARGETS ? AO_PASS_TARGETS : (int)n;
    key.has_depth = zt != NULL;
    key.depth = zt ? zt->gva : 0;
    for (int i = 0; i < key.n; ++i) key.color[i] = rt && rt[i] ? rt[i]->gva : 0;
    if (ao_pass_changed(&g_foliage.last_pass, &key)) {
        g_foliage.last_pass = key;
        g_foliage.pass_count++;
    }
    return g_foliage.pass_count;
}

/* One line when the sun shadow input is a new surface or changed, at most once in each stats period. */
static void foliage_shadow_log(const Surf* shadow) {
    if (g_foliage.shadow_logged && shadow->gva == g_foliage.shadow_gva && shadow->sw == g_foliage.shadow_w &&
        shadow->sh == g_foliage.shadow_h && shadow->f.vk == g_foliage.shadow_format)
        return;
    if (g_foliage.shadow_period_logged) return;
    g_foliage.shadow_logged = 1;
    g_foliage.shadow_gva = shadow->gva;
    g_foliage.shadow_w = shadow->sw;
    g_foliage.shadow_h = shadow->sh;
    g_foliage.shadow_format = shadow->f.vk;
    g_foliage.shadow_period_logged = 1;
    LOG("foliage: shadow input slot=0x%x %ux%u format=%u\n", FOLIAGE_TEX_SHADOW, shadow->sw, shadow->sh,
        (unsigned)shadow->f.vk);
}

/* Captures the lit draw's inputs from its slots and fragment banks 1, 3 and 4. A missing or short input keeps the
   pass out of this frame and writes its reason. */
static void foliage_capture(GpuChannel* ch, const VkSh* fs0, Surf* const* rt, u32 n, Surf* zt, int pass) {
    g_foliage.have_lit = 0;
    g_foliage.had_capture = 0;
    FoliageLit lit;
    memset(&lit, 0, sizeof lit);
    Surf* scene = (rt && n) ? rt[0] : NULL;
    if (!scene || !zt || !ch || !fs0) {
        foliage_reason(FOLIAGE_SKIP_TARGET);
        return;
    }
    const VkViewport v = vk_render_viewport(ch->r3d);
    lit.viewport[0] = v.x;
    lit.viewport[1] = v.y;
    lit.viewport[2] = v.width;
    lit.viewport[3] = v.height;
    if (!foliage_viewport_ok(lit.viewport)) {
        foliage_reason(FOLIAGE_SKIP_VIEWPORT);
        return;
    }
    Surf* albedo = vk_tex_slot_surface(ch, fs0, FOLIAGE_TEX_ALBEDO);
    if (!albedo) {
        foliage_reason(FOLIAGE_SKIP_ALBEDO);
        return;
    }
    Surf* normal = vk_tex_slot_surface(ch, fs0, FOLIAGE_TEX_NORMAL);
    if (!normal) {
        foliage_reason(FOLIAGE_SKIP_NORMAL);
        return;
    }
    Surf* shadow = vk_tex_slot_surface(ch, fs0, FOLIAGE_TEX_SHADOW);
    if (!shadow) {
        foliage_reason(FOLIAGE_SKIP_SHADOW);
        return;
    }
    foliage_shadow_log(shadow);
    if (albedo->sw == 0 || albedo->sh == 0 || albedo->sw != zt->sw || albedo->sh != zt->sh) {
        foliage_reason(FOLIAGE_SKIP_SIZE);
        return;
    }
    const u64 bank1 = ch->cbind[ST_FS][1];
    const u64 bank3 = ch->cbind[ST_FS][3];
    const u64 bank4 = ch->cbind[ST_FS][4];
    const u32 size1 = ch->cbind_size[ST_FS][1];
    const u32 size3 = ch->cbind_size[ST_FS][3];
    const u32 size4 = ch->cbind_size[ST_FS][4];
    if (!bank1 || !foliage_bank1_ok(size1)) {
        foliage_reason(FOLIAGE_SKIP_BANK1);
        return;
    }
    if (!bank3 || !foliage_bank3_ok(size3)) {
        foliage_reason(FOLIAGE_SKIP_BANK3);
        return;
    }
    if (!bank4 || !foliage_bank4_ok(size4)) {
        foliage_reason(FOLIAGE_SKIP_BANK4);
        return;
    }
    const float stored[3] = {vk_gmem_f32(bank3 + FOLIAGE_BANK3_SUN_OFF),
                             vk_gmem_f32(bank3 + FOLIAGE_BANK3_SUN_OFF + 4u),
                             vk_gmem_f32(bank3 + FOLIAGE_BANK3_SUN_OFF + 8u)};
    if (!foliage_sun(stored, lit.sun)) {
        foliage_reason(FOLIAGE_SKIP_SUN);
        return;
    }
    lit.colour[0] = vk_gmem_f32(bank3 + FOLIAGE_BANK3_COLOUR_OFF);
    lit.colour[1] = vk_gmem_f32(bank3 + FOLIAGE_BANK3_COLOUR_OFF + 4u);
    lit.colour[2] = vk_gmem_f32(bank3 + FOLIAGE_BANK3_COLOUR_OFF + 8u);
    lit.intensity = vk_gmem_f32(bank3 + FOLIAGE_BANK3_INTENSITY_OFF);
    if (!foliage_light_ok(lit.colour, lit.intensity)) {
        foliage_reason(FOLIAGE_SKIP_LIGHT);
        return;
    }
    lit.normal_scale = vk_gmem_f32(bank1 + FOLIAGE_BANK1_SCALE_OFF);
    if (!isfinite(lit.normal_scale) || lit.normal_scale == 0.0f) {
        foliage_reason(FOLIAGE_SKIP_SCALE);
        return;
    }
    for (int i = 0; i < 16; ++i) lit.world[i] = vk_gmem_f32(bank4 + FOLIAGE_BANK4_WORLD_OFF + 4u * (u64)i);
    for (int i = 0; i < 3; ++i) lit.camera[i] = vk_gmem_f32(bank4 + FOLIAGE_BANK4_CAMERA_OFF + 4u * (u64)i);
    lit.albedo = albedo;
    lit.normal = normal;
    lit.shadow = shadow;
    lit.depth_gva = zt->gva;
    lit.scene_gva = scene->gva;
    lit.pass = pass;
    g_foliage.lit = lit;
    g_foliage.have_lit = 1;
    g_foliage.last_sun_i = lit.intensity;
    g_foliage.last_sun_rgb[0] = lit.colour[0];
    g_foliage.last_sun_rgb[1] = lit.colour[1];
    g_foliage.last_sun_rgb[2] = lit.colour[2];
    __atomic_load((const float*)&g_settings.foliage_light_strength, &g_foliage.last_strength, __ATOMIC_RELAXED);
}

static VkDescriptorSetLayout foliage_dsl_make(void) {
    VkDescriptorSetLayoutBinding b[FOLIAGE_BINDINGS];
    for (u32 i = 0; i < FOLIAGE_BINDINGS; ++i)
        b[i] = (VkDescriptorSetLayoutBinding){
            i, i == FOLIAGE_SCENE_BINDING ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                          : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = FOLIAGE_BINDINGS, .pBindings = b};
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    if (!VK_OK(vkCreateDescriptorSetLayout(g_vk.dev, &ci, NULL, &dsl))) return VK_NULL_HANDLE;
    return dsl;
}

static VkPipelineLayout foliage_pl_make(VkDescriptorSetLayout dsl) {
    VkPushConstantRange range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(FoliagePush)};
    VkPipelineLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = 1,
                                     .pSetLayouts = &dsl,
                                     .pushConstantRangeCount = 1,
                                     .pPushConstantRanges = &range};
    VkPipelineLayout pl = VK_NULL_HANDLE;
    if (!VK_OK(vkCreatePipelineLayout(g_vk.dev, &ci, NULL, &pl))) return VK_NULL_HANDLE;
    return pl;
}

/* The apply's fragment pass into the scene colour. The light adds (source ONE, destination ONE), so the pass never reads
   the colour; the alpha is kept (source ZERO, destination ONE). The debug pass has no blend and writes the three colour
   parts only, so its grey replaces the scene colour and the scene alpha stays. */
static VkPipeline foliage_pipe_make(VkPipelineLayout pl, VkFormat fmt, int debug) {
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
    VkPipelineColorBlendAttachmentState ba = debug
        ? (VkPipelineColorBlendAttachmentState){.blendEnable = VK_FALSE,
                                                .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                  VK_COLOR_COMPONENT_B_BIT}
        : (VkPipelineColorBlendAttachmentState){.blendEnable = VK_TRUE,
                                                .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                                                .dstColorBlendFactor = VK_BLEND_FACTOR_ONE,
                                                .colorBlendOp = VK_BLEND_OP_ADD,
                                                .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
                                                .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                                .alphaBlendOp = VK_BLEND_OP_ADD,
                                                .colorWriteMask = 0xF};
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
    VkShaderModule fs = vk_module_spv(foliage_apply_spv, (size_t)(foliage_apply_spv_size / 4));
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

/* A pipeline that a recorded frame may still use: destroyed after the frames in flight, as the renderer defers its
   images. */
static void foliage_pipeline_retire(VkPipeline pipe) {
    if (!pipe) return;
    VkPipeline* hold = malloc(sizeof *hold);
    if (!hold) {
        /* the pipeline can still be in use; a leak on an out-of-memory path is safe, an early destroy is not */
        LOG_LIMIT(1, "foliage: no memory to retire the old pipeline, it is leaked\n");
        return;
    }
    *hold = pipe;
    vk_defer_call(vk_defer_pipeline_destroy, hold);
}

/* The sampler, the set layout and the pipeline layout a recorded frame may still use: destroyed after the frames in
   flight. */
typedef struct {
    VkSampler sampler;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
} FoliageHold;

static void foliage_hold_destroy(FoliageHold* hold) {
    if (hold->pl) vkDestroyPipelineLayout(g_vk.dev, hold->pl, NULL);
    if (hold->dsl) vkDestroyDescriptorSetLayout(g_vk.dev, hold->dsl, NULL);
    if (hold->sampler) vkDestroySampler(g_vk.dev, hold->sampler, NULL);
}

static void foliage_hold_destroy_deferred(void* arg) {
    FoliageHold* hold = arg;
    foliage_hold_destroy(hold);
    free(hold);
}

/* Releases the sampler, the layouts and the pipelines; the next enable makes them again. */
static void foliage_objects_free(void) {
    if (!g_foliage.sampler && !g_foliage.dsl && !g_foliage.pl && !g_foliage.pipe && !g_foliage.pipe_debug) return;
    FoliageHold* hold = malloc(sizeof *hold);
    if (!hold) {
        LOG_LIMIT(1, "foliage: no memory for the deferred drop, the drop is deferred to the next call\n");
        return;
    }
    foliage_pipeline_retire(g_foliage.pipe);
    foliage_pipeline_retire(g_foliage.pipe_debug);
    g_foliage.pipe = VK_NULL_HANDLE;
    g_foliage.pipe_debug = VK_NULL_HANDLE;
    g_foliage.format = VK_FORMAT_UNDEFINED;
    *hold = (FoliageHold){.sampler = g_foliage.sampler, .dsl = g_foliage.dsl, .pl = g_foliage.pl};
    g_foliage.sampler = VK_NULL_HANDLE;
    g_foliage.dsl = VK_NULL_HANDLE;
    g_foliage.pl = VK_NULL_HANDLE;
    vk_defer_call(foliage_hold_destroy_deferred, hold);
}

/* One linear clamp-to-edge sampler for the pass's sampled inputs. 0 when it cannot be made. */
static int foliage_sampler_make(VkSampler* out) {
    if (!out) return 0;
    *out = VK_NULL_HANDLE;
    VkSamplerCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                               .magFilter = VK_FILTER_LINEAR,
                               .minFilter = VK_FILTER_LINEAR,
                               .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                               .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                               .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                               .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                               .minLod = 0.0f,
                               .maxLod = 0.0f};
    if (!VK_OK(vkCreateSampler(g_vk.dev, &sci, NULL, out))) {
        *out = VK_NULL_HANDLE;
        return 0;
    }
    return 1;
}

/* The sampler, the set layout, the pipeline layout and the pipeline of the scene format, made on demand. 0 when one
   cannot be made. */
static int foliage_objects(VkFormat fmt) {
    if (!g_foliage.sampler && !foliage_sampler_make(&g_foliage.sampler)) return 0;
    if (!g_foliage.dsl && !(g_foliage.dsl = foliage_dsl_make())) return 0;
    if (!g_foliage.pl && !(g_foliage.pl = foliage_pl_make(g_foliage.dsl))) return 0;
    if (g_foliage.pipe && g_foliage.pipe_debug && g_foliage.format == fmt) return 1;
    VkPipeline pipe = foliage_pipe_make(g_foliage.pl, fmt, 0);
    VkPipeline pipe_debug = foliage_pipe_make(g_foliage.pl, fmt, 1);
    if (!pipe || !pipe_debug) {
        if (pipe) vkDestroyPipeline(g_vk.dev, pipe, NULL);
        if (pipe_debug) vkDestroyPipeline(g_vk.dev, pipe_debug, NULL);
        return 0;
    }
    foliage_pipeline_retire(g_foliage.pipe);
    foliage_pipeline_retire(g_foliage.pipe_debug);
    g_foliage.pipe = pipe;
    g_foliage.pipe_debug = pipe_debug;
    g_foliage.format = fmt;
    return 1;
}

static void foliage_set_write_views(VkDescriptorSet set, VkSampler sampler, const VkImageView views[4]) {
    VkDescriptorImageInfo di[4];
    VkWriteDescriptorSet wr[4];
    for (u32 i = 0; i < 4; ++i) {
        di[i] = (VkDescriptorImageInfo){sampler, views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        wr[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                       .dstSet = set,
                                       .dstBinding = i,
                                       .descriptorCount = 1,
                                       .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                       .pImageInfo = &di[i]};
    }
    vkUpdateDescriptorSets(g_vk.dev, 4, wr, 0, NULL);
}

/* The pass: one fullscreen draw into the scene colour. The caller ended the game's pass. */
static int foliage_record(Surf* scene, Surf* depth) {
    if (scene->sw == 0 || scene->sh == 0 || scene->sw != depth->sw || scene->sh != depth->sh) {
        foliage_reason(FOLIAGE_SKIP_SIZE);
        return 0;
    }
    if (!foliage_objects(scene->f.vk)) {
        foliage_reason(FOLIAGE_SKIP_PIPELINE);
        return 0;
    }
    const VkComponentMapping identity = {0};
    Surf* const albedo = g_foliage.lit.albedo;
    const int albedo_srgb = vk_srgb_as(albedo->f.vk, 0) != albedo->f.vk;
    const VkImageView albedo_view = vk_tex_view(albedo, VK_IMAGE_VIEW_TYPE_2D, albedo_srgb, &identity, 0);
    const VkImageView normal_view = vk_tex_view(g_foliage.lit.normal, VK_IMAGE_VIEW_TYPE_2D, 0, &identity, 0);
    const VkImageView depth_view = vk_tex_view(depth, VK_IMAGE_VIEW_TYPE_2D, 0, &identity, 0);
    const VkImageView shadow_view = vk_tex_view(g_foliage.lit.shadow, VK_IMAGE_VIEW_TYPE_2D, 0, &identity, 0);
    if (!albedo_view || !normal_view || !depth_view || !shadow_view) {
        foliage_reason(FOLIAGE_SKIP_VIEW);
        return 0;
    }
    VkDescriptorSet set = vk_desc_alloc(g_foliage.dsl);
    if (!set) {
        foliage_reason(FOLIAGE_SKIP_SET);
        return 0;
    }
    VkBuffer scene_buf;
    u64 scene_off;
    u8* scene_bytes = vk_stage(sizeof(FoliageScene), vk_stage_align(), &scene_buf, &scene_off);
    if (!scene_bytes) {
        foliage_reason(FOLIAGE_SKIP_SET);
        return 0;
    }
    FoliageScene uniform;
    memset(&uniform, 0, sizeof uniform);
    memcpy(uniform.world, g_foliage.lit.world, sizeof uniform.world);
    memcpy(uniform.camera, g_foliage.lit.camera, 3 * sizeof uniform.camera[0]);
    memcpy(scene_bytes, &uniform, sizeof uniform);
    const VkImageView views[4] = {albedo_view, normal_view, depth_view, shadow_view};
    foliage_set_write_views(set, g_foliage.sampler, views);
    vk_set_write_ubo(set, FOLIAGE_SCENE_BINDING, scene_buf, scene_off, sizeof uniform);
    float strength;
    __atomic_load((const float*)&g_settings.foliage_light_strength, &strength, __ATOMIC_RELAXED);
    const int debug = foliage_debug_mode(__atomic_load_n(&g_settings.foliage_debug_view, __ATOMIC_RELAXED));
    FoliagePush push;
    memset(&push, 0, sizeof push);
    memcpy(push.sun, g_foliage.lit.sun, 3 * sizeof push.sun[0]);
    push.sun[3] = g_foliage.lit.intensity * strength;
    memcpy(push.colour, g_foliage.lit.colour, 3 * sizeof push.colour[0]);
    push.colour[3] = g_foliage.lit.normal_scale;
    push.params[0] = FOLIAGE_DISTORTION;
    push.params[1] = FOLIAGE_POWER;
    push.params[2] = FOLIAGE_LEAF_WEIGHT;
    push.params[3] = FOLIAGE_GRASS_WEIGHT;
    const uint64_t leaf = foliage_leaf_mask();
    const uint64_t grass = foliage_grass_mask();
    push.leaf[0] = (uint32_t)leaf;
    push.leaf[1] = (uint32_t)(leaf >> 32);
    push.grass[0] = (uint32_t)grass;
    push.grass[1] = (uint32_t)(grass >> 32);
    memcpy(push.viewport, g_foliage.lit.viewport, sizeof push.viewport);
    push.mode[0] = (uint32_t)debug;
    const float transmission = FOLIAGE_TRANSMISSION;
    memcpy(&push.mode[1], &transmission, sizeof transmission);
    vk_render_end();
    VkCommandBuffer cb = vk_cmd();
    vk_surf_use(cb, scene, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    vk_surf_use(cb, g_foliage.lit.albedo, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vk_surf_use(cb, g_foliage.lit.normal, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vk_surf_use(cb, depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vk_surf_use(cb, g_foliage.lit.shadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    VkRenderingAttachmentInfo at = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                    .imageView = scene->att,
                                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                    .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    VkRect2D sc = {{0, 0}, {scene->sw, scene->sh}};
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                          .renderArea = sc,
                          .layerCount = 1,
                          .colorAttachmentCount = 1,
                          .pColorAttachments = &at};
    VkViewport vp = {0, 0, (float)scene->sw, (float)scene->sh, 0, 1};
    rec_CmdBeginRendering(cb, &ri);
    vk_render_forget_state();
    rec_CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, debug ? g_foliage.pipe_debug : g_foliage.pipe);
    rec_CmdSetViewport(cb, 0, 1, &vp);
    rec_CmdSetScissor(cb, 0, 1, &sc);
    rec_CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_foliage.pl, 0, 1, &set, 0, NULL);
    rec_CmdPushConstants(cb, g_foliage.pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
    rec_CmdDraw(cb, 3, 1, 0, 0);
    rec_CmdEndRendering(cb);
    vk_surf_wrote(scene);
    vk_rt_drawn(scene);
    vk_render_forget_state();
    return 1;
}

/* Clears the counts of the stats period. */
static void foliage_stats_reset(void) {
    g_foliage.frames = 0;
    g_foliage.lit_draws = 0;
    g_foliage.captured = 0;
    g_foliage.injected = 0;
    g_foliage.no_inject = 0;
    g_foliage.other_lit = 0;
    g_foliage.last_sun_i = 0.0f;
    g_foliage.last_sun_rgb[0] = g_foliage.last_sun_rgb[1] = g_foliage.last_sun_rgb[2] = 0.0f;
    g_foliage.last_strength = 0.0f;
    g_foliage.shadow_period_logged = 0;
    g_foliage.other_lit_logged = 0;
}

/* One line for each stats period: the counts, the last skip reason and the last captured sun. */
static void foliage_stats_say(void) {
    LOG("foliage: stats frames=%u lit=%u captured=%u injected=%u no_inject=%u other_lit=%u last_skip=\"%s\" sun_i=%g "
        "sun_rgb=%g,%g,%g strength=%g\n",
        g_foliage.frames, g_foliage.lit_draws, g_foliage.captured, g_foliage.injected, g_foliage.no_inject,
        g_foliage.other_lit, foliage_reason_text(g_foliage.reason), (double)g_foliage.last_sun_i,
        (double)g_foliage.last_sun_rgb[0], (double)g_foliage.last_sun_rgb[1], (double)g_foliage.last_sun_rgb[2],
        (double)g_foliage.last_strength);
    foliage_stats_reset();
}

void vk_foliage_before(GpuChannel* ch, const VkSh* fs0, Surf* const* rt, u32 n, Surf* zt) {
    if (!vk_foliage_on()) {
        foliage_stats_reset();
        g_foliage.frame_valid = 0;
        foliage_objects_free();
        return;
    }
    if (!g_foliage.frame_valid || g_foliage.frame != g_vk_present) {
        if (g_foliage.frame_valid) {
            if (foliage_no_inject(g_foliage.had_capture, g_foliage.had_match)) {
                g_foliage.no_inject++;
                foliage_reason(FOLIAGE_SKIP_NO_INJECT);
            }
            const uint32_t delta = g_vk_present - g_foliage.frame;
            g_foliage.frames += delta;
            if (foliage_stats_due(g_foliage.frames)) foliage_stats_say();
        }
        g_foliage.frame = g_vk_present;
        g_foliage.frame_valid = 1;
        g_foliage.have_lit = 0;
        g_foliage.lit = (FoliageLit){0};
        g_foliage.last_pass = (AoPassKey){0};
        g_foliage.pass_count = 0;
        g_foliage.ran_frame = 0;
        g_foliage.had_capture = 0;
        g_foliage.had_inject = 0;
        g_foliage.had_match = 0;
    }
    const int pass = foliage_pass(rt, n, zt);
    Surf* scene = (rt && n) ? rt[0] : NULL;
    if (g_foliage.have_lit && !g_foliage.ran_frame) {
        const uint64_t color_gva = scene ? scene->gva : 0;
        const uint64_t depth_gva = zt ? zt->gva : 0;
        if (foliage_inject(1, g_foliage.lit.scene_gva, g_foliage.lit.depth_gva, g_foliage.lit.pass, color_gva,
                           depth_gva, pass, g_foliage.ran_frame)) {
            g_foliage.have_lit = 0;
            g_foliage.had_match = 1;
            if (foliage_record(scene, zt)) {
                foliage_reason(FOLIAGE_SKIP_NONE);
                g_foliage.ran_frame = 1;
                g_foliage.had_inject = 1;
                g_foliage.injected++;
            }
        }
    }
    if (fs0 && fs0->hash == FOLIAGE_LIT_HASH) {
        g_foliage.lit_draws++;
        if (!g_foliage.had_capture) {
            foliage_capture(ch, fs0, rt, n, zt, pass);
            if (g_foliage.have_lit) {
                g_foliage.captured++;
                g_foliage.had_capture = 1;
            }
        } else {
            const uint64_t lit_depth_gva = g_foliage.lit.depth_gva;
            const uint64_t color_gva = scene ? scene->gva : 0;
            const uint64_t depth_gva = zt ? zt->gva : 0;
            if (!foliage_same_capture(g_foliage.lit.scene_gva, lit_depth_gva, color_gva, depth_gva)) {
                g_foliage.other_lit++;
                if (!g_foliage.other_lit_logged) {
                    g_foliage.other_lit_logged = 1;
                    LOG("foliage: a later lit draw has colour 0 at %llx and depth at %llx; the kept capture has colour "
                        "0 at %llx and depth at %llx\n",
                        (unsigned long long)color_gva, (unsigned long long)depth_gva,
                        (unsigned long long)g_foliage.lit.scene_gva, (unsigned long long)lit_depth_gva);
                }
            }
        }
    }
}

void vk_foliage_after_substitute(const VkSh* fs) {
    if (!foliage_skip_separate(vk_foliage_staged_on(), vk_bls_first_lit_program(fs))) return;
    g_foliage.have_lit = 0;
    g_foliage.ran_frame = 1;
    g_foliage.had_match = 1;
    foliage_reason(FOLIAGE_SKIP_NONE);
}

/* Releases the foliage objects at the state reset and when the setting goes off; the next enable makes them again. */
void vk_foliage_free(void) {
    foliage_objects_free();
    g_foliage.frame_valid = 0;
    g_foliage.have_lit = 0;
    g_foliage.lit = (FoliageLit){0};
    g_foliage.ran_frame = 0;
    g_foliage.had_capture = 0;
    g_foliage.had_inject = 0;
    g_foliage.had_match = 0;
}

/* One borrowed target during an Asagiri effect point: its tracked layout and the view of its image. */
typedef struct {
    VkImage image;
    VkImageLayout entry, cur;
    VkImageAspectFlags aspect;
    VkImageView view;
    int tracked;
} FoliageDirectTarget;

#define FOLIAGE_DIRECT_SRC_ACCESS (VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT)

/* The direct-path state of the active slot; created on first use inside the slot. Caller holds g_asagiri_effect_lock. */
static struct FoliageDirectSlot* foliage_direct_slot_ensure(AsagiriEffectSlot* slot) {
    if (!slot) return NULL;
    if (slot->foliage_direct) return slot->foliage_direct;
    struct FoliageDirectSlot* d = calloc(1, sizeof *d);
    if (!d) {
        LOG_LIMIT(1, "foliage: no memory for the direct foliage slot\n");
        return NULL;
    }
    d->format = VK_FORMAT_UNDEFINED;
    slot->foliage_direct = d;
    return d;
}

/* Puts a replaced direct-path pipeline on the slot's retire list: it stays alive until the slot is destroyed. */
static void foliage_direct_retire_pipeline(struct FoliageDirectSlot* d, VkPipeline pipe) {
    if (!d || !pipe) return;
    if (d->retired_pipe_count == d->retired_pipe_cap) {
        const uint32_t cap = d->retired_pipe_cap ? d->retired_pipe_cap * 2u : 8u;
        VkPipeline* grown = realloc(d->retired_pipes, cap * sizeof *grown);
        if (!grown) {
            LOG_LIMIT(1, "foliage: no memory to retire the old direct pipeline, it is leaked\n");
            return;
        }
        d->retired_pipes = grown;
        d->retired_pipe_cap = cap;
    }
    d->retired_pipes[d->retired_pipe_count++] = pipe;
}

/* The direct slot's sampler, layouts and pipelines of the scene format, made on demand. 0 on failure. */
static int foliage_direct_objects(struct FoliageDirectSlot* d, VkFormat fmt) {
    if (!d) return 0;
    if (!d->sampler && !foliage_sampler_make(&d->sampler)) return 0;
    if (!d->dsl && !(d->dsl = foliage_dsl_make())) return 0;
    if (!d->pl && !(d->pl = foliage_pl_make(d->dsl))) return 0;
    if (d->pipe && d->pipe_debug && d->format == fmt) return 1;
    VkPipeline pipe = foliage_pipe_make(d->pl, fmt, 0);
    VkPipeline pipe_debug = foliage_pipe_make(d->pl, fmt, 1);
    if (!pipe || !pipe_debug) {
        if (pipe) vkDestroyPipeline(g_vk.dev, pipe, NULL);
        if (pipe_debug) vkDestroyPipeline(g_vk.dev, pipe_debug, NULL);
        return 0;
    }
    foliage_direct_retire_pipeline(d, d->pipe);
    foliage_direct_retire_pipeline(d, d->pipe_debug);
    d->pipe = pipe;
    d->pipe_debug = pipe_debug;
    d->format = fmt;
    return 1;
}

/* Destroys the direct-path objects of one submission slot with direct Vulkan destroys. */
void vk_foliage_direct_slot_destroy(struct FoliageDirectSlot* d) {
    if (!d) return;
    if (d->pipe) vkDestroyPipeline(g_vk.dev, d->pipe, NULL);
    if (d->pipe_debug) vkDestroyPipeline(g_vk.dev, d->pipe_debug, NULL);
    for (uint32_t i = 0; i < d->retired_pipe_count; i++)
        if (d->retired_pipes[i]) vkDestroyPipeline(g_vk.dev, d->retired_pipes[i], NULL);
    free(d->retired_pipes);
    if (d->pl) vkDestroyPipelineLayout(g_vk.dev, d->pl, NULL);
    if (d->dsl) vkDestroyDescriptorSetLayout(g_vk.dev, d->dsl, NULL);
    if (d->sampler) vkDestroySampler(g_vk.dev, d->sampler, NULL);
    free(d);
}

/* One transition of an image with a barrier recorded straight into cb. */
static void foliage_direct_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect,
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

/* Moves a borrowed target to a layout for a direct use and remembers its current layout. */
static void foliage_direct_target_use(VkCommandBuffer cb, FoliageDirectTarget* target, VkImageLayout want,
                                      VkPipelineStageFlags2 stage, VkAccessFlags2 access) {
    if (!target->tracked || target->cur == want) return;
    foliage_direct_barrier(cb, target->image, target->aspect, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           FOLIAGE_DIRECT_SRC_ACCESS, target->cur, stage, access, want);
    target->cur = want;
}

/* Returns a borrowed target to the layout it had on entry, when the pass moved it. */
static void foliage_direct_target_restore(VkCommandBuffer cb, FoliageDirectTarget* target) {
    if (!target->tracked || target->cur == target->entry) return;
    foliage_direct_barrier(cb, target->image, target->aspect, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           FOLIAGE_DIRECT_SRC_ACCESS, target->cur, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           FOLIAGE_DIRECT_SRC_ACCESS, target->entry);
    target->cur = target->entry;
}

/* 1 when the scene colour format is known and can blend, as the foliage pass requires. */
static int foliage_direct_color_format_ok(VkFormat fmt) {
    if (fmt == VK_FORMAT_UNDEFINED) return 0;
    VkFormatProperties props;
    memset(&props, 0, sizeof props);
    vkGetPhysicalDeviceFormatProperties(g_vk.phys, fmt, &props);
    return (props.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) != 0;
}

int vk_foliage_record_direct(VkCommandBuffer cb, const AsagiriEffectTargets* t, const AsagiriEffectFrameState* s) {
    if (!cb || !t || !s || !s->valid) {
        LOG_LIMIT(1, "foliage: direct record skipped: missing command buffer, targets or frame state\n");
        return 0;
    }
    if (!foliage_asagiri_post_ok(vk_foliage_on(), s->bls_foliage_folded)) return 0;
    const AsagiriEffectFoliageLit* lit = &s->foliage_lit;
    if (!lit->valid) {
        LOG_LIMIT(1, "foliage: direct record skipped: the lit draw state is missing\n");
        return 0;
    }
    const AsagiriEffectTarget* sc = &t->scene_color;
    const AsagiriEffectTarget* sd = &t->scene_depth;
    const AsagiriEffectTarget* na = &t->gbuffer_albedo;
    const AsagiriEffectTarget* nn = &t->gbuffer_normal;
    const AsagiriEffectTarget* sh = &t->shadow_mask;
    if (!sc->valid || !sd->valid || !na->valid || !nn->valid || !sh->valid || !sc->image || !sd->image ||
        !na->image || !nn->image || !sh->image || !sc->width || !sc->height || !sd->width || !sd->height ||
        !na->width || !na->height || !nn->width || !nn->height || !sh->width || !sh->height) {
        LOG_LIMIT(1, "foliage: direct record skipped: a required target is missing or has no extent\n");
        return 0;
    }
    if (sc->format == VK_FORMAT_UNDEFINED || sd->format == VK_FORMAT_UNDEFINED ||
        na->format == VK_FORMAT_UNDEFINED || nn->format == VK_FORMAT_UNDEFINED ||
        sh->format == VK_FORMAT_UNDEFINED) {
        LOG_LIMIT(1, "foliage: direct record skipped: a target format is unknown\n");
        return 0;
    }
    if (!foliage_direct_color_format_ok(sc->format)) {
        LOG_LIMIT(1, "foliage: direct record skipped: the scene colour format cannot blend\n");
        return 0;
    }
    if (sc->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR || sd->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ||
        na->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR || nn->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ||
        sh->layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        LOG_LIMIT(1, "foliage: direct record skipped: a target is in the present layout\n");
        return 0;
    }
    if (sc->width != sd->width || sc->height != sd->height) {
        LOG_LIMIT(1, "foliage: direct record skipped: the scene color and depth targets are of different sizes\n");
        return 0;
    }
    if (na->width != sc->width || na->height != sc->height) {
        LOG_LIMIT(1, "foliage: direct record skipped: the albedo target is not the scene size\n");
        return 0;
    }
    if (nn->width != sc->width || nn->height != sc->height) {
        LOG_LIMIT(1, "foliage: direct record skipped: the normal target is not the scene size\n");
        return 0;
    }
    if (sc->image == sd->image || sc->image == na->image || sc->image == nn->image ||
        sc->image == sh->image || sd->image == na->image || sd->image == nn->image ||
        sd->image == sh->image || na->image == nn->image || na->image == sh->image ||
        nn->image == sh->image) {
        LOG_LIMIT(1, "foliage: direct record skipped: two targets share one image\n");
        return 0;
    }
    if (!foliage_viewport_ok(lit->viewport)) {
        LOG_LIMIT(1, "foliage: direct record skipped: the captured viewport has no area\n");
        return 0;
    }
    if (!isfinite(lit->normal_scale) || lit->normal_scale == 0.0f ||
        !foliage_light_ok(lit->colour, lit->intensity)) {
        LOG_LIMIT(1, "foliage: direct record skipped: the captured light values are not usable\n");
        return 0;
    }
    AsagiriEffectCtx* ctx = asagiri_effects_ctx();
    AsagiriEffectSlot* slot = asagiri_effects_active_slot(ctx);
    if (!slot) {
        LOG_LIMIT(1, "foliage: direct record skipped: there is no active submission slot\n");
        return 0;
    }
    struct FoliageDirectSlot* d = foliage_direct_slot_ensure(slot);
    if (!d) return 0;
    if (!foliage_direct_objects(d, sc->format)) {
        LOG_LIMIT(1, "foliage: direct record skipped: the pipelines could not be made\n");
        return 0;
    }
    const VkImageView color_view = asagiri_effects_view(ctx, sc->image, sc->format, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView depth_view = asagiri_effects_view(ctx, sd->image, sd->format, VK_IMAGE_ASPECT_DEPTH_BIT);
    const VkImageView albedo_view = asagiri_effects_view(ctx, na->image, na->format, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView normal_view = asagiri_effects_view(ctx, nn->image, nn->format, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView shadow_view = asagiri_effects_view(ctx, sh->image, sh->format, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!color_view || !depth_view || !albedo_view || !normal_view || !shadow_view) {
        LOG_LIMIT(1, "foliage: direct record skipped: an image view could not be made\n");
        return 0;
    }
    VkDescriptorSet set = asagiri_effects_desc_alloc(ctx, d->dsl);
    if (!set) {
        LOG_LIMIT(1, "foliage: direct record skipped: the descriptor set could not be allocated\n");
        return 0;
    }
    FoliageScene uniform;
    memset(&uniform, 0, sizeof uniform);
    memcpy(uniform.world, lit->world, sizeof uniform.world);
    memcpy(uniform.camera, lit->camera, 3 * sizeof uniform.camera[0]);
    VkBuffer scene_buf;
    VkDeviceSize scene_off;
    if (!asagiri_effects_ubo_write(ctx, &uniform, sizeof uniform, &scene_buf, &scene_off)) {
        LOG_LIMIT(1, "foliage: direct record skipped: the uniform slice could not be written\n");
        return 0;
    }
    const VkImageView views[4] = {albedo_view, normal_view, depth_view, shadow_view};
    foliage_set_write_views(set, d->sampler, views);
    vk_set_write_ubo(set, FOLIAGE_SCENE_BINDING, scene_buf, scene_off, sizeof uniform);
    float strength;
    __atomic_load((const float*)&g_settings.foliage_light_strength, &strength, __ATOMIC_RELAXED);
    const int debug = foliage_debug_mode(__atomic_load_n(&g_settings.foliage_debug_view, __ATOMIC_RELAXED));
    FoliagePush push;
    memset(&push, 0, sizeof push);
    memcpy(push.sun, lit->sun, 3 * sizeof push.sun[0]);
    push.sun[3] = lit->intensity * strength;
    memcpy(push.colour, lit->colour, 3 * sizeof push.colour[0]);
    push.colour[3] = lit->normal_scale;
    push.params[0] = FOLIAGE_DISTORTION;
    push.params[1] = FOLIAGE_POWER;
    push.params[2] = FOLIAGE_LEAF_WEIGHT;
    push.params[3] = FOLIAGE_GRASS_WEIGHT;
    const uint64_t leaf = foliage_leaf_mask();
    const uint64_t grass = foliage_grass_mask();
    push.leaf[0] = (uint32_t)leaf;
    push.leaf[1] = (uint32_t)(leaf >> 32);
    push.grass[0] = (uint32_t)grass;
    push.grass[1] = (uint32_t)(grass >> 32);
    memcpy(push.viewport, lit->viewport, sizeof push.viewport);
    push.mode[0] = (uint32_t)debug;
    const float transmission = FOLIAGE_TRANSMISSION;
    memcpy(&push.mode[1], &transmission, sizeof transmission);
    FoliageDirectTarget color = {.image = sc->image,
                                 .entry = sc->layout,
                                 .cur = sc->layout,
                                 .aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                                 .view = color_view,
                                 .tracked = 1};
    const int depth_has_stencil =
        sd->format == VK_FORMAT_D24_UNORM_S8_UINT || sd->format == VK_FORMAT_D32_SFLOAT_S8_UINT;
    FoliageDirectTarget depth = {.image = sd->image,
                                 .entry = sd->layout,
                                 .cur = sd->layout,
                                 .aspect = depth_has_stencil ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                                             : VK_IMAGE_ASPECT_DEPTH_BIT,
                                 .view = depth_view,
                                 .tracked = 1};
    FoliageDirectTarget albedo = {.image = na->image,
                                  .entry = na->layout,
                                  .cur = na->layout,
                                  .aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                                  .view = albedo_view,
                                  .tracked = 1};
    FoliageDirectTarget normal = {.image = nn->image,
                                  .entry = nn->layout,
                                  .cur = nn->layout,
                                  .aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                                  .view = normal_view,
                                  .tracked = 1};
    FoliageDirectTarget shadow = {.image = sh->image,
                                  .entry = sh->layout,
                                  .cur = sh->layout,
                                  .aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                                  .view = shadow_view,
                                  .tracked = 1};
    foliage_direct_target_use(cb, &color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                              VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    foliage_direct_target_use(cb, &albedo, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    foliage_direct_target_use(cb, &normal, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    foliage_direct_target_use(cb, &depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    foliage_direct_target_use(cb, &shadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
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
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, debug ? d->pipe_debug : d->pipe);
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pl, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cb, d->pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    foliage_direct_target_restore(cb, &color);
    foliage_direct_target_restore(cb, &depth);
    foliage_direct_target_restore(cb, &albedo);
    foliage_direct_target_restore(cb, &normal);
    foliage_direct_target_restore(cb, &shadow);
    return 1;
}
