/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Graphics pipeline libraries (VK_EXT_graphics_pipeline_library): the key check, the sub keys, the state fills shared
   by the complete guest pipeline and each library kind, and the create and link calls. No global table and no lock:
   each call may run on any thread, and the caller owns each pipeline. */
#ifndef SNX_GPU_VK_PIPE_PARTS_H
#define SNX_GPU_VK_PIPE_PARTS_H
#include "nx/gpu/vk/vk.h"
#include <stddef.h>

#define PIPE_PARTS_ATTR_MAX  32u
#define PIPE_PARTS_BIND_MAX  33u
#define PIPE_PARTS_COLOR_MAX 8u
#define PIPE_PARTS_VI_DYN_MAX   3u
#define PIPE_PARTS_PRE_DYN_MAX  9u
#define PIPE_PARTS_FRAG_DYN_MAX 11u
#define PIPE_PARTS_OUT_DYN_MAX  2u
/* the complete pipeline's union: the feedback loop state is in the fragment shader and fragment output libraries */
#define PIPE_PARTS_DYN_MAX      (PIPE_PARTS_VI_DYN_MAX + PIPE_PARTS_PRE_DYN_MAX + PIPE_PARTS_FRAG_DYN_MAX + PIPE_PARTS_OUT_DYN_MAX - 1u)

typedef enum {
    PIPE_PARTS_KEY_OK = 0,
    PIPE_PARTS_KEY_NULL,
    PIPE_PARTS_KEY_TESS_GEOM,
    PIPE_PARTS_KEY_POLYGON,
    PIPE_PARTS_KEY_PATCH,
    PIPE_PARTS_KEY_PROVOKING,
    PIPE_PARTS_KEY_ALPHA_TO_COVERAGE,
    PIPE_PARTS_KEY_FEEDBACK,
    PIPE_PARTS_KEY_ARRAYS,
    PIPE_PARTS_KEY_REASONS
} PipePartsKeyResult;

typedef struct {
    u32 loc, binding, format, offset;
} PipePartsAttr;

typedef struct {
    u32 divisor, stride;
} PipePartsBind;

typedef struct {
    u32 en, sc, dc, cop, sa, da, aop, mask;
} PipePartsBlend;

typedef struct {
    u32 topo_class, nattr;
    PipePartsAttr attr[PIPE_PARTS_ATTR_MAX];
    u32 nbind;
    PipePartsBind bind[PIPE_PARTS_BIND_MAX];
} PipePartsViKey;

typedef struct {
    u32 ncolor, dual_src;
    u32 color[PIPE_PARTS_COLOR_MAX];
    u32 depth, stencil;
    PipePartsBlend blend[PIPE_PARTS_COLOR_MAX];
    u32 logic_op;
} PipePartsOutKey;

typedef struct {
    VkVertexInputBindingDescription vb[PIPE_PARTS_BIND_MAX];
    VkVertexInputBindingDivisorDescriptionEXT dv[PIPE_PARTS_BIND_MAX];
    VkVertexInputAttributeDescription va[PIPE_PARTS_ATTR_MAX];
    VkPipelineVertexInputDivisorStateCreateInfoEXT dvi;
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkDynamicState dyn[PIPE_PARTS_VI_DYN_MAX];
    u32 ndyn;
    VkPipelineDynamicStateCreateInfo dy;
} PipePartsViState;

typedef struct {
    VkPipelineTessellationStateCreateInfo ts;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT provoking;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkDynamicState dyn[PIPE_PARTS_PRE_DYN_MAX];
    u32 ndyn;
    VkPipelineDynamicStateCreateInfo dy;
} PipePartsPreState;

typedef struct {
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkDynamicState dyn[PIPE_PARTS_FRAG_DYN_MAX];
    u32 ndyn;
    VkPipelineDynamicStateCreateInfo dy;
} PipePartsFragState;

typedef struct {
    VkPipelineColorBlendAttachmentState cba[PIPE_PARTS_COLOR_MAX];
    VkPipelineColorBlendStateCreateInfo cb;
    VkPipelineMultisampleStateCreateInfo ms;
    VkFormat cf[PIPE_PARTS_COLOR_MAX];
    VkPipelineRenderingCreateInfo ri;
    VkDynamicState dyn[PIPE_PARTS_OUT_DYN_MAX];
    u32 ndyn;
    VkPipelineDynamicStateCreateInfo dy;
} PipePartsOutState;

typedef struct {
    PipePartsViState vi;
    PipePartsPreState pre;
    PipePartsFragState frag;
    PipePartsOutState out;
    VkDynamicState dyn[PIPE_PARTS_DYN_MAX];
    VkPipelineDynamicStateCreateInfo dy;
    u32 ndyn;
} PipePartsState;

/* The state of a shader library or a sub key library in its table and index. */
enum {
    PIPE_PARTS_LIB_NONE = 0,     /* not made yet */
    PIPE_PARTS_LIB_MADE = 1,     /* the library exists */
    PIPE_PARTS_LIB_FAILED = 2,   /* vkCreateGraphicsPipelines failed */
    PIPE_PARTS_LIB_UNUSABLE = 3, /* indexed textures or a feature the device lacks */
};

/* A shipped shader's index entry, with the library a worker makes for it before play. */
typedef struct {
    u64 hash, qh, qh_a, at;
    u32 clen, clen_a, stage, clip;
    VkPipeline lib; /* the library: VS pre-rasterization, FS fragment shader */
    u32 lib_state;  /* atomic: PIPE_PARTS_LIB_*, published with release order */
} ShipIdx;

#define PIPE_PARTS_TABLE_KEY_MAX 1024u
#define PIPE_PARTS_TABLE_INIT    64u

