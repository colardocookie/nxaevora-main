/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Graphics pipeline libraries (VK_EXT_graphics_pipeline_library): the key check, sub keys, the state fills that the
   complete guest pipeline and each library share, and the four library creates with their link. No lock is held and
   there is no global table; every Vulkan call is a member call on the device or pipeline cache passed in. */
#include "nx/gpu/vk/pipe_parts.h"
#include <stdlib.h>
#include <string.h>
#include "nx/runtime/platform/log.h"

#define PIPE_PARTS_ERROR_LINES 8u

typedef char pipe_parts_vi_key_check[sizeof(PipePartsViKey) <= PIPE_PARTS_TABLE_KEY_MAX ? 1 : -1];
typedef char pipe_parts_out_key_check[sizeof(PipePartsOutKey) <= PIPE_PARTS_TABLE_KEY_MAX ? 1 : -1];

static void fill_stage_spv(VkPipelineShaderStageCreateInfo* st, VkShaderStageFlagBits stage, VkShaderModuleCreateInfo* mod,
                           const u32* words, size_t count) {
    *mod = (VkShaderModuleCreateInfo){.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                       .codeSize = count * sizeof *words,
                                       .pCode = words};
    *st = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                            .pNext = mod,
                                            .stage = stage,
                                            .module = VK_NULL_HANDLE,
                                            .pName = "main"};
}

static void fill_rendering_view_mask(VkPipelineRenderingCreateInfo* ri, VkPipelineRobustnessCreateInfoEXT* robust,
                                     int with_robust) {
    *ri = (VkPipelineRenderingCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                          .pNext = with_robust ? robust : NULL};
    if (with_robust) pipe_parts_fill_robustness(robust);
}

static VkPipeline parts_failed(const char* kind, VkResult result) {
    (void)kind;
    (void)result;
    LOG_LIMIT(PIPE_PARTS_ERROR_LINES, "vulkan: pipe-parts: the %s part failed: %d\n", kind, (int)result);
    return VK_NULL_HANDLE;
}

static VkPipeline parts_create(const char* kind, VkPipelineCache cache, VkGraphicsPipelineCreateInfo* gi) {
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(g_vk.dev, cache, 1, gi, NULL, &p);
    if (r != VK_SUCCESS) return parts_failed(kind, r);
    return p;
}

int pipe_parts_enabled(const char* value) { return !(value && value[0] == '0' && value[1] == '\0'); }

PipeKey pipe_parts_key(void) {
    PipeKey k;
    memset(&k, 0, sizeof k);
    k.provoking_last = g_vk.has_provoking_last ? 1u : 0u;
    k.polygon = VK_POLYGON_MODE_FILL;
    return k;
}

PipePartsKeyResult pipe_parts_key_ok(const PipeKey* k, int has_provoking_last) {
    if (!k) return PIPE_PARTS_KEY_NULL;
    if (k->tcs || k->tes || k->gs) return PIPE_PARTS_KEY_TESS_GEOM;
    if (k->polygon != VK_POLYGON_MODE_FILL) return PIPE_PARTS_KEY_POLYGON;
    if (k->patch) return PIPE_PARTS_KEY_PATCH;
    if (k->provoking_last != (u32)(has_provoking_last != 0)) return PIPE_PARTS_KEY_PROVOKING;
    if (k->alpha_to_coverage) return PIPE_PARTS_KEY_ALPHA_TO_COVERAGE;
    if (k->feedback) return PIPE_PARTS_KEY_FEEDBACK;
    if (k->arrays) return PIPE_PARTS_KEY_ARRAYS;
    return PIPE_PARTS_KEY_OK;
}

static u64 parts_table_hash(const void* p, size_t n) {
    const u8* b = p;
    u64 h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 0x100000001B3ull;
    }
    h ^= h >> 32;
    h *= 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 32);
}

