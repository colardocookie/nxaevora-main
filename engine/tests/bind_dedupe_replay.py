# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the native bind callbacks with their packet builders and a sender that can refuse a packet."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
nvn = src / "nx/gpu/nvn"
native = (nvn / "nvn_native.c").read_text()


def section(first, after):
    start = native.index(first)
    return native[start:native.index(after, start)]


fixture = r"""
#include "nx/gpu/nvn/nvn_native.h"
#include "nx/gpu/nvn/nvn_dirty.h"
#include "nx/gpu/nvn/bind_dedupe.h"
#include "nx/gpu/maxwell/const_fast.h"
u32 g_perf_const_fast;
#include <assert.h>
#include <string.h>
#define LOG_LIMIT(...) ((void)0)
#define NVN_TEXTURE_DESCRIPTOR_FLAG 1
int g_perf_replay, g_nvn_blend_targets;
static int sends, refuse, refusals;
static uint32_t last_count, param[3], data[3];
static int vertex_format_word(uint32_t index, uint32_t* word) {
    *word = index;
    return 1;
}
static int replay_bind_send(NvnNativeReplayHost* h, const uint32_t* words, uint32_t n) {
    (void)h;
    assert(words && n);
    if (sends < 3 && n >= 3) {
        param[sends] = words[0];
        data[sends] = words[2];
    }
    ++sends;
    last_count = n;
    return !refuse;
}
static void replay_bind_refuse(NvnNativeReplayHost* h, const char* name, int32_t stage, int32_t slot, uint32_t word) {
    (void)h; (void)name; (void)stage; (void)slot; (void)word;
    ++refusals;
}
""" + section("#define NVN_DG_", "/* Consumer validation") + section("u32 g_perf_bind_dedupe;", "/* Native side consumers") + section(
    "static int replay_host_bind_image(", "static int replay_host_clear_depth_stencil("
) + section(
    "static int replay_host_bind_state(", "/* One refusal line"
) + section(
    "static void replay_bind_send_blend_slots", "/* The replay thread writes these"
) + section("static int replay_host_bind_vertex_attrib", "static int replay_host_descriptor_pool") + r"""
static GpuChannel ch;
static NvnNativeReplayHost h;
static void reset(unsigned mask) {
    memset(&h, 0, sizeof h);
    h.channel = &ch;
    ch.r3d[NVN_MME_DRIVER_CONSTANTS_REGISTER] = 0x1000;
    sends = refusals = refuse = g_nvn_blend_targets = 0;
    g_perf_bind_dedupe = mask;
}
static void bind_all(unsigned value) {
    NvnOpBindBuffer b = {.kind = NVN_BIND_STORAGE, .addr = value, .size = 256};
    NvnOpBindState state = {.kind = NVN_STATE_PATCH_SIZE, .words = 1, .w = {value}};
    NvnOpBindVertexAttrib a = {.count = 1, .w = {value}};
    NvnOpBindVertexStream s = {.count = 1, .stride = {value}};
    assert(replay_host_bind_texture(&h, 0, 0, value));
    assert(replay_host_bind_buffer(&h, &b));
    b.kind = NVN_BIND_UNIFORM;
    assert(replay_host_bind_buffer(&h, &b));
    b.kind = NVN_BIND_VERTEX;
    assert(replay_host_bind_buffer(&h, &b));
    assert(replay_host_bind_state(&h, &state));
    assert(replay_host_bind_vertex_attrib(&h, &a));
    assert(replay_host_bind_vertex_stream(&h, &s));
    replay_bind_send_all(&h);
}
static void modes(void) {
    for (unsigned mask = 0; mask < 8; ++mask) {
        reset(mask);
        bind_all(1);
        assert(sends == 7 && !refusals);
        bind_all(1);
        assert(sends == 14 - 2 * !!(mask & 1) - 2 * !!(mask & 2) - 3 * !!(mask & 4));
        assert(h.vattrib_binds == 2 && h.vstream_binds == 2);
        refuse = 1;
        bind_all(2);
        assert(refusals == 7);
        int before = sends;
        refuse = 0;
        bind_all(2);
        assert(sends == before + 7);
    }
}
static void storage(unsigned stage, unsigned slot, uint64_t size) {
    NvnOpBindBuffer b = {NVN_BIND_STORAGE, stage, slot, 1, 0x1000 + slot * 256, size};
    assert(replay_host_bind_buffer(&h, &b));
}
static void runs(void) {
    for (int mode = 0; mode <= 1; ++mode) {
        reset(mode);
        for (int i = 0; i < 4; ++i) storage(0, i, 256);
        replay_bind_send_all(&h);
        assert(sends == (mode ? 1 : 4) && last_count == (mode ? 18 : 6));
        assert(!h.storage_dirty_n[0]);
    }
    for (int i = 0; i < 4; ++i) storage(0, i, 256);
    assert(!h.storage_dirty_n[0]);
    storage(0, 5, 256);
    storage(0, 6, UINT64_MAX);
    storage(0, 7, 256);
    replay_bind_send_all(&h);
    assert(refusals == 1 && sends == 3 && !h.storage_sent[0][6] && !h.storage_dirty_n[0]);
    reset(1);
    storage(3, 0, 256);
    replay_bind_send_all(&h);
    storage(3, 0, 256);
    storage(0, 16, 256);
    replay_bind_send_all(&h);
    assert(sends == 3);
    assert(param[1] == param[2] && data[1] == 0x2000 && data[2] == 0x1000);
    storage(3, 0, 256);
    replay_bind_send_all(&h);
    assert(sends == 4);
    reset(1);
    for (int i = 0; i < 128; ++i) storage(4, i, 256);
    replay_bind_send_all(&h);
    assert(sends == 1 && last_count == 514 && !h.storage_dirty_n[4]);
}
static void render_enable(void) {
    NvnOpBindState op = {.kind = NVN_STATE_RENDER_ENABLE, .words = NVN_RENDER_ENABLE_STATE_WORDS,
                         .w = {NVN_RENDER_ENABLE_FORM_VALUE, 1}};
    reset(7);
    for (int i = 0; i < 2; ++i) {
        assert(replay_host_bind_state(&h, &op));
        replay_bind_send_all(&h);
    }
    assert(sends == 1 && !refusals);
    op.w[0] = NVN_RENDER_ENABLE_FORM_CONDITIONAL;
    op.w[3] = 0x1000;
    for (unsigned condition = 0; condition < NVN_RENDER_ENABLE_CONDITION_COUNT; ++condition) {
        reset(7);
        op.w[1] = condition;
        for (int i = 0; i < 2; ++i) {
            /* The report can change between draws without changing the command words. */
            assert(replay_host_bind_state(&h, &op));
            replay_bind_send_all(&h);
            assert(sends == i + 1 && last_count == 4 && !refusals);
        }
    }
}
static void images(void) {
    NvnOpBindImage image = {.stage = 2, .count = 1, .handle = {0x42}};
    for (int before = 0; before <= 1; ++before) {
        reset(7);
        assert(replay_host_bind_texture(&h, 2, 32, 0x11));
        replay_bind_send_all(&h);
        assert(sends == 1 && h.texture_sent[2][32]);
        if (before) assert(replay_host_bind_texture(&h, 2, 32, 0x11));
        assert(replay_host_bind_image(&h, &image));
        assert(sends == 2 && !h.texture_sent[2][32] && h.texture_dirty_n[2] == before);
        if (!before) assert(replay_host_bind_texture(&h, 2, 32, 0x11));
        replay_bind_send_all(&h);
        assert(sends == 3 && !refusals && h.texture_sent[2][32]);
        assert(replay_host_bind_texture(&h, 2, 32, 0x11));
        replay_bind_send_all(&h);
        assert(sends == 3);
        assert(replay_host_bind_image(&h, &image));
        replay_bind_send_all(&h);
        assert(sends == 4 && !h.texture_dirty_n[2]); /* no repeat in this draw */
    }
    reset(7);
    image.first = 31;
    image.count = 2;
    image.plural = 1;
    memset(h.texture_sent, 1, sizeof h.texture_sent);
    assert(replay_host_bind_image(&h, &image));
    assert(h.texture_sent[2][62] && !h.texture_sent[2][63] && !h.texture_sent[2][64] && h.texture_sent[2][65]);
    assert(h.texture_sent[1][63] && h.texture_sent[3][64]);
    image.first = 95;
    assert(replay_host_bind_image(&h, &image));
    assert(h.texture_sent[2][126] && !h.texture_sent[2][127] && h.texture_sent[3][0]);
    image.first = 96;
    assert(replay_host_bind_image(&h, &image));
    assert(h.texture_sent[3][0] && h.texture_sent[3][1] && !refusals);
}
static void guards(void) {
    reset(7);
    bind_all(1);
    ch.r3d[NVN_MME_DRIVER_CONSTANTS_REGISTER] = 0x2000;
    bind_all(1);
    assert(sends == 9);
    ch.r3d[NVN_MME_DRIVER_CONSTANTS_REGISTER] = 0;
    bind_all(1);
    bind_all(1);
    assert(sends == 13);
    const unsigned c = NVN_BIND_STAGE_COMPUTE;
    assert(replay_host_bind_texture(&h, c, 0, 1));
    storage(c, 0, 256);
    replay_bind_send_all(&h);
    assert(h.texture_dirty[c][0] && h.storage_dirty[c][0] && sends == 13);
    NvnOpBindBuffer v = {.kind = NVN_BIND_VERTEX, .addr = 1};
    assert(replay_host_bind_buffer(&h, &v));
    replay_bind_send_all(&h);
    assert(!h.vertex_sent[0] && sends == 13);
    v.size = 256;
    assert(replay_host_bind_buffer(&h, &v));
    replay_bind_send_all(&h);
    assert(sends == 14);
    v.kind = NVN_BIND_UNIFORM;
    v.stage = c;
    assert(replay_host_bind_buffer(&h, &v) && h.uniform_dirty[c][0]);
    NvnOpBindVertexStream stream = {.count = 1, .stride = {0x1001}};
    assert(replay_host_bind_vertex_stream(&h, &stream) && !h.vertex_stream_dirty);
    stream.divisor[0] = 1;
    assert(replay_host_bind_vertex_stream(&h, &stream) && h.vertex_stream_dirty);
    replay_bind_send_all(&h);
    assert(replay_host_bind_texture_plural(&h, 0, 0, 1));
    assert(replay_host_bind_texture_plural(&h, 0, 1, 2));
    ch.r3d[NVN_MME_DRIVER_CONSTANTS_REGISTER] = 0x3000;
    replay_bind_send_all(&h);
    assert(h.texture_sent[0][0] && h.texture_sent[0][1]);
    assert(replay_host_bind_texture(&h, 0, 0, 1) && h.texture_dirty[0][0]);
    g_nvn_blend_targets = 1;
    NvnOpBindState state = {.kind = NVN_STATE_BLEND, .words = 2};
    h.state_sent[state.kind] = h.state[state.kind].bound = 1;
    assert(replay_host_bind_state(&h, &state) && h.state_dirty[state.kind]);
    state.kind = NVN_STATE_MULTISAMPLE;
    h.state_sent[state.kind] = h.state[state.kind].bound = 1;
    assert(replay_host_bind_state(&h, &state) && h.state_dirty[state.kind]);
}
int main(void) {
    for (g_perf_const_fast = 0; g_perf_const_fast <= 4; g_perf_const_fast += 4)
        for (g_perf_replay = 0; g_perf_replay <= 3; ++g_perf_replay) {
            modes();
            runs();
            guards();
            render_enable();
            images();
            reset(1);
            for (int repeat = 0; repeat < 2; ++repeat) {
                assert(replay_host_bind_texture_plural(&h, 0, 0, 1));
                assert(replay_host_bind_texture_plural(&h, 0, 1, 2));
                replay_bind_send_all(&h);
                assert(sends == (g_perf_const_fast ? 1 : 2));
            }
        }
    return 0;
}
"""

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "bind_replay.exe"
    subprocess.run([*(sys.argv[1:] or ["cc"]), "-std=gnu2x", "-Wall", "-Wextra", "-Werror", "-I", str(src),
                    "-x", "c", "-", str(nvn / "nvn_params.c"), "-lm", "-o", str(exe)], input=fixture,
                   text=True, check=True)
    subprocess.run([exe], check=True)
