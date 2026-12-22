# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the real method-barrier and recorder gates with a counting Vulkan stand-in."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
vk = src / "nx/gpu/vk"


def section(file, first, after):
    text = (vk / file).read_text()
    start = text.index(first)
    return text[start:text.index(after, start)]


def function(file, first):
    return section(file, first, "\n}") + "\n}\n"


# Producer-side checks must precede both direct execution and the recording queue.
for name in ("BeginRendering", "ClearColorImage", "ClearDepthStencilImage",
             "CopyImageToBuffer", "CopyBufferToImage", "CopyBuffer", "CopyImage", "BlitImage", "PipelineBarrier2"):
    assert "rec_on(cb)" in function("record.c", "void rec_Cmd" + name + "("), name
for file, first in (("cmd.c", "static void submit("), ("renderer.c", "static void vkr_reset("),
                    ("record.c", "void vk_rec_begin("), ("record.c", "int vk_rec_direct("),
                    ("imgui.c", "void vk_imgui_draw("), ("imgui.c", "void vk_imgui_finish_legacy(")):
    assert "vk_barrier_mark_dirty();" in function(file, first), first

merged = function("renderer.c", "static void present_merged(")
assert merged.index("vk_rec_sync();") < merged.index("vk_barrier_mark_dirty();") < merged.index("vk_ui_barrier_direct(")
assert merged.count("vk_rec_sync();") == 1

head = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nx/gpu/vk/barrier_coalesce.h"
typedef unsigned char u8;
typedef unsigned long long u64;
typedef int VkCommandBuffer;
typedef struct { int sType, srcStageMask, srcAccessMask, dstStageMask, dstAccessMask; } VkMemoryBarrier2;
typedef struct { int sType, memoryBarrierCount; VkMemoryBarrier2* pMemoryBarriers; } VkDependencyInfo;
enum { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 = 1, VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
       VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT = 8, VK_ACCESS_2_MEMORY_WRITE_BIT = 1, VK_ACCESS_2_MEMORY_READ_BIT = 2 };