static PipePartsLibSlot* parts_table_slot_at(PipePartsLibSlot* slots, u32 cap, const void* key, size_t key_size) {
    u32 i = (u32)parts_table_hash(key, key_size) & (cap - 1);
    while (slots[i].key_size && (slots[i].key_size != key_size || memcmp(slots[i].key, key, key_size)))
        i = (i + 1) & (cap - 1);
    return &slots[i];
}

PipePartsLibSlot* pipe_parts_table_slot(PipePartsLibTable* t, const void* key, size_t key_size, int* is_new) {
    if (is_new) *is_new = 0;
    if (!t || !key || !key_size || key_size > PIPE_PARTS_TABLE_KEY_MAX) return NULL;
    if ((t->count + 1) * 2 > t->cap) {
        u32 cap = t->cap ? t->cap * 2 : PIPE_PARTS_TABLE_INIT, i;
        PipePartsLibSlot* grown = calloc(cap, sizeof *grown);
        if (!grown) return NULL;
        for (i = 0; i < t->cap; i++)
            if (t->slots[i].key_size)
                *parts_table_slot_at(grown, cap, t->slots[i].key, t->slots[i].key_size) = t->slots[i];
        free(t->slots);
        t->slots = grown;
        t->cap = cap;
    }
    PipePartsLibSlot* e = parts_table_slot_at(t->slots, t->cap, key, key_size);
    if (e->key_size) return e;
    memcpy(e->key, key, key_size);
    e->key_size = (u32)key_size;
    e->state = PIPE_PARTS_LIB_NONE;
    e->lib = VK_NULL_HANDLE;
    t->count++;
    if (is_new) *is_new = 1;
    return e;
}

PipePartsLibSlot* pipe_parts_vi_slot(PipePartsLibTable* t, const PipePartsViKey* key, int* is_new) {
    if (!key) {
        if (is_new) *is_new = 0;
        return NULL;
    }
    return pipe_parts_table_slot(t, key, sizeof *key, is_new);
}

PipePartsLibSlot* pipe_parts_out_slot(PipePartsLibTable* t, const PipePartsOutKey* key, int* is_new) {
    if (!key) {
        if (is_new) *is_new = 0;
        return NULL;
    }
    return pipe_parts_table_slot(t, key, sizeof *key, is_new);
}

void pipe_parts_table_free(PipePartsLibTable* t) {
    if (!t) return;
    free(t->slots);
    memset(t, 0, sizeof *t);
}

int pipe_parts_work_next(const ShipIdx* idx, u32 count, u32* cursor, u32* index) {
    if (!cursor || !index) return 0;
    if (!idx || *cursor >= count) {
        if (cursor && *cursor < count) *cursor = count;
        return 0;
    }
    for (u32 i = *cursor; i < count; i++) {
        if (!idx[i].at) continue;
        if (idx[i].stage != ST_VS && idx[i].stage != ST_FS) continue;
        *cursor = i + 1;
        *index = i;
        return 1;
    }
    *cursor = count;
    return 0;
}

u32 pipe_parts_work_total(const ShipIdx* idx, u32 count) {
    u32 cursor = 0, index = 0, total = 0;
    while (pipe_parts_work_next(idx, count, &cursor, &index)) total++;
    return total;
}

static PipePartsLinkReason parts_key_reason(PipePartsKeyResult r) {
    switch (r) {
    case PIPE_PARTS_KEY_NULL: return PIPE_PARTS_LINK_KEY_NULL;
    case PIPE_PARTS_KEY_TESS_GEOM: return PIPE_PARTS_LINK_KEY_TESS_GEOM;
    case PIPE_PARTS_KEY_POLYGON: return PIPE_PARTS_LINK_KEY_POLYGON;
    case PIPE_PARTS_KEY_PATCH: return PIPE_PARTS_LINK_KEY_PATCH;
    case PIPE_PARTS_KEY_PROVOKING: return PIPE_PARTS_LINK_KEY_PROVOKING;
    case PIPE_PARTS_KEY_ALPHA_TO_COVERAGE: return PIPE_PARTS_LINK_KEY_ALPHA_TO_COVERAGE;
    case PIPE_PARTS_KEY_FEEDBACK: return PIPE_PARTS_LINK_KEY_FEEDBACK;
    case PIPE_PARTS_KEY_ARRAYS: return PIPE_PARTS_LINK_KEY_ARRAYS;
    case PIPE_PARTS_KEY_OK:
    default: return PIPE_PARTS_LINK_OK;
    }
}

