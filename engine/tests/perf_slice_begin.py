# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the recording and slice decisions against a deterministic nanosecond clock."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
cmd = (src / "nx/gpu/vk/cmd.c").read_text()


def function(signature):
    start = cmd.index(signature)
    return cmd[start:cmd.index("\n}", start) + 2] + "\n"


# The fixture already has command buffers. Omit only the Vulkan pool growth block.
begin = function("VkCommandBuffer vk_cmd(void)")
growth = begin.index("        if (f->icb == f->ncb)")
begin = begin[:growth] + begin[begin.index("\n        }", growth) + len("\n        }"):]
check = function("void vk_frame_check(void)")
submit = function("static void submit(")
tail = submit[submit.index("    g_sub_ns ="):submit.index("    SNX_ZONE_VALUE(z_submit, f->icb)")]

code = r'''
#include <assert.h>
#include <stddef.h>
#include "nx/gpu/vk/slice_begin.h"
#include "nx/gpu/vk/pipe_overlap.h"
typedef uint64_t u64;
typedef int VkCommandBuffer;
typedef struct {
    int fresh, recording, icb, ipool;
    VkCommandBuffer cbs[4];
} Frame;
static Frame g_fr[1];
static int g_cur, g_cb_begun, g_perf_slice_begin, g_perf_pipe_overlap;
static int reads, submits, reasons, advances, sets, open;
static u64 now, g_sub_ns, g_perf_submit_ns = 6000000;
static u64 plat_ns(void) { reads++; return now; }
static void frame_recycle(Frame* f) { now += 8800000; f->fresh = 0; }
static void vk_rec_begin(VkCommandBuffer cb) { (void)cb; assert(!g_fr[0].recording); }
static int vk_rec_frame_sets(int slot) { assert(!slot); return sets; }
static int vk_render_is_open(void) { return open; }
static void vk_frame_next(void) { advances++; }
enum { SW_SLICE = 7 };
static void perf_submit_why(int why) { assert(why == SW_SLICE); reasons++; }
static void submit(void* wait, void* wait2, void* signal, int land) {
    Frame* f = &g_fr[g_cur];
    assert(!wait && !wait2 && !signal && land && f->recording && reasons == submits + 1);
    submits++;
''' + tail + "}\n" + begin + check + r'''
static void reset(int mode) {
    g_perf_slice_begin = mode;
    g_fr[0] = (Frame){0};
    now = g_sub_ns = 100000000;
    reads = submits = reasons = g_cb_begun = 0;
}
int main(void) {
    for (int mode = 0; mode <= 1; mode++) {
        reset(mode);
        now += 8800000;
        vk_frame_check();
        assert(!reads && !submits);
        vk_cmd();
        int begin_reads = reads;
        now += 10000;
        vk_frame_check();
        assert(submits == !mode);
        assert(begin_reads == mode && g_cb_begun == 1);
        if (!mode) continue;
        now += 5980000;
        vk_cmd();
        assert(g_cb_begun == 1 && reads == 2);
        vk_frame_check();
        assert(!submits);
        now += 10000;
        vk_frame_check();
        assert(submits == 1 && !g_fr[0].recording);
        now += 8800000;
        vk_cmd();
        now += 10000;
        vk_frame_check();
        assert(submits == 1 && g_cb_begun == 2);
    }
    /* Recycle waits precede recording. A clock regression clamps only in the new mode. */
    for (int mode = 0; mode <= 1; mode++) {
        reset(mode);
        g_fr[0].fresh = 1;
        vk_cmd();
        vk_frame_check();
        assert(submits == !mode);
        reset(mode);
        vk_cmd();
        now--;
        vk_frame_check();
        assert(submits == !mode);
    }
    /* An open pass still uses the overlap policy's extended deadline. */
    reset(1);
    g_perf_pipe_overlap = 4;
    open = 1;
    vk_cmd();
    now += 8 * g_perf_submit_ns - 1;
    vk_frame_check();
    assert(!submits);
    now++;
    vk_frame_check();
    assert(submits == 1);
    /* Resource limits take priority over timed slices. */
    reset(1);
    vk_cmd();
    now += 8 * g_perf_submit_ns;
    g_fr[0].icb = 128;
    vk_frame_check();
    g_fr[0].icb = 0;
    g_fr[0].ipool = 32;
    vk_frame_check();
    g_fr[0].ipool = 0;
    sets = 32 * 1024;
    vk_frame_check();
    assert(advances == 3 && !submits);
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "slice.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
print("perf_slice_begin PASS")
