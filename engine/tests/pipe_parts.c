/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Graphics pipeline libraries' pure part (gpu/vk/pipe_parts.c): the key check with each refusal reason, the vertex
   input and fragment output sub keys, and the state fills for one key. Vulkan calls are stubbed, so no device. */
#include "nx/gpu/vk/vk.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SNX_LOG_H
#define LOG_LIMIT(...) ((void)0)
VkState g_vk;
PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines;
VkPipelineLayout vk_playout(u32 arrays) {
    (void)arrays;
    return (VkPipelineLayout)(uintptr_t)1;
}
#include "nx/gpu/vk/pipe_parts.c"

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int has_dyn(const VkDynamicState* dyn, u32 n, VkDynamicState want) {
    for (u32 i = 0; i < n; i++)
        if (dyn[i] == want) return 1;
    return 0;
}

static u32 count_dyn(const VkDynamicState* dyn, u32 n, VkDynamicState want) {
    u32 c = 0;
    for (u32 i = 0; i < n; i++)
        if (dyn[i] == want) c++;
    return c;
}

static int unique_dyn(const VkDynamicState* dyn, u32 n) {
    for (u32 i = 0; i < n; i++)
        for (u32 j = i + 1; j < n; j++)
            if (dyn[i] == dyn[j]) return 0;
    return 1;
}

static PipeKey example_key(void) {
    PipeKey k;
    memset(&k, 0, sizeof k);
    k.vs = (VkShaderModule)(uintptr_t)0x11;
    k.fs = (VkShaderModule)(uintptr_t)0x22;
    k.topo_class = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    k.polygon = VK_POLYGON_MODE_FILL;
    k.provoking_last = 1;
    k.depth_clamp = 1;
    k.nattr = 2;
    k.attr[0].loc = 0;
    k.attr[0].binding = 0;
    k.attr[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    k.attr[0].offset = 0;
    k.attr[1].loc = 5;
    k.attr[1].binding = 1;
    k.attr[1].format = VK_FORMAT_R8G8B8A8_UNORM;
    k.attr[1].offset = 12;
    k.nbind = 2;
    k.bind[0].divisor = 0;
    k.bind[0].stride = 12;
    k.bind[1].divisor = 2;
    k.bind[1].stride = 8;
    k.ncolor = 2;
    k.color[0] = VK_FORMAT_R8G8B8A8_UNORM;
    k.color[1] = VK_FORMAT_R32G32B32A32_SFLOAT;
    k.depth = VK_FORMAT_D32_SFLOAT;
    k.stencil = VK_FORMAT_D24_UNORM_S8_UINT;
    k.blend[0].en = 1;
    k.blend[0].sc = VK_BLEND_FACTOR_SRC_ALPHA;
    k.blend[0].dc = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    k.blend[0].cop = VK_BLEND_OP_ADD;
    k.blend[0].sa = VK_BLEND_FACTOR_ONE;
    k.blend[0].da = VK_BLEND_FACTOR_ZERO;
    k.blend[0].aop = VK_BLEND_OP_ADD;
    k.blend[0].mask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
    k.blend[1].en = 1;
    k.blend[1].sc = VK_BLEND_FACTOR_SRC_COLOR;
    k.blend[1].dc = VK_BLEND_FACTOR_ONE;
    k.blend[1].cop = VK_BLEND_OP_SUBTRACT;
    k.blend[1].sa = VK_BLEND_FACTOR_ONE;
    k.blend[1].da = VK_BLEND_FACTOR_ZERO;
    k.blend[1].aop = VK_BLEND_OP_ADD;
    k.blend[1].mask = VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT | VK_COLOR_COMPONENT_R_BIT;
    k.logic_op = (u32)VK_LOGIC_OP_XOR + 1;
    return k;
}

static void test_key_ok(void) {
    PipeKey k = example_key();
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_OK);
    k.provoking_last = 0;
    CHECK(pipe_parts_key_ok(&k, 0) == PIPE_PARTS_KEY_OK);
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_PROVOKING);
    CHECK(pipe_parts_key_ok(NULL, 1) == PIPE_PARTS_KEY_NULL);
    k = example_key();
    k.tcs = (VkShaderModule)(uintptr_t)1;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_TESS_GEOM);
    k = example_key();
    k.tes = (VkShaderModule)(uintptr_t)1;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_TESS_GEOM);
    k = example_key();
    k.gs = (VkShaderModule)(uintptr_t)1;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_TESS_GEOM);
    k = example_key();
    k.polygon = VK_POLYGON_MODE_LINE;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_POLYGON);
    k = example_key();
    k.patch = 4;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_PATCH);
    k = example_key();
    k.alpha_to_coverage = 1;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_ALPHA_TO_COVERAGE);
    k = example_key();
    k.feedback = 1;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_FEEDBACK);
    k = example_key();
    k.arrays = 1;
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_ARRAYS);
}