PipePartsLinkDecision pipe_parts_link_decide(const PipePartsLinkInput* in) {
    PipePartsLinkDecision d = {PIPE_PARTS_LINK_REFUSE, PIPE_PARTS_LINK_KEY_NULL};
    if (!in) return d;
    PipePartsKeyResult kr = pipe_parts_key_ok(in->k, in->has_provoking_last);
    if (kr != PIPE_PARTS_KEY_OK) {
        d.action = PIPE_PARTS_LINK_REFUSE;
        d.reason = parts_key_reason(kr);
        return d;
    }
    if (!in->ship_ready) {
        d.action = PIPE_PARTS_LINK_WAIT;
        d.reason = PIPE_PARTS_LINK_NOT_MADE;
        return d;
    }
    if (!in->vs_found || !in->fs_found) {
        d.action = PIPE_PARTS_LINK_REFUSE;
        d.reason = PIPE_PARTS_LINK_NO_INDEX;
        return d;
    }
    if (in->vs_state == PIPE_PARTS_LIB_FAILED || in->vs_state == PIPE_PARTS_LIB_UNUSABLE ||
        in->fs_state == PIPE_PARTS_LIB_FAILED || in->fs_state == PIPE_PARTS_LIB_UNUSABLE) {
        d.action = PIPE_PARTS_LINK_REFUSE;
        d.reason = PIPE_PARTS_LINK_LIB_BAD;
        return d;
    }
    if (in->vs_state == PIPE_PARTS_LIB_NONE || in->fs_state == PIPE_PARTS_LIB_NONE) {
        d.action = PIPE_PARTS_LINK_WAIT;
        d.reason = PIPE_PARTS_LINK_NOT_MADE;
        return d;
    }
    if (in->vs_state == PIPE_PARTS_LIB_MADE && in->fs_state == PIPE_PARTS_LIB_MADE) {
        d.action = PIPE_PARTS_LINK_TRY;
        d.reason = PIPE_PARTS_LINK_OK;
        return d;
    }
    return d;
}

PipePartsViKey pipe_parts_vi_key(const PipeKey* k) {
    PipePartsViKey out;
    memset(&out, 0, sizeof out);
    if (!k) return out;
    out.topo_class = k->topo_class;
    out.nattr = k->nattr;
    u32 nattr = k->nattr <= PIPE_PARTS_ATTR_MAX ? k->nattr : PIPE_PARTS_ATTR_MAX;
    for (u32 i = 0; i < nattr; i++)
        out.attr[i] = (PipePartsAttr){k->attr[i].loc, k->attr[i].binding, k->attr[i].format, k->attr[i].offset};
    out.nbind = k->nbind;
    u32 nbind = k->nbind <= PIPE_PARTS_BIND_MAX ? k->nbind : PIPE_PARTS_BIND_MAX;
    for (u32 i = 0; i < nbind; i++)
        out.bind[i] = (PipePartsBind){k->bind[i].divisor, k->bind[i].stride};
    return out;
}

PipePartsOutKey pipe_parts_out_key(const PipeKey* k) {
    PipePartsOutKey out;
    memset(&out, 0, sizeof out);
    if (!k) return out;
    out.ncolor = k->ncolor;
    out.dual_src = k->dual_src;
    out.depth = k->depth;
    out.stencil = k->stencil;
    out.logic_op = k->logic_op;
    u32 ncolor = k->ncolor <= PIPE_PARTS_COLOR_MAX ? k->ncolor : PIPE_PARTS_COLOR_MAX;
    for (u32 i = 0; i < ncolor; i++) {
        out.color[i] = k->color[i];
        out.blend[i] = (PipePartsBlend){k->blend[i].en, k->blend[i].sc, k->blend[i].dc, k->blend[i].cop,
                                        k->blend[i].sa, k->blend[i].da, k->blend[i].aop,
                                        k->fs ? k->blend[i].mask : 0};
    }
    return out;
}

