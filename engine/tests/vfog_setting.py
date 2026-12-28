# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the fog switch across draw setup, bank 3 binding, apply and frame boundaries."""
from pathlib import Path
import subprocess
import sys
import tempfile

vk = Path(__file__).resolve().parents[1] / "src/nx/gpu/vk"
fog = (vk / "vfog.c").read_text()
render = (vk / "render.c").read_text()


def section(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


def function(signature):
    return section(fog, signature, "\n}") + "\n}\n"


code = r"""
#include <assert.h>
#include <string.h>
static struct { int volumetric_fog; } g_settings;
typedef struct { int valid; } AoPassKey;
static struct {
    int disabled, setting_valid, setting_on, frame_valid, tried, captured, have_lit, ran_frame, pass_count;
    int have_history, new_images, inject_frames, cur, clock_started, cut_valid;
    int pipe, pipe_inject, pipe_integrate, format, density[2], integrated, sky;
    AoPassKey last_pass;
} g_vfog;
#define VK_NULL_HANDLE 0
#define VK_FORMAT_UNDEFINED 0
#define vfog_pipeline_retire(p) ((void)0)
#define vfog_image_drop(p) ((void)0)
#define vfog_shaft_free() ((void)0)
#define vfog_maps_clear() ((void)0)
#define vfog_maps_end_frame() ((void)0)
static int reads;
#define __atomic_load_n(p, order) (++reads, __atomic_load_n(p, order))
"""
code += function("int vk_vfog_on(void) {")
code += function("void vk_vfog_free(void) {")
code += function("void vk_vfog_present(void) {")
code += "static int setup(void) {\n"
code += section(render, "    const int vfog_on =", "    const int bls_on =")
code += "    return vfog_on;\n}\n"
code += r"""
#define vfog_lit_program(fs) 1
#define vfog_bank_mute_block(...) return 1
static int mute(void) {
    int stage = 4, i = 3;
"""
code += section(render, "        if (stage == 4 && i == 3 && vk_vfog_on()", "        if (memo && (memo->key.dyn_cb_mask")
code += "    return 0;\n}\n"
# Stop at the entry to the enabled pass. Keep the off path's real frame-state cleanup.
code += "static int enabled;\nstatic void before(void) {\n    enabled = 0;\n"
code += section(fog, "    if (!vk_vfog_on()) {", "    if (!g_vfog.frame_valid")
code += r"""
    enabled = 1;
}
int main(void) {
    for (int on = 0; on <= 1; ++on) {
        reads = 0;
        g_settings.volumetric_fog = on;
        assert(setup() == on);
        before();
        assert(enabled == on && mute() == on);
        g_settings.volumetric_fog = !on;
        assert(mute() == on);
        before();
        assert(enabled == on && setup() == on && reads == 1);
        vk_vfog_present();
        assert(setup() == !on && reads == 2);
        g_settings.volumetric_fog = on;
        vk_vfog_free();
        assert(setup() == on && reads == 3);
        vk_vfog_present();
    }
    assert(setup());
    g_vfog.disabled = 1;
    assert(!mute());
    vk_vfog_free();
    assert(!setup());
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "vfog_setting.c"
    exe = Path(tmp) / "vfog_setting.exe"
    source.write_text(code)
    subprocess.run((sys.argv[1:] or ["cc"]) + [str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