static void test_vi_key(void) {
    PipeKey base = example_key();
    PipePartsViKey v = pipe_parts_vi_key(&base);
    CHECK(v.topo_class == base.topo_class && v.nattr == base.nattr && v.nbind == base.nbind);
    CHECK(v.attr[0].format == VK_FORMAT_R32G32B32_SFLOAT && v.attr[1].offset == 12);
    CHECK(v.attr[2].loc == 0 && v.attr[2].binding == 0 && v.attr[2].format == 0 && v.attr[2].offset == 0);
    CHECK(v.bind[1].divisor == 2 && v.bind[1].stride == 8);
    CHECK(v.bind[2].divisor == 0 && v.bind[2].stride == 0);

    PipeKey other = base;
    other.vs = (VkShaderModule)(uintptr_t)0x55;
    other.fs = VK_NULL_HANDLE;
    other.polygon = VK_POLYGON_MODE_LINE;
    other.depth_clamp = 0;
    other.patch = 3;
    other.provoking_last = 0;
    other.alpha_to_coverage = 1;
    other.feedback = 1;
    other.arrays = 31;
    other.ncolor = 1;
    other.color[0] = VK_FORMAT_B8G8R8A8_UNORM;
    other.depth = VK_FORMAT_D16_UNORM;
    other.stencil = VK_FORMAT_UNDEFINED;
    other.blend[0].en = 0;
    other.logic_op = 5;
    PipePartsViKey vo = pipe_parts_vi_key(&other);
    CHECK(memcmp(&v, &vo, sizeof v) == 0);

    other = base;
    other.attr[5].format = VK_FORMAT_R32_SFLOAT;
    other.bind[7].stride = 99;
    other.attr[31].offset = 77;
    PipePartsViKey vd = pipe_parts_vi_key(&other);
    CHECK(memcmp(&v, &vd, sizeof v) == 0);

#define VI_DIFF(field)                                                                                                 \
    do {                                                                                                               \
        PipeKey d = base;                                                                                              \
        d.field;                                                                                                       \
        PipePartsViKey vd = pipe_parts_vi_key(&d);                                                                     \
        CHECK(memcmp(&v, &vd, sizeof v) != 0);                                                                         \
    } while (0)
    VI_DIFF(topo_class = VK_PRIMITIVE_TOPOLOGY_LINE_LIST);
    VI_DIFF(nattr = 3);
    VI_DIFF(attr[0].loc = 1);
    VI_DIFF(attr[0].binding = 1);
    VI_DIFF(attr[1].format = VK_FORMAT_R16G16B16A16_SFLOAT);
    VI_DIFF(attr[1].offset = 16);
    VI_DIFF(nbind = 3);
    VI_DIFF(bind[0].divisor = 1);
    VI_DIFF(bind[1].stride = 16);
#undef VI_DIFF
}

static void test_out_key(void) {
    PipeKey base = example_key();
    PipePartsOutKey o = pipe_parts_out_key(&base);
    CHECK(o.ncolor == 2 && o.color[0] == VK_FORMAT_R8G8B8A8_UNORM && o.depth == VK_FORMAT_D32_SFLOAT &&
          o.stencil == VK_FORMAT_D24_UNORM_S8_UINT && o.logic_op == base.logic_op);
    CHECK(o.blend[0].en == 1 && o.blend[0].sc == VK_BLEND_FACTOR_SRC_ALPHA && o.blend[0].mask == base.blend[0].mask);
    CHECK(o.blend[2].mask == 0 && o.color[2] == 0);

    PipeKey other = base;
    other.vs = (VkShaderModule)(uintptr_t)0x77;
    other.topo_class = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    other.polygon = VK_POLYGON_MODE_POINT;
    other.depth_clamp = 0;
    other.patch = 5;
    other.provoking_last = 0;
    other.alpha_to_coverage = 1;
    other.feedback = 1;
    other.arrays = 7;
    other.nattr = 0;
    other.nbind = 0;
    PipePartsOutKey oo = pipe_parts_out_key(&other);
    CHECK(memcmp(&o, &oo, sizeof o) == 0);

    other = base;
    other.color[6] = VK_FORMAT_R32_SFLOAT;
    other.blend[7].mask = 15;
    oo = pipe_parts_out_key(&other);
    CHECK(memcmp(&o, &oo, sizeof o) == 0);

    other = base;
    other.fs = VK_NULL_HANDLE;
    PipePartsOutKey nofs = pipe_parts_out_key(&other);
    CHECK(nofs.blend[0].mask == 0 && nofs.blend[1].mask == 0);
    CHECK(nofs.blend[0].en == base.blend[0].en && nofs.blend[0].sc == base.blend[0].sc);
    CHECK(memcmp(&o, &nofs, sizeof o) != 0);

#define OUT_DIFF(field)                                                                                                \
    do {                                                                                                               \
        PipeKey d = base;                                                                                              \
        d.field;                                                                                                       \
        PipePartsOutKey od = pipe_parts_out_key(&d);                                                                   \
        CHECK(memcmp(&o, &od, sizeof o) != 0);                                                                         \
    } while (0)
    OUT_DIFF(ncolor = 3);
    OUT_DIFF(color[0] = VK_FORMAT_B8G8R8A8_UNORM);
    OUT_DIFF(color[1] = VK_FORMAT_R16G16B16A16_SFLOAT);
    OUT_DIFF(depth = VK_FORMAT_D16_UNORM);
    OUT_DIFF(stencil = VK_FORMAT_UNDEFINED);
    OUT_DIFF(blend[1].en = 0);
    OUT_DIFF(blend[1].sc = VK_BLEND_FACTOR_DST_COLOR);
    OUT_DIFF(blend[1].dc = VK_BLEND_FACTOR_SRC_ALPHA);
    OUT_DIFF(blend[1].cop = VK_BLEND_OP_REVERSE_SUBTRACT);
    OUT_DIFF(blend[1].sa = VK_BLEND_FACTOR_SRC_ALPHA);
    OUT_DIFF(blend[1].da = VK_BLEND_FACTOR_SRC_COLOR);
    OUT_DIFF(blend[1].aop = VK_BLEND_OP_MIN);
    OUT_DIFF(blend[1].mask = 1);
    OUT_DIFF(logic_op = 1);
    OUT_DIFF(dual_src = 1);
#undef OUT_DIFF
}