void pipe_parts_fill_vi(const PipeKey* k, PipePartsViState* s) {
    if (!s) return;
    memset(s, 0, sizeof *s);
    if (!k) return;
    u32 nbind = k->nbind <= PIPE_PARTS_BIND_MAX ? k->nbind : PIPE_PARTS_BIND_MAX;
    u32 nattr = k->nattr <= PIPE_PARTS_ATTR_MAX ? k->nattr : PIPE_PARTS_ATTR_MAX;
    u32 ndv = 0;
    for (u32 i = 0; i < nbind; i++) {
        s->vb[i] = (VkVertexInputBindingDescription){.binding = i,
                                                     .stride = k->bind[i].stride,
                                                     .inputRate = k->bind[i].divisor ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                                     : VK_VERTEX_INPUT_RATE_VERTEX};
        if (k->bind[i].divisor > 1 && g_vk.has_divisor)
            s->dv[ndv++] = (VkVertexInputBindingDivisorDescriptionEXT){i, k->bind[i].divisor};
    }
    for (u32 i = 0; i < nattr; i++)
        s->va[i] = (VkVertexInputAttributeDescription){k->attr[i].loc, k->attr[i].binding, (VkFormat)k->attr[i].format,
                                                       k->attr[i].offset};
    s->dvi = (VkPipelineVertexInputDivisorStateCreateInfoEXT){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,
        .pNext = NULL,
        .vertexBindingDivisorCount = ndv,
        .pVertexBindingDivisors = s->dv};
    s->vi = (VkPipelineVertexInputStateCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .pNext = ndv ? &s->dvi : NULL,
        .vertexBindingDescriptionCount = nbind,
        .pVertexBindingDescriptions = s->vb,
        .vertexAttributeDescriptionCount = nattr,
        .pVertexAttributeDescriptions = s->va};
    s->ia = (VkPipelineInputAssemblyStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                     .topology = (VkPrimitiveTopology)k->topo_class};
    s->ndyn = 0;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE;
    if (g_vk.has_dynamic_vi) s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_VERTEX_INPUT_EXT;
    else if (k->nbind && g_vk.has_dynamic_stride) s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE;
    s->dy = (VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                               .dynamicStateCount = s->ndyn,
                                               .pDynamicStates = s->dyn};
}

