# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Check the fragment variant's key from draw lookup to the shipped library index."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
vk = src / "nx/gpu/vk"
pipeline = (vk / "pipeline.c").read_text()
render = (vk / "render.c").read_text()


def section(text, start, end="\n}"):
    i = text.index(start)
    j = text.index(end, i)
    return text[i:j] + ("\n}\n" if end == "\n}" else "")


program = """
#include <assert.h>
#include <string.h>
#include "nx/gpu/shader/shader.h"
typedef struct { u32 r3d[0x85]; } GpuChannel;
typedef struct {
    ShaderInfo si;
    u32 mask[20], clen, clen_a;
    u64 hash, qh, qh_a;
    int stage;
} VkSh;
typedef struct { u64 hash, qh, qh_a, at; u32 clen, clen_a, stage, clip, lib, lib_state; } ShipIdx;
static struct { ShipIdx idx[4]; u32 icap; } g_pf = {.icap = 4};
typedef u32 VkPipeline;
enum { VK_NULL_HANDLE, PIPE_PARTS_LIB_NONE, PIPE_PARTS_LIB_MADE };
static VkSh variant;
"""
program += section(render, "typedef struct {\n    u64 tm, ts, dm;", "} FsKey;") + "} FsKey;\n"
program += section(pipeline, "static void sh_key_info(")
program += section(pipeline, "VkSh* vk_shader_get(", "    pf_merge();")
program += section(pipeline, "    u32 mask[20] = {(u32)int_mask", "    if (stage == ST_GS")
program += """
    variant.stage = stage;
    memcpy(variant.mask, mask, sizeof mask);
    sh_key_info(&variant.si, stage, mask, xfb);
    return &variant;
}
"""
program += section(render, "static VkSh* fs_variant(")
program += section(render, "static int fs_key_zero(")
program += section(pipeline, "static ShipIdx* idx_slot(")
program += section(pipeline, "static int ship_key_only_clip(")
program += section(pipeline, "static int parts_shader_library(")
program += """
int main(void) {
    VkSh normal = {.stage = ST_FS};
    FsKey key = {0};
    assert(fs_key_zero(&key) && fs_variant(NULL, 0, &normal, &key) == &normal);
    key.dual_src = 1;
    VkSh* dual = fs_variant(NULL, 0, &normal, &key);
    assert(!fs_key_zero(&key) && dual != &normal && dual->si.stage_key.dual_src);
    assert(memcmp(normal.mask, dual->mask, sizeof normal.mask));
    ShipIdx* entry = idx_slot(0, ST_FS, 0, 0, 0, 0, 0);
    *entry = (ShipIdx){.at = 1, .stage = ST_FS, .lib_state = PIPE_PARTS_LIB_MADE, .lib = 17};
    VkPipeline lib;
    u32 state;
    assert(parts_shader_library(&normal, ST_FS, &lib, &state) && lib == 17);
    assert(!parts_shader_library(dual, ST_FS, &lib, &state) && !lib);
    entry = idx_slot(0, ST_FS, dual->mask[6], 0, 0, 0, 0);
    *entry = (ShipIdx){.at = 2, .stage = ST_FS, .clip = 1, .lib_state = PIPE_PARTS_LIB_MADE, .lib = 23};
    assert(parts_shader_library(dual, ST_FS, &lib, &state) && lib == 23);
    assert(parts_shader_library(&normal, ST_FS, &lib, &state) && lib == 17);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    source = Path(directory) / "key.c"
    source.write_text(program)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
