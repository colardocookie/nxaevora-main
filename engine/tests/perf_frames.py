# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise slot holds and the lock boundary using the production frame and presentation code."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
cmd = (src / "nx/gpu/vk/cmd.c").read_text()
renderer = (src / "nx/gpu/vk/renderer.c").read_text()


def function(signature):
    start = cmd.index(signature)
    return cmd[start:cmd.index("\n}", start) + 2] + "\n"


globals_ = cmd[cmd.index("u32 g_vk_frames ="):cmd.index("static u64 g_dead_bytes;")]
wait = cmd[cmd.index("void vk_wait_submit_recycle("):cmd.index("void vk_wait_submit(")]
present = renderer[renderer.index("    const u64 prewait ="):renderer.index("\n}", renderer.index("    const u64 prewait ="))]
recycle = cmd[cmd.index("static void frame_recycle("):cmd.index("    vk_buf_xfb_land_old();")]
code = r'''
#include "nx/gpu/vk/frame_ring.h"
#include <assert.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct { u64 last, hold; int fresh, recording; } Frame;
''' + globals_ + r'''
static u64 g_frame_id, sub, waited, landed;
static u32 g_cur;
static int locked, expect_lock;
enum { PT_TL_RECYCLE = 1 };
#define SNX_ZONE(...)
#define perf_submit_why(...) assert(0)
#define vk_submit(...) assert(0)
static u64 vk_submit_number(void) { return sub; }
static void timeline_wait(u64 value, int site) {
    assert(locked == expect_lock && site == PT_TL_RECYCLE && !waited);
    waited = value;
}
static void land_through(u64 value, int gap) {
    assert(locked && value == waited && !gap);
    landed = value;
}
static void vk_unlock(void) {
    assert(locked);
    locked = 0;
    /* A different thread can increase the hold as soon as the lock drops. */
    g_fr[g_cur].hold = 91;
}
''' + function("void vk_frame_next(") + function("void vk_frame_hold(") + function("u64 vk_frame_recycle_done(") + wait
code += recycle + "}\nstatic void present_end(void) {\n" + present + r'''
}
int main(void) {
    assert(g_vk_frames == 2 && !g_vk_recycle_prewait);
    for (g_vk_frames = 2; g_vk_frames <= 3; g_vk_frames++) {
        g_frame_id = g_cur = 0;
        for (int i = 0; i < 100; i++) {
            assert(g_frame_id == (u64)i && g_cur == i % g_vk_frames);
            for (u64 age = 0; age <= 4; age++) {
                memset(g_fr, 0, sizeof g_fr);
                sub = 80;
                vk_frame_hold(g_frame_id - age);
                sub = 12;
                vk_frame_hold(g_frame_id - age);
                vk_frame_hold(g_frame_id + 1);
                for (u32 j = 0; j < VK_FRAMES_MAX; j++) {
                    int live = age && age <= g_frame_id && age < g_vk_frames;
                    int held = live && j == (g_frame_id - age) % g_vk_frames;
                    assert(g_fr[j].hold == (held ? 80u : 0u));
                }
            }
            vk_frame_next();
            assert(g_fr[g_cur].fresh);
        }
        /* The oldest live frame becomes the next slot, including age two in a three-slot ring. */
        sub = 75;
        vk_frame_hold(g_frame_id - (g_vk_frames - 1));
        vk_frame_next();
        Frame* f = &g_fr[g_cur];
        assert(f->hold == 75);
        for (int enabled = 0; enabled <= 1; enabled++) {
            g_vk_recycle_prewait = enabled;
            *f = (Frame){.last=68, .hold=75, .fresh=1};
            locked = 1;
            expect_lock = 0;
            waited = landed = 0;
            present_end();
            assert(!locked && waited == (enabled ? 75u : 0u) && !landed);
            locked = expect_lock = 1;
            waited = 0;
            frame_recycle(f);
            assert(waited == 91 && landed == 91 && !f->last && !f->hold);
        }
        f->last = 15;
        f->fresh = 0;
        waited = 0;
        present_end();
        assert(!locked && !waited);
    }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "frames.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
print("perf_frames PASS")
