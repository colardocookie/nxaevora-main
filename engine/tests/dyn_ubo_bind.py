# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise pool sizing, the graphics bind cache and record.c packets without a Vulkan device."""
from pathlib import Path
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1] / "src"
VK = SRC / "nx/gpu/vk"
render = (VK / "render.c").read_text()
record = (VK / "record.c").read_text()
start = render.index("    VkDescriptorSet sets[2] = {vset, fset};")
bind = render[start:render.index("    if (k->nbind)", start)]
start = record.rindex("typedef struct {", 0, record.index("} SetsArgs;"))
queue = record[start:record.index("\ntypedef struct {", start)]
align = next(line for line in record.splitlines() if line.startswith("#define REC_AL("))

pipeline = (VK / "pipeline.c").read_text()
pool = pipeline[pipeline.index("static VkDescriptorType binding_type("):pipeline.index("VkPipelineLayout vk_playout(")]
start = pipeline.index("    g_vk_stage_sets = ")
guard = pipeline[start:pipeline.index("    for (int s = 0; s < 5;", start)]
shader = (VK.parent / "shader/shader.h").read_text()
bindings = "\n".join(line for line in shader.splitlines() if line.startswith(
    ("#define SNX_VKB_", "#define SH_MAXTEX ", "#define SNX_TEX_ARRAY ")))

stubs = r"""
#include <assert.h>
#include <stdlib.h>
#include "nx/gpu/vk/dyn_ubo.h"
typedef uint32_t u32, VkPipelineBindPoint, VkCommandBuffer;
typedef uint64_t u64, VkDescriptorSet, VkPipelineLayout;
typedef uint8_t u8;
enum { VK_PIPELINE_BIND_POINT_GRAPHICS = 0, VK_NULL_HANDLE = 0 };
typedef enum {
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
} VkDescriptorType;
typedef struct { VkDescriptorType type; u32 descriptorCount; } VkDescriptorPoolSize;
static struct { struct { struct { u32 maxBoundDescriptorSets, maxDescriptorSetUniformBuffersDynamic; } limits; } props; } g_vk;
int g_perf_dyn_ubo;
static u32 g_vk_stage_sets;
#define LOG(...) ((void)0)
#define WARN(...) ((void)0)
static struct { VkPipelineLayout layout; VkDescriptorSet sets[5]; u32 dyn_offs[6], b_dyn_offs[3][3]; } g_dyn;
static unsigned hits[5], nd, queued, nqueue, seen[5][3];
static void* packets[4];
static void (*run)(const void*);
static int rec_on(VkCommandBuffer cb) { assert(cb == 1); return queued; }
static void* rec_push(void (*fn)(const void*), u64 size) {
    assert(nqueue < 4);
    run = fn;
    return packets[nqueue++] = malloc(size);
}
static void rec_commit(void) {}
static VkDescriptorSet rec_set_real(VkDescriptorSet s) { return s; }
static void vkCmdBindDescriptorSets(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipelineLayout layout, u32 first,
                                    u32 n, const VkDescriptorSet* sets, u32 count, const u32* dyn) {
    assert(cb == 1 && !bp && layout == g_dyn.layout && first + n <= 5);
    assert(count == nd * n && !!dyn == !!count);
    hits[first]++;
    for (u32 i = 0; i < n; i++) {
        assert(sets[i] == 10 + first + i);
        if (nd) memcpy(seen[first+i], dyn + nd*i, nd * sizeof *dyn);
    }
}
#define vk_playout(x) requested
"""

cases = r"""
static void configure(unsigned max_sets, unsigned max_dyn) {
    g_vk.props.limits.maxBoundDescriptorSets = max_sets;
    g_vk.props.limits.maxDescriptorSetUniformBuffersDynamic = max_dyn;
""" + guard + r"""
}
static void pools(void) {
    for (int mode = 0; mode <= 3; mode++) {
        g_perf_dyn_ubo = mode;
        configure(5, 15);
        assert(g_perf_dyn_ubo == mode);
        VkDescriptorPoolSize sizes[VK_POOL_TYPES_MAX];
        u32 n = vk_pool_sizes(sizes, 1024);
        assert(n == (mode ? 6u : 5u));
        for (u32 i = 0; i < n; i++) assert(sizes[i].descriptorCount);
        assert(SNX_VKB_BLS_AO == 47 && binding_type(SNX_VKB_BLS_AO) == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
        assert(sizes[2].descriptorCount >= 1024u * SH_MAXTEX);
        assert(sizes[0].descriptorCount == 1024u * (22u - mode));
        if (mode) assert(sizes[5].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC &&
                         sizes[5].descriptorCount == 1024u * mode);
        configure(4, 8);
        assert(g_vk_stage_sets == 2 && g_perf_dyn_ubo == mode);
        configure(5, 8);
        assert(g_vk_stage_sets == 5 && g_perf_dyn_ubo == (mode <= 1 ? mode : 0));
        if (mode > 1) assert(vk_pool_sizes(sizes, 1) == 5 && sizes[0].descriptorCount == 22);
    }
}
static void draw(int fs, u32 requested, u32 frag, u32 middle) {
    const VkDescriptorSet vset = 10, fset = 11, bset[3] = {12,13,14};
    int b, fresh = 0;
    VkCommandBuffer cb = 1;
    u32 all_dyn[6] = {0}, b_dyn[3][3] = {0};
    if (nd) {
        all_dyn[0] = 256;
        all_dyn[2*nd-1] = frag;
        b_dyn[1][nd-1] = middle;
    }
""" + bind + r"""
    /* After enqueue the caller can overwrite both the set handles and offsets. */
    memset(sets, 0, sizeof sets);
    memset(all_dyn, 0, sizeof all_dyn);
    memset(b_dyn, 0, sizeof b_dyn);
    for (unsigned i = 0; i < nqueue; i++) {
        run(packets[i]);
        free(packets[i]);
    }
    nqueue = 0;
}
int main(void) {
    pools();
    for (queued = 0; queued < 2; queued++) for (nd = 0; nd <= 3; nd++) {
        memset(&g_dyn, 0, sizeof g_dyn);
        memset(hits, 0, sizeof hits);
        draw(1, 1, 512, 768);
        draw(1, 1, 512, 768);
        assert(hits[0] == 1 && hits[2] == 1 && hits[3] == 1 && hits[4] == 1);
        if (nd) assert(seen[0][0] == 256 && seen[1][nd-1] == 512 && seen[3][nd-1] == 768);
        draw(1, 1, 1024, 768);
        assert(hits[0] == 1 + !!nd && hits[3] == 1);
        draw(1, 1, 1024, 1280);
        assert(hits[0] == 1 + !!nd && hits[3] == 1 + !!nd);
        if (nd) assert(seen[1][nd-1] == 1024 && seen[3][nd-1] == 1280);
        draw(0, 2, 0, 0);
        assert(hits[0] == 2 + !!nd && hits[2] == 2 && hits[3] == 2 + !!nd && hits[4] == 2);
        draw(1, 2, 0, 0);
        assert(hits[0] == 3 + !!nd);
    }
    return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    source = Path(directory) / "bind.c"
    exe = Path(directory) / "bind.exe"
    source.write_text("\n".join([stubs, bindings, pool, align, queue, cases]))
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(SRC), str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    print("dyn_ubo_bind: direct and queued binds passed")
