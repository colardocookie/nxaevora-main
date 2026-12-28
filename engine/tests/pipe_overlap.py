# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the present dispatch, parser and platform query caps without a GPU."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
gpu = src / "nx/gpu"
nvn = (gpu / "nvn/nvn_native.c").read_text()
prof = (gpu / "vk/gpuprof.c").read_text()
main = (src / "nx/runtime/main.c").read_text()
frame = nvn[nvn.index("static void frame_end("):nvn.index("static int frame_show(")]
cap = prof[prof.rindex("#ifdef __APPLE__", 0, prof.index("#define GP_QUERIES")):]
cap = cap[:cap.index("#endif") + 6]
start = main.index("static const char* apple_perf_env(")
helper = main[start:main.index("\n}", start) + 2]
parse = main[main.index("        int overlap_bad;"):main.index("        int submit_us_bad;")]


def function(path, signature):
    text = (gpu / path).read_text()
    start = text.index(signature)
    return text[start:text.index("\n}", start) + 2]


writes = "\n".join([function("vk/renderer.c", "static void vkr_before_write("),
                    function("gpu.c", "void gmem_before_write("),
                    function("gpu.c", "int gmem_write_raw_if_changed("),
                    function("gpu.c", "int gmem_write_by("),
                    function("gpu.c", "int gmem_write(")])
code = r'''
#include <assert.h>
#include <string.h>
#include "nx/gpu/vk/pipe_overlap.h"
#undef __APPLE__
''' + cap + r'''
_Static_assert(GP_QUERIES == 8192, "desktop");
#undef GP_QUERIES
#define __APPLE__ 1
''' + cap + r'''
_Static_assert(GP_QUERIES == 4096, "Metal");
typedef unsigned u32;
typedef struct { u32 id; } Channel;
typedef struct { Channel *channel; int kind; } FrameJob;
enum { NVN_FRAME_FLUSH, NVN_FRAME_PRESENT };
static int g_perf_overlap, g_perf_pipe_overlap, g_perf_times, warnings, calls, handled, steps;
static const char *env_value;
#define WARN(...) (++warnings)
#define getenv(key) (assert(!strcmp(key, "SNX_ARCEUS_PIPE_OVERLAP")), env_value)
#undef __APPLE__
#if TEST_APPLE
#define __APPLE__ 1
#endif
''' + helper + r'''
static void configure(void) {
''' + parse + r'''
}
#define perf_tail_arm(...) ((void)0)
#define perf_sub_frame_end(...) ((void)0)
static void r3d_const_flush(Channel *ch) { assert(ch->id == 7 && steps++ == 0); }
static void r3d_pending_flush(void) { assert(steps++ == 1); }
static void gpu_stream_incr(u32 id) { assert(id == 7 && steps++ == 2); }
static void end(void) { assert(steps++ == 3); }
static void run(int on) { assert(!on && steps++ == 4); }
static int overlap(u32 id) {
    assert(id == 7 && steps == 2);
    calls++;
    if (handled) steps += 2;
    return handled;
}
static struct { int (*stream_incr_overlap)(u32); void (*stream_end)(void); void (*stream_run)(int); }
    renderer = {overlap, end, run}, *g_renderer = &renderer;
typedef uint64_t u64;
typedef uint8_t u8;
static int g_perf_probes, needs, overwrites;
static void (*g_gpu_before_write)(u64, u64, int);
#define vk_lock() ((void)0)
#define vk_unlock() ((void)0)
#define before_write_note(...) ((void)0)
#define vk_release_before_write(a,n) (assert((a) == 8 && (n) == 4), overwrites++)
#define vk_release_need(a,n) (assert((a) == 8 && (n) == 4), needs++)
#define vk_buf_before_write(...) ((void)0)
#define vk_gfx_image_mem_need(...) ((void)0)
#define vk_gfx_image_land() ((void)0)
#define vk_compute_before_write(...) ((void)0)
#define vk_rt_before_write(...) ((void)0)
#define copy_runs(a,d,s,n) ((s) != NULL)
#define copy_runs_checked(a,d,s,n,c) ((s) != NULL)
typedef enum { GPU_WRITER_OTHER } GpuWriter;
#define gpu_mem_written_by(a,n,who) assert((who) == GPU_WRITER_OTHER)
''' + writes + frame + r'''
int main(void) {
    const char *inputs[] = {NULL, "0", "1", "2", "3", "4", "5", "6", "7", "", "01", "10", " 1", "1 ", "-1", "8"};
    for (unsigned i = 0; i < sizeof inputs / sizeof *inputs; i++) {
        env_value = inputs[i];
        warnings = 0;
        configure();
        int expected = !i ? (TEST_APPLE ? 6 : 0) : (i <= 8 ? (int)i - 1 : 0);
        assert(g_perf_pipe_overlap == expected && warnings == (i > 8));
    }
    for (int i = 0; i < 64; i++) {
        assert(vk_pipe_overlap_can_fire(i & 1, i & 2, i & 4 ? 7 : 8, 8, i & 8 ? 0 : 1,
                                         i & 16 ? 1ull << 32 : 0, i & 32) == (i == 63));
    }
    for (int mode = 0; mode <= 7; mode++) {
        g_perf_pipe_overlap = mode;
        g_gpu_before_write = vkr_before_write;
        needs = overwrites = 0;
        gmem_before_write(8, 4); /* span can have holes */
        assert(needs == 1 && !overwrites);
        assert(!gmem_write(8, &mode, 4));
        assert(!gmem_write_raw_if_changed(8, &mode, 4, NULL));
        assert(overwrites == (mode & 2) && needs + overwrites == 3);
        assert(vk_pipe_overlap_can_fire(mode, 1, 0, 8, 0, 1, 1) == (mode & 1));
        assert(vk_pipe_overlap_supersede(mode) == !!(mode & 2));
        assert(!vk_pipe_overlap_slice_now(mode, 0, 99, 100));
        assert(vk_pipe_overlap_slice_now(mode, 0, 100, 100));
        assert(vk_pipe_overlap_slice_now(mode, 1, 100, 100) == !(mode & 4));
        assert(vk_pipe_overlap_slice_now(mode, 1, 799, 100) == !(mode & 4));
        assert(vk_pipe_overlap_slice_now(mode, 1, 800, 100));
    }
    Channel ch = {7};
    for (int i = 0; i < 128; i++) {
        g_perf_overlap = !!(i & 64);
        FrameJob job = {&ch, i & 1 ? NVN_FRAME_PRESENT : NVN_FRAME_FLUSH};
        g_perf_pipe_overlap = !!(i & 2) | ((i >> 3) & 6);
        renderer.stream_incr_overlap = i & 4 ? overlap : NULL;
        handled = !!(i & 8);
        steps = calls = 0;
        frame_end(&job);
        assert(steps == 5 && calls == (!g_perf_overlap && (i & 7) == 7));
    }
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "overlap.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    for apple in (0, 1):
        subprocess.run((sys.argv[1:] or ["cc"]) + [f"-DTEST_APPLE={apple}", "-I", str(src),
                                                   str(source), "-o", str(exe)], check=True)
        subprocess.run([exe], check=True)
print("pipe_overlap PASS")