typedef struct {
    u32 key_size; /* 0: free slot */
    u32 state;    /* PIPE_PARTS_LIB_* */
    VkPipeline lib;
    u8 key[PIPE_PARTS_TABLE_KEY_MAX];
} PipePartsLibSlot;

typedef struct {
    PipePartsLibSlot* slots;
    u32 cap, count;
} PipePartsLibTable;

typedef struct {
    const PipeKey* k;
    int has_provoking_last;
    int ship_ready;
    int vs_found; /* the VS shader and its shipped index entry are found */
    u32 vs_state; /* PIPE_PARTS_LIB_* */
    int fs_found; /* the FS shader or the null FS library is found */
    u32 fs_state; /* PIPE_PARTS_LIB_* */
} PipePartsLinkInput;

enum { PIPE_PARTS_LINK_TRY = 0, PIPE_PARTS_LINK_WAIT = 1, PIPE_PARTS_LINK_REFUSE = 2 };

typedef enum {
    PIPE_PARTS_LINK_OK = 0,
    PIPE_PARTS_LINK_KEY_NULL,
    PIPE_PARTS_LINK_KEY_TESS_GEOM,
    PIPE_PARTS_LINK_KEY_POLYGON,
    PIPE_PARTS_LINK_KEY_PATCH,
    PIPE_PARTS_LINK_KEY_PROVOKING,
    PIPE_PARTS_LINK_KEY_ALPHA_TO_COVERAGE,
    PIPE_PARTS_LINK_KEY_FEEDBACK,
    PIPE_PARTS_LINK_KEY_ARRAYS,
    PIPE_PARTS_LINK_NO_INDEX,
    PIPE_PARTS_LINK_NOT_MADE,
    PIPE_PARTS_LINK_LIB_BAD,
    PIPE_PARTS_LINK_FAILED,
    PIPE_PARTS_LINK_REASONS
} PipePartsLinkReason;

typedef struct {
    int action;  /* PIPE_PARTS_LINK_TRY, WAIT or REFUSE */
    u32 reason;  /* PipePartsLinkReason */
} PipePartsLinkDecision;

/* The SNX_ARCEUS_PIPE_PARTS switch: 0 only when the value is exactly "0". */
int pipe_parts_enabled(const char* value);
/* The one constant key of the shader libraries: zero, polygon fill, provoking vertex from the device. */
PipeKey pipe_parts_key(void);
/* The key check with each refusal reason; PIPE_PARTS_KEY_OK is 0. */
PipePartsKeyResult pipe_parts_key_ok(const PipeKey* k, int has_provoking_last);
/* The vertex input and fragment output sub keys, zero-filled and equal for equal interfaces. */
PipePartsViKey pipe_parts_vi_key(const PipeKey* k);
PipePartsOutKey pipe_parts_out_key(const PipeKey* k);
/* One slot of a sub key table: the existing one, or a new one (*is_new 1); NULL on memory failure. */
PipePartsLibSlot* pipe_parts_table_slot(PipePartsLibTable* t, const void* key, size_t key_size, int* is_new);
PipePartsLibSlot* pipe_parts_vi_slot(PipePartsLibTable* t, const PipePartsViKey* key, int* is_new);
PipePartsLibSlot* pipe_parts_out_slot(PipePartsLibTable* t, const PipePartsOutKey* key, int* is_new);
void pipe_parts_table_free(PipePartsLibTable* t);
/* The work list cursor over the shipped index: only non-zero ST_VS and ST_FS entries, in order. */
int pipe_parts_work_next(const ShipIdx* idx, u32 count, u32* cursor, u32* index);
u32 pipe_parts_work_total(const ShipIdx* idx, u32 count);
/* The decision of a fast link: TRY now, WAIT for a library, or REFUSE for good, with its reason. */
PipePartsLinkDecision pipe_parts_link_decide(const PipePartsLinkInput* in);
/* One fill function for each library kind, and the complete set of state from all four. */
void pipe_parts_fill_vi(const PipeKey* k, PipePartsViState* s);
void pipe_parts_fill_prerast(const PipeKey* k, PipePartsPreState* s);
void pipe_parts_fill_frag(const PipeKey* k, PipePartsFragState* s);
void pipe_parts_fill_out(const PipeKey* k, PipePartsOutState* s);
void pipe_parts_fill(const PipeKey* k, PipePartsState* s);
/* The guest pipeline's shader stages, through VkShaderModule handles, as pipe_create made them. */
void pipe_parts_fill_stages(const PipeKey* k, VkShaderModule fs, VkPipelineShaderStageCreateInfo st[5], u32* n);
/* The shared VkPipelineRobustnessCreateInfoEXT content for the pipelines that may have it. */
void pipe_parts_fill_robustness(VkPipelineRobustnessCreateInfoEXT* r);
/* One VkPipeline library of each kind, or VK_NULL_HANDLE on failure; the SPIR-V goes in the stage's pNext. */
VkPipeline pipe_parts_vi_create(const PipeKey* k, VkPipelineCache cache);
VkPipeline pipe_parts_prerast_create(const PipeKey* k, const u32* words, size_t count, VkPipelineCache cache);
VkPipeline pipe_parts_frag_create(const PipeKey* k, const u32* words, size_t count, VkPipelineCache cache);
VkPipeline pipe_parts_out_create(const PipeKey* k, VkPipelineCache cache);
/* The four libraries and the layout linked into a pipeline, or VK_NULL_HANDLE on failure. */
VkPipeline pipe_parts_link(VkPipeline vi, VkPipeline pre, VkPipeline frag, VkPipeline out, VkPipelineLayout layout,
                           VkPipelineCache cache);
#endif