void pipe_parts_fill_prerast(const PipeKey* k, PipePartsPreState* s) {
    if (!s) return;
    memset(s, 0, sizeof *s);
    if (!k) return;
    s->ts = (VkPipelineTessellationStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO,
                                                    .patchControlPoints = k->patch};
    s->vp = (VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    s->provoking = (VkPipelineRasterizationProvokingVertexStateCreateInfoEXT){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT,
        .pNext = NULL,
        .provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT};
    s->rs = (VkPipelineRasterizationStateCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .pNext = k->provoking_last ? &s->provoking : NULL,
        .depthClampEnable = k->depth_clamp,
        .polygonMode = (VkPolygonMode)k->polygon,
        .lineWidth = 1.0f};
    s->ms = (VkPipelineMultisampleStateCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        .alphaToCoverageEnable = k->alpha_to_coverage ? VK_TRUE : VK_FALSE};
    s->ndyn = 0;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_CULL_MODE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_FRONT_FACE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_LINE_WIDTH;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_BIAS;
    if (g_vk.has_pipe_parts) s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT;
    s->dy = (VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                               .dynamicStateCount = s->ndyn,
                                               .pDynamicStates = s->dyn};
}

void pipe_parts_fill_frag(const PipeKey* k, PipePartsFragState* s) {
    if (!s) return;
    memset(s, 0, sizeof *s);
    if (!k) return;
    s->ms = (VkPipelineMultisampleStateCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        .alphaToCoverageEnable = k->alpha_to_coverage ? VK_TRUE : VK_FALSE};
    s->ds = (VkPipelineDepthStencilStateCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    s->ndyn = 0;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_COMPARE_OP;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_STENCIL_OP;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_STENCIL_WRITE_MASK;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_STENCIL_REFERENCE;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_DEPTH_BOUNDS;
    if (g_vk.has_feedback_dynamic)
        s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT;
    s->dy = (VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                               .dynamicStateCount = s->ndyn,
                                               .pDynamicStates = s->dyn};
}

void pipe_parts_fill_out(const PipeKey* k, PipePartsOutState* s) {
    if (!s) return;
    memset(s, 0, sizeof *s);
    if (!k) return;
    u32 ncolor = k->ncolor <= PIPE_PARTS_COLOR_MAX ? k->ncolor : PIPE_PARTS_COLOR_MAX;
    int changed = 0;
    for (u32 i = 0; i < ncolor; i++) {
        s->cba[i] = (VkPipelineColorBlendAttachmentState){
            .blendEnable = k->blend[i].en,
            .srcColorBlendFactor = (VkBlendFactor)k->blend[i].sc,
            .dstColorBlendFactor = (VkBlendFactor)k->blend[i].dc,
            .colorBlendOp = (VkBlendOp)k->blend[i].cop,
            .srcAlphaBlendFactor = (VkBlendFactor)k->blend[i].sa,
            .dstAlphaBlendFactor = (VkBlendFactor)k->blend[i].da,
            .alphaBlendOp = (VkBlendOp)k->blend[i].aop,
            .colorWriteMask = k->fs ? k->blend[i].mask : 0};
        if (!g_vk.feat.dualSrcBlend || !k->dual_src || i != 0) {
            VkBlendFactor* f[4] = {&s->cba[i].srcColorBlendFactor, &s->cba[i].dstColorBlendFactor,
                                   &s->cba[i].srcAlphaBlendFactor, &s->cba[i].dstAlphaBlendFactor};
            for (int j = 0; j < 4; j++) {
                VkBlendFactor o = *f[j];
                *f[j] = o == VK_BLEND_FACTOR_SRC1_COLOR             ? VK_BLEND_FACTOR_SRC_COLOR
                        : o == VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR ? VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR
                        : o == VK_BLEND_FACTOR_SRC1_ALPHA           ? VK_BLEND_FACTOR_SRC_ALPHA
                        : o == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
                                                                    : o;
                changed |= *f[j] != o;
            }
        }
    }
    if (!g_vk.feat.independentBlend)
        for (u32 i = 1; i < ncolor; i++) {
            changed |= memcmp(&s->cba[i], &s->cba[0], sizeof s->cba[0]) != 0;
            s->cba[i] = s->cba[0];
        }
    if (changed)
        LOG_LIMIT(1, "vulkan: unsupported dual-source or independent blending is simplified\n");
    s->cb = (VkPipelineColorBlendStateCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .logicOpEnable = k->logic_op != 0,
        .logicOp = k->logic_op ? (VkLogicOp)(k->logic_op - 1) : VK_LOGIC_OP_COPY,
        .attachmentCount = ncolor,
        .pAttachments = s->cba};
    s->ms = (VkPipelineMultisampleStateCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        .alphaToCoverageEnable = k->alpha_to_coverage ? VK_TRUE : VK_FALSE};
    for (u32 i = 0; i < ncolor; i++) s->cf[i] = (VkFormat)k->color[i];
    s->ri = (VkPipelineRenderingCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                            .pNext = NULL,
                                            .colorAttachmentCount = ncolor,
                                            .pColorAttachmentFormats = s->cf,
                                            .depthAttachmentFormat = (VkFormat)k->depth,
                                            .stencilAttachmentFormat = (VkFormat)k->stencil};
    s->ndyn = 0;
    s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_BLEND_CONSTANTS;
    if (g_vk.has_feedback_dynamic)
        s->dyn[s->ndyn++] = VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT;
    s->dy = (VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                               .dynamicStateCount = s->ndyn,
                                               .pDynamicStates = s->dyn};
}

static void dyn_add_unique(PipePartsState* s, VkDynamicState st) {
    for (u32 i = 0; i < s->ndyn; i++)
        if (s->dyn[i] == st) return;
    if (s->ndyn < PIPE_PARTS_DYN_MAX) s->dyn[s->ndyn++] = st;
}

void pipe_parts_fill(const PipeKey* k, PipePartsState* s) {
    if (!s) return;
    memset(s, 0, sizeof *s);
    if (!k) return;
    pipe_parts_fill_vi(k, &s->vi);
    pipe_parts_fill_prerast(k, &s->pre);
    pipe_parts_fill_frag(k, &s->frag);
    pipe_parts_fill_out(k, &s->out);
    s->ndyn = 0;
    for (u32 i = 0; i < s->vi.ndyn; i++) dyn_add_unique(s, s->vi.dyn[i]);
    for (u32 i = 0; i < s->pre.ndyn; i++) dyn_add_unique(s, s->pre.dyn[i]);
    for (u32 i = 0; i < s->frag.ndyn; i++) dyn_add_unique(s, s->frag.dyn[i]);
    for (u32 i = 0; i < s->out.ndyn; i++) dyn_add_unique(s, s->out.dyn[i]);
    s->dy = (VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                               .dynamicStateCount = s->ndyn,
                                               .pDynamicStates = s->dyn};
}

void pipe_parts_fill_stages(const PipeKey* k, VkShaderModule fs, VkPipelineShaderStageCreateInfo st[5], u32* n) {
    if (!n) return;
    *n = 0;
    if (!k || !st) return;
    const VkShaderModule modules[5] = {k->vs, k->tcs, k->tes, k->gs, fs};
    const VkShaderStageFlagBits bits[5] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                           VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, VK_SHADER_STAGE_GEOMETRY_BIT,
                                           VK_SHADER_STAGE_FRAGMENT_BIT};
    for (u32 i = 0; i < 5; i++) {
        if (!modules[i]) continue;
        memset(&st[*n], 0, sizeof st[*n]);
        st[*n].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[*n].stage = bits[i];
        st[*n].module = modules[i];
        st[*n].pName = "main";
        (*n)++;
    }
}

void pipe_parts_fill_robustness(VkPipelineRobustnessCreateInfoEXT* r) {
    if (!r) return;
    *r = (VkPipelineRobustnessCreateInfoEXT){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO,
        .pNext = NULL,
        .vertexInputs = VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_ROBUST_BUFFER_ACCESS_2_EXT};
}

VkPipeline pipe_parts_vi_create(const PipeKey* k, VkPipelineCache cache) {
    if (!k) return VK_NULL_HANDLE;
    PipePartsViState st;
    pipe_parts_fill_vi(k, &st);
    int robust = g_vk.has_vertex_robustness2;
    VkPipelineRobustnessCreateInfoEXT r;
    if (robust) pipe_parts_fill_robustness(&r);
    VkGraphicsPipelineLibraryCreateInfoEXT lib = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
        .pNext = robust ? &r : NULL,
        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &lib,
                                       .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
                                       .pVertexInputState = g_vk.has_dynamic_vi ? NULL : &st.vi,
                                       .pInputAssemblyState = &st.ia,
                                       .pDynamicState = &st.dy};
    return parts_create("vertex input", cache, &gi);
}