static void test_dual_src(void) {
    const u32 factors[] = {VK_BLEND_FACTOR_SRC1_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR,
                           VK_BLEND_FACTOR_SRC1_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA};
    g_vk.props.limits.maxFragmentDualSrcAttachments = 1;
    g_vk.feat.dualSrcBlend = 1;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            u32 f[4] = {0};
            f[j] = factors[i];
            CHECK(vk_dual_src(0xff, 1, f[0], f[1], VK_BLEND_OP_ADD, f[2], f[3], VK_BLEND_OP_MIN) == (j < 2));
            CHECK(vk_dual_src(0xff, 1, f[0], f[1], VK_BLEND_OP_MIN, f[2], f[3], VK_BLEND_OP_ADD) == (j >= 2));
            CHECK(vk_dual_src(0xff, 1, f[0], f[1], VK_BLEND_OP_SUBTRACT, f[2], f[3], VK_BLEND_OP_MAX) == (j < 2));
            CHECK(vk_dual_src(0xff, 1, f[0], f[1], VK_BLEND_OP_MAX, f[2], f[3], VK_BLEND_OP_SUBTRACT) == (j >= 2));
            CHECK(!vk_dual_src(0xff, 0, f[0], f[1], VK_BLEND_OP_ADD, f[2], f[3], VK_BLEND_OP_ADD));
        }
    CHECK(!vk_dual_src(0xff, 1, VK_BLEND_FACTOR_SRC_COLOR, 0, VK_BLEND_OP_ADD, 0, 0, VK_BLEND_OP_ADD));
    CHECK(!vk_dual_src(0xfff, 1, factors[0], 0, VK_BLEND_OP_ADD, 0, 0, VK_BLEND_OP_ADD));
    CHECK(!vk_dual_src(0xf, 1, factors[0], 0, VK_BLEND_OP_ADD, 0, 0, VK_BLEND_OP_ADD));
    PipeKey normal = example_key();
    normal.ncolor = 1;
    normal.blend[0].sc = factors[0];
    PipeKey dual = normal;
    dual.dual_src = vk_dual_src(0xff, 1, factors[0], 0, VK_BLEND_OP_ADD, 0, 0, VK_BLEND_OP_ADD);
    CHECK(memcmp(&dual, &normal, sizeof dual));
    PipePartsOutState state;
    pipe_parts_fill_out(&dual, &state);
    CHECK(state.cba[0].srcColorBlendFactor == VK_BLEND_FACTOR_SRC1_COLOR);
    pipe_parts_fill_out(&normal, &state);
    CHECK(state.cba[0].srcColorBlendFactor == VK_BLEND_FACTOR_SRC_COLOR);
    g_vk.feat.dualSrcBlend = 0;
    CHECK(!vk_dual_src(0xff, 1, factors[0], 0, VK_BLEND_OP_ADD, 0, 0, VK_BLEND_OP_ADD));
    pipe_parts_fill_out(&dual, &state);
    CHECK(state.cba[0].srcColorBlendFactor == VK_BLEND_FACTOR_SRC_COLOR);
}