static int g_rec, g_rec_cb = 1, locked, ends, emitted;
static struct { int shader_generation; } g_vk;
static struct { int open, fb; } g_rp;
#define LOG printf
static void vk_lock(void) { assert(!locked); locked = 1; }
static void vk_unlock(void) { assert(locked); locked = 0; }
static void vk_render_end(void) { assert(locked); ends++; g_rp.open = g_rp.fb = 0; }
static int vk_cmd(void) { return g_rec_cb; }
"""
head += section("vk.h", "extern u8 g_full_barrier_clean;", "int vk_render_is_open(")
for first in ("int vk_render_is_open(void)", "int vk_render_has_feedback(void)"):
    head += section("render.c", first, "\n") + "\n"
head += section("record.c", "u8 g_full_barrier_clean;", "static void wake(")
head += r"""
typedef unsigned u32, VkBuffer, VkIndexType, VkDeviceSize, VkQueryPool, VkQueryResultFlags;
static int directs, queued;
static void* rec_push(void (*fn)(const void*), size_t size) {
    static union { u64 align; unsigned char bytes[128]; } packet;
    assert(fn && size <= sizeof packet && !g_full_barrier_clean);
    queued++;
    return packet.bytes;
}
#define rec_commit() ((void)0)
#define vkCmdDispatch(cb, ...) ((void)(cb), directs++)
#define vkCmdBindIndexBuffer(cb, ...) ((void)(cb), directs++)
#define vkCmdCopyQueryPoolResults(cb, ...) ((void)(cb), directs++)
"""
head += section("record.c", "#define REC_FN", "/* A graphics pipeline")
for first in ("REC3(CmdDispatch,", "REC3(CmdBindIndexBuffer,", "REC7(CmdCopyQueryPoolResults,"):
    head += section("record.c", first, "\n") + "\n"
head += r"""
enum { VK_PIPELINE_STAGE_2_COPY_BIT = 16, VK_ACCESS_2_TRANSFER_WRITE_BIT = 4, VK_ACCESS_2_TRANSFER_READ_BIT = 8 };
static int guest_barriers;
static void rec_CmdPipelineBarrier2(int cb, const VkDependencyInfo* d) {
    if (guest_barriers) {
        const VkMemoryBarrier2* b = d->pMemoryBarriers;
        assert(b->srcStageMask == VK_PIPELINE_STAGE_2_COPY_BIT && b->srcAccessMask == VK_ACCESS_2_TRANSFER_WRITE_BIT);
        assert(b->dstStageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
        assert(b->dstAccessMask == (VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT));
        guest_barriers--;
        return;
    }
    assert(locked && ends == emitted + 1 && !g_rp.open);
    assert(rec_on(cb) == g_rec);
    assert(d->memoryBarrierCount == 1);
    const VkMemoryBarrier2* b = d->pMemoryBarriers;
    assert(b->srcStageMask == 8 && b->dstStageMask == 8 && b->srcAccessMask == 1 && b->dstAccessMask == 3);
    emitted++;
}
"""
head += function("owned.c", "static void read_barrier(")
head += section("renderer.c", "int g_perf_barrier_coalesce;", "static int vkr_blit(")
body = r"""
static void method(int kind, int expected) {
    int before = emitted, open = g_rp.open;
    vkr_method_barrier(kind);
    assert(!locked && emitted == before + expected && ends == emitted);
    assert(g_rp.open == (expected ? 0 : open));
}
int main(void) {
    guest_barriers = 1;
    read_barrier(1, 0); /* a pitch-linear overlay can write the same staging bytes next */
    assert(!guest_barriers);
    for (g_rec = 0; g_rec <= 1; g_rec++) {
        g_perf_barrier_coalesce = 1;
        directs = queued = 0;
        vk_barrier_mark_dirty();
        method(0, 1);
        rec_CmdDispatch(1, 1, 1, 1);
        method(0, 1);
        rec_CmdBindIndexBuffer(1, 1, 0, 1);
        method(0, 1);
        rec_CmdCopyQueryPoolResults(1, 1, 0, 1, 1, 0, 4, 0);
        method(0, 1);
        assert(directs == (g_rec ? 0 : 3) && queued == (g_rec ? 3 : 0));
        barrier_line();
        for (int mode = 0; mode < 16; mode++) {
            g_perf_barrier_coalesce = mode;
            vk_barrier_mark_dirty();
            int start = emitted;
            const int fragment = !(mode & 8);
            method(0, fragment);
            int clean = fragment && (mode & 1);
            assert(g_full_barrier_clean == clean);
            method(2, !clean && !(mode & 2));
            clean |= !(mode & 2) && (mode & 1);
            method(4, !clean && !(mode & 4));
            clean |= !(mode & 4) && (mode & 1);
            method(0, fragment && !clean);
            assert(g_full_barrier_clean == clean);
            assert(!rec_on(2));
            method(0, fragment && !clean);
            assert(rec_on(1) == g_rec);
            method(0, fragment);
            g_rp.open = 1;
            method(2, !(mode & 2));
            g_rp.open = 1;
            method(4, !(mode & 4));
            g_rp.open = g_rp.fb = 1;
            method(2, 1);
            g_rp.open = g_rp.fb = 1;
            method(4, 1);
            g_rp.open = 1;
            method(0, fragment);
            int gen = g_vk.shader_generation;
            method(1, 0);
            method(3, 0);
            assert(g_vk.shader_generation == gen);
            method(5, 0);
            assert(g_vk.shader_generation == gen + 1);
            vk_barrier_mark_dirty();
            method(0, fragment);
            g_rp.open = g_rp.fb = 1;
            method(0, 1);
            assert(g_method_barriers.kinds[0] == (mode ? 7 : 0));
            assert(g_method_barriers.kinds[1] == (mode ? 3 : 0));
            assert(g_method_barriers.kinds[2] == (mode ? 3 : 0));
            assert(g_method_barriers.emitted == (mode ? (u64)(emitted - start) : 0));
            assert(g_method_barriers.emitted + g_method_barriers.elided == (mode ? 13 : 0));
            barrier_line();
            assert(!g_method_barriers.emitted && !g_method_barriers.elided);
        }
    }
    puts("barrier_record PASS");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "barrier.c"
    source.write_text(head + body)
    exe = Path(tmp) / "barrier.exe"
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
