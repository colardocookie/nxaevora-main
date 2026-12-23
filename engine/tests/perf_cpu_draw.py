# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the renderer's dynamic state blocks with host counters instead of Vulkan commands."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
render = (src / "nx/gpu/vk/render.c").read_text()


def section(start, after):
    i = render.index(start)
    return render[i:render.index(after, i)]


head = r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "nx/gpu/vk/perf_cpu_fast.h"
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint64_t VkBuffer, VkDeviceSize;
typedef unsigned VkPipeline, VkPipelineLayout, VkDescriptorSet, VkFrontFace, VkCompareOp, VkCullModeFlags, VkIndexType;
typedef struct { float x, y, width, height, minDepth, maxDepth; } VkViewport;
typedef struct { u32 width, height; } VkExtent2D;
typedef struct { struct { i32 x, y; } offset; VkExtent2D extent; } VkRect2D;
enum { R3D_VPSC = 128, R3D_RAST = 256, R3D_STENCIL = 512, VK_DYN_UBO_MAX_PER_STAGE = 4,
       VK_PRIMITIVE_TOPOLOGY_POINT_LIST = 0,
       VK_POLYGON_MODE_POINT = 0, VK_POLYGON_MODE_LINE, VK_FRONT_FACE_CLOCKWISE, VK_FRONT_FACE_COUNTER_CLOCKWISE,
       VK_CULL_MODE_NONE, VK_CULL_MODE_FRONT_BIT, VK_CULL_MODE_FRONT_AND_BACK, VK_CULL_MODE_BACK_BIT };
static struct { int valid; } g_rt_memo;
static struct { struct { int writes_viewport; } si; } program, *last = &program;
static struct { struct { int stencil; } f; } target, *zt;
static struct { u32 polygon; } key, *k = &key;
static struct { VkExtent2D ext; } g_rp;
static struct { u32 pend; int check; } g_draw;
static struct {
    struct { struct { u32 viewportSubPixelBits, subPixelPrecisionBits; } limits; } props;
    struct { int wideLines, depthBiasClamp, depthClamp; } feat;
} g_vk;
static u32 r[4096], topo = 3;
static int gs, tes, restart, indexed;
static int g_perf_depth_feedback, zt_ro;
static int recorded, transforms, faces, commands, clamps, discarded;
static float vk_scf(float v) { transforms++; return v; }
#define fatal(...) abort()
#define LOG_LIMIT(...) ((void)0)
#define draw_images_discard(x) discarded++
#define PERF_DRAW_RETURN() return 0
#define vk_temporal_enabled() 1
#define vk_temporal_recorded(v,s) do { recorded++; assert((v)->height && (s)->extent.width); } while (0)
#define cmp_op(v) (v)
static u32 stencil_op(u32 v) { faces++; return v; }
"""
state = section("#define GUEST_VIEWPORTS", "u64 g_vk_drawn,")
viewport = section("VkViewport vk_render_viewport_at(", "/* the vertices of the geometry")
viewport += section("static VkFrontFace front_face_at_viewport(", "/* the Vulkan topology of a draw")
blocks = section("    const int dyn_fast =", "    /* push constants: the depth mode")
# The warning predicate must still run on a hit.
blocks = blocks.replace("vk_render_depth_clamp(r)", "(clamps++, vk_render_depth_clamp(r))")
for command in sorted(set(re.findall(r'rec_Cmd\w+', blocks))):
    head += f"#define {command}(...) (++commands)\n"

cases = r"""
    return 1;
}
int main(void) {
    r[0x300] = 800u << 16;
    r[0x301] = 600u << 16;
    g_rp.ext = (VkExtent2D){800, 600};
    g_vk.props.limits.viewportSubPixelBits = g_vk.props.limits.subPixelPrecisionBits = 4;
    for (int mode = 0; mode < 4; mode++) {
        g_perf_cpu_fast = mode;
        assert(draw(1));
        int t = transforms, f = faces, c = commands, n = recorded, d = clamps;
        assert(draw(0));
        assert((transforms == t) == !!(mode & 2) && (faces == f) == !!(mode & 2));
        assert(commands == c && recorded == n + 1 && clamps == d + 1);
        g_draw.check = 1;
        t = transforms, f = faces;
        assert(draw(0) && transforms > t && faces > f);
        g_draw.check = 0;
    }
    g_draw.pend = R3D_VPSC | R3D_RAST | R3D_STENCIL | 1;
    r[0x4EB] = 0x11;
    r[0x4C7] = 0x3f800000;
    r[0x4E5] = 42;
    assert(draw(0) && g_draw.pend == 1);
    assert(g_dyn.vp0_height == -600 && g_dyn.front == VK_FRONT_FACE_COUNTER_CLOCKWISE);
    assert(g_dyn.bc[0] == 1 && g_dyn.sfront[4] == 42);
    g_rp.ext.width = 640;
    assert(draw(0) && g_dyn.sc[0].extent.width == 640);
    topo = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    assert(draw(0) && g_dyn.vp[0].x > 0);
    gs = 1;
    assert(draw(0) && g_dyn.vp[0].x == 0);
    r[0x371] = r[0x4E0] = 1;
    g_draw.pend = R3D_RAST | R3D_STENCIL;
    assert(draw(0) && !g_dyn.bias_on && !g_dyn.st);
    k->polygon = VK_POLYGON_MODE_LINE;
    zt = &target;
    zt->f.stencil = 1;
    r[0x4E7] = 0xff;
    assert(draw(0) && g_dyn.bias_on && g_dyn.st);
    assert(g_dyn.sfront[6] == 0xff && g_dyn.sback[6] == 0xff);
    g_perf_depth_feedback = zt_ro = 1;
    assert(draw(0) && !g_dyn.sfront[6] && !g_dyn.sback[6]);
    zt_ro = 0;
    assert(draw(0) && g_dyn.sfront[6] == 0xff && g_dyn.sback[6] == 0xff);
    g_perf_depth_feedback = 0;
    zt = NULL;
    assert(draw(0) && !g_dyn.st);
    r[0x300] = 0;
    g_draw.pend = R3D_VPSC;
    assert(!draw(0) && !draw(0) && discarded == 2);
    assert(!g_dyn.vpsc_valid && (g_draw.pend & R3D_VPSC));
    g_dyn.cb = 7;
    assert(!draw(1) && !g_dyn.cb);
    last->si.writes_viewport = 1;
    r[0x300] = 800u << 16;
    assert(draw(0) && g_dyn.viewports == 16);
    last->si.writes_viewport = 0;
    assert(draw(0) && g_dyn.viewports == 1);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "draw.c"
    exe = Path(tmp) / "draw.exe"
    source.write_text(head + state + viewport + "static int draw(int fresh) {\n" + blocks + cases)
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