static void test_fill(void) {
    PipeKey k = example_key();
    g_vk.has_divisor = 1;
    g_vk.has_dynamic_stride = 1;
    g_vk.has_pipe_parts = 0;
    g_vk.has_feedback_dynamic = 0;
    g_vk.feat.dualSrcBlend = 1;
    g_vk.feat.independentBlend = 1;
    PipePartsState p;
    pipe_parts_fill(&k, &p);

    CHECK(p.vi.vi.vertexBindingDescriptionCount == 2);
    CHECK(p.vi.vb[0].binding == 0 && p.vi.vb[0].stride == 12 &&
          p.vi.vb[0].inputRate == VK_VERTEX_INPUT_RATE_VERTEX);
    CHECK(p.vi.vb[1].binding == 1 && p.vi.vb[1].stride == 8 &&
          p.vi.vb[1].inputRate == VK_VERTEX_INPUT_RATE_INSTANCE);
    CHECK(p.vi.dvi.vertexBindingDivisorCount == 1 && p.vi.dv[0].binding == 1 && p.vi.dv[0].divisor == 2);
    CHECK(p.vi.vi.pNext == &p.vi.dvi && p.vi.dvi.pNext == NULL);
    CHECK(p.vi.vi.vertexAttributeDescriptionCount == 2);
    CHECK(p.vi.va[0].location == 0 && p.vi.va[0].binding == 0 &&
          p.vi.va[0].format == VK_FORMAT_R32G32B32_SFLOAT && p.vi.va[0].offset == 0);
    CHECK(p.vi.va[1].location == 5 && p.vi.va[1].binding == 1 && p.vi.va[1].format == VK_FORMAT_R8G8B8A8_UNORM &&
          p.vi.va[1].offset == 12);
    CHECK(p.vi.ia.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    CHECK(p.vi.dy.dynamicStateCount == 3);
    CHECK(has_dyn(p.vi.dyn, p.vi.ndyn, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY));
    CHECK(has_dyn(p.vi.dyn, p.vi.ndyn, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE));
    CHECK(has_dyn(p.vi.dyn, p.vi.ndyn, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE));
    CHECK(!has_dyn(p.vi.dyn, p.vi.ndyn, VK_DYNAMIC_STATE_VERTEX_INPUT_EXT));
    g_vk.has_dynamic_vi = 1;
    PipePartsViState dyn;
    pipe_parts_fill_vi(&k, &dyn);
    CHECK(dyn.ndyn == 3 && has_dyn(dyn.dyn, dyn.ndyn, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY));
    CHECK(has_dyn(dyn.dyn, dyn.ndyn, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE));
    CHECK(has_dyn(dyn.dyn, dyn.ndyn, VK_DYNAMIC_STATE_VERTEX_INPUT_EXT));
    CHECK(!has_dyn(dyn.dyn, dyn.ndyn, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE));
    PipeKey a = k, b = k;
    b.attr[0].offset++;
    b.bind[0].stride++;
    vk_pipe_key_strip_vi(&a);
    vk_pipe_key_strip_vi(&b);
    PipePartsViKey ka = pipe_parts_vi_key(&a), kb = pipe_parts_vi_key(&b);
    CHECK(!memcmp(&ka, &kb, sizeof ka));
    g_vk.has_dynamic_vi = 0;

    CHECK(p.pre.rs.depthClampEnable == 1 && p.pre.rs.polygonMode == VK_POLYGON_MODE_FILL);
    CHECK(p.pre.rs.pNext == &p.pre.provoking);
    CHECK(p.pre.provoking.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT);
    CHECK(p.pre.ms.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT);
    CHECK(memcmp(&p.pre.ms, &p.frag.ms, sizeof p.pre.ms) == 0);
    CHECK(memcmp(&p.pre.ms, &p.out.ms, sizeof p.pre.ms) == 0);
    CHECK(!has_dyn(p.pre.dyn, p.pre.ndyn, VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT));
    CHECK(has_dyn(p.pre.dyn, p.pre.ndyn, VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT));
    CHECK(has_dyn(p.pre.dyn, p.pre.ndyn, VK_DYNAMIC_STATE_DEPTH_BIAS));
    CHECK(p.frag.ds.sType == VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    CHECK(p.frag.dy.dynamicStateCount == 10);
    CHECK(has_dyn(p.frag.dyn, p.frag.ndyn, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE));
    CHECK(has_dyn(p.frag.dyn, p.frag.ndyn, VK_DYNAMIC_STATE_DEPTH_BOUNDS));

    CHECK(p.out.ri.colorAttachmentCount == 2);
    CHECK(p.out.ri.pColorAttachmentFormats == p.out.cf);
    CHECK(p.out.cf[0] == VK_FORMAT_R8G8B8A8_UNORM && p.out.cf[1] == VK_FORMAT_R32G32B32A32_SFLOAT);
    CHECK(p.out.ri.depthAttachmentFormat == VK_FORMAT_D32_SFLOAT);
    CHECK(p.out.ri.stencilAttachmentFormat == VK_FORMAT_D24_UNORM_S8_UINT);
    CHECK(p.out.cb.attachmentCount == 2 && p.out.cb.pAttachments == p.out.cba);
    CHECK(p.out.cb.logicOpEnable == VK_TRUE && p.out.cb.logicOp == VK_LOGIC_OP_XOR);
    CHECK(p.out.cba[0].blendEnable == 1 && p.out.cba[0].srcColorBlendFactor == VK_BLEND_FACTOR_SRC_ALPHA &&
          p.out.cba[0].dstColorBlendFactor == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA &&
          p.out.cba[0].colorBlendOp == VK_BLEND_OP_ADD && p.out.cba[0].srcAlphaBlendFactor == VK_BLEND_FACTOR_ONE &&
          p.out.cba[0].dstAlphaBlendFactor == VK_BLEND_FACTOR_ZERO && p.out.cba[0].alphaBlendOp == VK_BLEND_OP_ADD &&
          p.out.cba[0].colorWriteMask == k.blend[0].mask);
    CHECK(p.out.cba[1].srcColorBlendFactor == VK_BLEND_FACTOR_SRC_COLOR &&
          p.out.cba[1].dstColorBlendFactor == VK_BLEND_FACTOR_ONE &&
          p.out.cba[1].colorBlendOp == VK_BLEND_OP_SUBTRACT && p.out.cba[1].colorWriteMask == k.blend[1].mask);
    CHECK(has_dyn(p.out.dyn, p.out.ndyn, VK_DYNAMIC_STATE_BLEND_CONSTANTS));
    CHECK(!has_dyn(p.out.dyn, p.out.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT));
    CHECK(unique_dyn(p.dyn, p.ndyn));

    CHECK(p.dy.dynamicStateCount == p.ndyn && p.dy.pDynamicStates == p.dyn);
    CHECK(p.ndyn == 3 + 8 + 10 + 1);
    CHECK(has_dyn(p.dyn, p.ndyn, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE));

    PipeKey nofs = k;
    nofs.fs = VK_NULL_HANDLE;
    PipePartsState pn;
    pipe_parts_fill(&nofs, &pn);
    CHECK(pn.out.cba[0].colorWriteMask == 0 && pn.out.cba[1].colorWriteMask == 0);
    CHECK(pn.out.cba[0].srcColorBlendFactor == VK_BLEND_FACTOR_SRC_ALPHA &&
          pn.out.cba[1].dstColorBlendFactor == VK_BLEND_FACTOR_ONE);

    PipeKey nobind = k;
    nobind.nbind = 0;
    PipePartsState pb;
    pipe_parts_fill(&nobind, &pb);
    CHECK(pb.vi.ndyn == 2);
    CHECK(!has_dyn(pb.vi.dyn, pb.vi.ndyn, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE));
    CHECK(!has_dyn(pb.dyn, pb.ndyn, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE));

    g_vk.has_pipe_parts = 1;
    g_vk.has_feedback_dynamic = 1;
    PipePartsState pd;
    pipe_parts_fill(&k, &pd);
    CHECK(pd.pre.ndyn == 9 && has_dyn(pd.pre.dyn, pd.pre.ndyn, VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT));
    CHECK(pd.frag.ndyn == 11 &&
          has_dyn(pd.frag.dyn, pd.frag.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT));
    CHECK(pd.out.ndyn == 2 &&
          has_dyn(pd.out.dyn, pd.out.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT));
    CHECK(pd.pre.rs.depthClampEnable == 1);
    CHECK(pd.ndyn == PIPE_PARTS_DYN_MAX && pd.dy.dynamicStateCount == PIPE_PARTS_DYN_MAX);
    CHECK(pd.ndyn == 24);
    CHECK(unique_dyn(pd.dyn, pd.ndyn));
    CHECK(count_dyn(pd.dyn, pd.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT) == 1);
    CHECK(has_dyn(pd.dyn, pd.ndyn, VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT));
    CHECK(has_dyn(pd.dyn, pd.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT));
    /* the switch off: the union is below its limit, so a repeated state would stay in it */
    g_vk.has_pipe_parts = 0;
    PipePartsState po;
    pipe_parts_fill(&k, &po);
    CHECK(po.ndyn == 23 && unique_dyn(po.dyn, po.ndyn));
    CHECK(count_dyn(po.dyn, po.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT) == 1);
    g_vk.has_pipe_parts = 1;
    g_vk.has_feedback_dynamic = 0;
    PipePartsState pf;
    pipe_parts_fill(&k, &pf);
    CHECK(pf.pre.ndyn == 9 && pf.frag.ndyn == 10 && pf.out.ndyn == 1);
    CHECK(pf.ndyn == 23 && unique_dyn(pf.dyn, pf.ndyn));
    CHECK(!has_dyn(pf.frag.dyn, pf.frag.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT));
    CHECK(!has_dyn(pf.dyn, pf.ndyn, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT));
    g_vk.has_pipe_parts = 0;
    g_vk.has_feedback_dynamic = 0;
}

static void test_stages_and_robustness(void) {
    PipeKey k = example_key();
    VkPipelineShaderStageCreateInfo st[5];
    u32 n = 0;
    pipe_parts_fill_stages(&k, (VkShaderModule)(uintptr_t)0x33, st, &n);
    CHECK(n == 2);
    CHECK(st[0].stage == VK_SHADER_STAGE_VERTEX_BIT && st[0].module == k.vs && st[0].pName != NULL &&
          !strcmp(st[0].pName, "main"));
    CHECK(st[1].stage == VK_SHADER_STAGE_FRAGMENT_BIT && st[1].module == (VkShaderModule)(uintptr_t)0x33);
    VkPipelineRobustnessCreateInfoEXT r;
    pipe_parts_fill_robustness(&r);
    CHECK(r.sType == VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO &&
          r.vertexInputs == VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_ROBUST_BUFFER_ACCESS_2_EXT);
}

static void test_parts_key(void) {
    PipeKey want;
    memset(&want, 0, sizeof want);
    want.polygon = VK_POLYGON_MODE_FILL;
    g_vk.has_provoking_last = 0;
    PipeKey k = pipe_parts_key();
    CHECK(!memcmp(&k, &want, sizeof k));
    CHECK(pipe_parts_key_ok(&k, 0) == PIPE_PARTS_KEY_OK);
    g_vk.has_provoking_last = 1;
    want.provoking_last = 1;
    k = pipe_parts_key();
    CHECK(!memcmp(&k, &want, sizeof k));
    CHECK(pipe_parts_key_ok(&k, 1) == PIPE_PARTS_KEY_OK);
    CHECK(pipe_parts_key_ok(&k, 0) == PIPE_PARTS_KEY_PROVOKING);
    g_vk.has_provoking_last = 0;
}

static void test_lib_table(void) {
    PipePartsLibTable t = {0};
    int is_new = -1;
    PipePartsViKey k1;
    memset(&k1, 0, sizeof k1);
    k1.topo_class = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    k1.nattr = 1;
    k1.attr[0] = (PipePartsAttr){0, 0, (u32)VK_FORMAT_R8G8B8A8_UNORM, 0};
    PipePartsLibSlot* s1 = pipe_parts_vi_slot(&t, &k1, &is_new);
    CHECK(s1 && is_new == 1 && s1->state == PIPE_PARTS_LIB_NONE && !s1->lib);
    CHECK(t.count == 1 && t.cap == PIPE_PARTS_TABLE_INIT);
    is_new = 1;
    CHECK(pipe_parts_table_slot(&t, &k1, sizeof k1, &is_new) == s1 && is_new == 0);
    s1->state = PIPE_PARTS_LIB_FAILED;
    s1->lib = VK_NULL_HANDLE;
    is_new = -1;
    CHECK(pipe_parts_vi_slot(&t, &k1, &is_new) == s1 && is_new == 0 && s1->state == PIPE_PARTS_LIB_FAILED);
    PipePartsViKey k2 = k1;
    u32 bucket = (u32)parts_table_hash(&k1, sizeof k1) & (PIPE_PARTS_TABLE_INIT - 1);
    int hit_bucket = 0;
    for (u32 off = 1; off < 100000 && !hit_bucket; off++) {
        k2.attr[0].offset = off;
        if (((u32)parts_table_hash(&k2, sizeof k2) & (PIPE_PARTS_TABLE_INIT - 1)) == bucket) hit_bucket = 1;
    }
    CHECK(hit_bucket && memcmp(&k1, &k2, sizeof k1) != 0);
    is_new = 0;
    PipePartsLibSlot* s2 = pipe_parts_vi_slot(&t, &k2, &is_new);
    CHECK(s2 && is_new == 1 && s2 != s1 && t.count == 2);
    is_new = 1;
    CHECK(pipe_parts_vi_slot(&t, &k2, &is_new) == s2 && is_new == 0);
    CHECK(pipe_parts_vi_slot(&t, &k1, &is_new) == s1 && is_new == 0);
    pipe_parts_table_free(&t);
    CHECK(!t.slots && !t.cap && !t.count);

    PipePartsLibTable o = {0};
    PipePartsOutKey keys[100];
    memset(keys, 0, sizeof keys);
    for (u32 i = 0; i < 100; i++) {
        keys[i].ncolor = i % 8;
        keys[i].color[0] = i;
        keys[i].logic_op = i + 1;
        int fresh = 0;
        PipePartsLibSlot* e = pipe_parts_out_slot(&o, &keys[i], &fresh);
        CHECK(e != NULL && fresh == 1);
        if (e) {
            e->state = PIPE_PARTS_LIB_MADE;
            e->lib = (VkPipeline)(uintptr_t)(i + 1);
        }
    }
    CHECK(o.count == 100 && o.cap > PIPE_PARTS_TABLE_INIT);
    for (u32 i = 0; i < 100; i++) {
        int fresh = -1;
        PipePartsLibSlot* e = pipe_parts_out_slot(&o, &keys[i], &fresh);
        CHECK(e && fresh == 0 && e->state == PIPE_PARTS_LIB_MADE && e->lib == (VkPipeline)(uintptr_t)(i + 1));
    }
    CHECK(!pipe_parts_table_slot(NULL, &k1, sizeof k1, &is_new));
    CHECK(!pipe_parts_table_slot(&t, NULL, sizeof k1, &is_new));
    CHECK(!pipe_parts_vi_slot(&t, NULL, &is_new));
    CHECK(!pipe_parts_out_slot(NULL, &keys[0], &is_new));
    pipe_parts_table_free(&o);
    pipe_parts_table_free(NULL);
}

static void test_work_cursor(void) {
    ShipIdx items[8];
    memset(items, 0, sizeof items);
    items[0].stage = ST_VS;
    items[1].stage = ST_TCS;
    items[1].at = 0x11;
    items[2].stage = ST_VS;
    items[2].at = 0x22;
    items[3].stage = ST_GS;
    items[3].at = 0x33;
    items[4].stage = ST_FS;
    items[4].at = 0x44;
    items[5].stage = ST_FS;
    items[6].stage = ST_TES;
    items[6].at = 0x66;
    items[7].stage = ST_FS;
    items[7].at = 0x77;
    u32 cursor = 0, index = 0;
    CHECK(pipe_parts_work_next(items, 8, &cursor, &index) && index == 2 && cursor == 3);
    CHECK(pipe_parts_work_next(items, 8, &cursor, &index) && index == 4 && cursor == 5);
    CHECK(pipe_parts_work_next(items, 8, &cursor, &index) && index == 7 && cursor == 8);
    CHECK(!pipe_parts_work_next(items, 8, &cursor, &index) && cursor == 8);
    CHECK(pipe_parts_work_total(items, 8) == 3);
    ShipIdx empty[2];
    memset(empty, 0, sizeof empty);
    CHECK(pipe_parts_work_total(empty, 2) == 0);
    cursor = 0;
    CHECK(!pipe_parts_work_next(empty, 2, &cursor, &index) && cursor == 2);
    CHECK(!pipe_parts_work_next(NULL, 0, &cursor, &index));
    CHECK(!pipe_parts_work_next(items, 8, NULL, &index));
    CHECK(!pipe_parts_work_next(items, 8, &cursor, NULL));
}

static void test_link_decide(void) {
    PipeKey base = example_key();
    PipePartsLinkInput in = {.k = &base,
                             .has_provoking_last = 1,
                             .ship_ready = 1,
                             .vs_found = 1,
                             .vs_state = PIPE_PARTS_LIB_MADE,
                             .fs_found = 1,
                             .fs_state = PIPE_PARTS_LIB_MADE};
    PipePartsLinkDecision d = pipe_parts_link_decide(&in);
    CHECK(d.action == PIPE_PARTS_LINK_TRY && d.reason == PIPE_PARTS_LINK_OK);
    d = pipe_parts_link_decide(NULL);
    CHECK(d.action == PIPE_PARTS_LINK_REFUSE && d.reason == PIPE_PARTS_LINK_KEY_NULL);
    in.k = NULL;
    d = pipe_parts_link_decide(&in);
    CHECK(d.action == PIPE_PARTS_LINK_REFUSE && d.reason == PIPE_PARTS_LINK_KEY_NULL);
#define KEY_REFUSE(field, want)                                                                                        \
    do {                                                                                                               \
        PipeKey q = base;                                                                                              \
        q.field;                                                                                                       \
        in.k = &q;                                                                                                     \
        d = pipe_parts_link_decide(&in);                                                                               \
        CHECK(d.action == PIPE_PARTS_LINK_REFUSE && d.reason == (want));                                               \
    } while (0)
    KEY_REFUSE(tcs = (VkShaderModule)(uintptr_t)1, PIPE_PARTS_LINK_KEY_TESS_GEOM);
    KEY_REFUSE(tes = (VkShaderModule)(uintptr_t)1, PIPE_PARTS_LINK_KEY_TESS_GEOM);
    KEY_REFUSE(gs = (VkShaderModule)(uintptr_t)1, PIPE_PARTS_LINK_KEY_TESS_GEOM);
    KEY_REFUSE(polygon = VK_POLYGON_MODE_LINE, PIPE_PARTS_LINK_KEY_POLYGON);
    KEY_REFUSE(patch = 4, PIPE_PARTS_LINK_KEY_PATCH);
    KEY_REFUSE(provoking_last = 0, PIPE_PARTS_LINK_KEY_PROVOKING);
    KEY_REFUSE(alpha_to_coverage = 1, PIPE_PARTS_LINK_KEY_ALPHA_TO_COVERAGE);
    KEY_REFUSE(feedback = 1, PIPE_PARTS_LINK_KEY_FEEDBACK);
    KEY_REFUSE(arrays = 1, PIPE_PARTS_LINK_KEY_ARRAYS);
#undef KEY_REFUSE
    in.k = &base;
#define STATE_DECIDE(vs, fs, act, why)                                                                                 \
    do {                                                                                                               \
        in.vs_state = (vs);                                                                                            \
        in.fs_state = (fs);                                                                                            \
        d = pipe_parts_link_decide(&in);                                                                               \
        CHECK(d.action == (act) && d.reason == (why));                                                                 \
    } while (0)
    STATE_DECIDE(PIPE_PARTS_LIB_NONE, PIPE_PARTS_LIB_MADE, PIPE_PARTS_LINK_WAIT, PIPE_PARTS_LINK_NOT_MADE);
    STATE_DECIDE(PIPE_PARTS_LIB_MADE, PIPE_PARTS_LIB_NONE, PIPE_PARTS_LINK_WAIT, PIPE_PARTS_LINK_NOT_MADE);
    STATE_DECIDE(PIPE_PARTS_LIB_FAILED, PIPE_PARTS_LIB_MADE, PIPE_PARTS_LINK_REFUSE, PIPE_PARTS_LINK_LIB_BAD);
    STATE_DECIDE(PIPE_PARTS_LIB_UNUSABLE, PIPE_PARTS_LIB_MADE, PIPE_PARTS_LINK_REFUSE, PIPE_PARTS_LINK_LIB_BAD);
    STATE_DECIDE(PIPE_PARTS_LIB_MADE, PIPE_PARTS_LIB_FAILED, PIPE_PARTS_LINK_REFUSE, PIPE_PARTS_LINK_LIB_BAD);
    STATE_DECIDE(PIPE_PARTS_LIB_MADE, PIPE_PARTS_LIB_UNUSABLE, PIPE_PARTS_LINK_REFUSE, PIPE_PARTS_LINK_LIB_BAD);
    STATE_DECIDE(PIPE_PARTS_LIB_FAILED, PIPE_PARTS_LIB_NONE, PIPE_PARTS_LINK_REFUSE, PIPE_PARTS_LINK_LIB_BAD);
    STATE_DECIDE(PIPE_PARTS_LIB_MADE, PIPE_PARTS_LIB_MADE, PIPE_PARTS_LINK_TRY, PIPE_PARTS_LINK_OK);
#undef STATE_DECIDE
    in.vs_found = 0;
    d = pipe_parts_link_decide(&in);
    CHECK(d.action == PIPE_PARTS_LINK_REFUSE && d.reason == PIPE_PARTS_LINK_NO_INDEX);
    in.vs_found = 1;
    in.fs_found = 0;
    d = pipe_parts_link_decide(&in);
    CHECK(d.action == PIPE_PARTS_LINK_REFUSE && d.reason == PIPE_PARTS_LINK_NO_INDEX);
    in.fs_found = 1;
    in.ship_ready = 0;
    d = pipe_parts_link_decide(&in);
    CHECK(d.action == PIPE_PARTS_LINK_WAIT && d.reason == PIPE_PARTS_LINK_NOT_MADE);
    in.ship_ready = 1;
    d = pipe_parts_link_decide(&in);
    CHECK(d.action == PIPE_PARTS_LINK_TRY && d.reason == PIPE_PARTS_LINK_OK);
}

static void test_enabled(void) {
    CHECK(pipe_parts_enabled(NULL) == 1);
    CHECK(pipe_parts_enabled("") == 1);
    CHECK(pipe_parts_enabled("1") == 1);
    CHECK(pipe_parts_enabled("0") == 0);
    CHECK(pipe_parts_enabled("00") == 1);
    CHECK(pipe_parts_enabled("off") == 1);
}

int main(void) {
    test_enabled();
    test_key_ok();
    test_parts_key();
    test_vi_key();
    test_out_key();
    test_dual_src();
    test_fill();
    test_stages_and_robustness();
    test_lib_table();
    test_work_cursor();
    test_link_decide();
    if (failures) {
        printf("pipe_parts: %d check(s) failed\n", failures);
        return 1;
    }
    printf("pipe_parts: ok\n");
    return 0;
}