VkPipeline pipe_parts_prerast_create(const PipeKey* k, const u32* words, size_t count, VkPipelineCache cache) {
    if (!k || !words || !count) return VK_NULL_HANDLE;
    VkPipelineLayout layout = vk_playout(0);
    if (!layout) return VK_NULL_HANDLE;
    PipePartsPreState st;
    pipe_parts_fill_prerast(k, &st);
    VkShaderModuleCreateInfo mod;
    VkPipelineShaderStageCreateInfo stage;
    fill_stage_spv(&stage, VK_SHADER_STAGE_VERTEX_BIT, &mod, words, count);
    int robust = g_vk.has_vertex_robustness2;
    VkPipelineRobustnessCreateInfoEXT r;
    VkPipelineRenderingCreateInfo ri;
    fill_rendering_view_mask(&ri, &r, robust);
    VkGraphicsPipelineLibraryCreateInfoEXT lib = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
        .pNext = &ri,
        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &lib,
                                       .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
                                       .stageCount = 1,
                                       .pStages = &stage,
                                       .pTessellationState = k->tes ? &st.ts : NULL,
                                       .pViewportState = &st.vp,
                                       .pRasterizationState = &st.rs,
                                       .pMultisampleState = &st.ms,
                                       .pDynamicState = &st.dy,
                                       .layout = layout};
    return parts_create("pre-rasterization", cache, &gi);
}

VkPipeline pipe_parts_frag_create(const PipeKey* k, const u32* words, size_t count, VkPipelineCache cache) {
    if (!k || !words || !count) return VK_NULL_HANDLE;
    VkPipelineLayout layout = vk_playout(0);
    if (!layout) return VK_NULL_HANDLE;
    PipePartsFragState st;
    pipe_parts_fill_frag(k, &st);
    VkShaderModuleCreateInfo mod;
    VkPipelineShaderStageCreateInfo stage;
    fill_stage_spv(&stage, VK_SHADER_STAGE_FRAGMENT_BIT, &mod, words, count);
    int robust = g_vk.has_vertex_robustness2;
    VkPipelineRobustnessCreateInfoEXT r;
    VkPipelineRenderingCreateInfo ri;
    fill_rendering_view_mask(&ri, &r, robust);
    VkGraphicsPipelineLibraryCreateInfoEXT lib = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
        .pNext = &ri,
        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &lib,
                                       .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
                                       .stageCount = 1,
                                       .pStages = &stage,
                                       .pMultisampleState = &st.ms,
                                       .pDepthStencilState = &st.ds,
                                       .pDynamicState = &st.dy,
                                       .layout = layout};
    return parts_create("fragment shader", cache, &gi);
}

VkPipeline pipe_parts_out_create(const PipeKey* k, VkPipelineCache cache) {
    if (!k) return VK_NULL_HANDLE;
    PipePartsOutState st;
    pipe_parts_fill_out(k, &st);
    int robust = g_vk.has_vertex_robustness2;
    VkPipelineRobustnessCreateInfoEXT r;
    if (robust) pipe_parts_fill_robustness(&r);
    st.ri.pNext = robust ? &r : NULL;
    VkGraphicsPipelineLibraryCreateInfoEXT lib = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
        .pNext = &st.ri,
        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &lib,
                                       .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
                                       .pMultisampleState = &st.ms,
                                       .pColorBlendState = &st.cb,
                                       .pDynamicState = &st.dy};
    return parts_create("fragment output", cache, &gi);
}

VkPipeline pipe_parts_link(VkPipeline vi, VkPipeline pre, VkPipeline frag, VkPipeline out, VkPipelineLayout layout,
                           VkPipelineCache cache) {
    if (!vi || !pre || !frag || !out || !layout) return VK_NULL_HANDLE;
    int robust = g_vk.has_vertex_robustness2;
    VkPipelineRobustnessCreateInfoEXT r;
    if (robust) pipe_parts_fill_robustness(&r);
    const VkPipeline libs[4] = {vi, pre, frag, out};
    VkPipelineLibraryCreateInfoKHR lib = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
                                          .pNext = robust ? &r : NULL,
                                          .libraryCount = 4,
                                          .pLibraries = libs};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &lib,
                                       .layout = layout};
    return parts_create("link", cache, &gi);
}
