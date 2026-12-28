# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the second lit shader's cascade size and both tap paths with Clang vectors."""
from pathlib import Path
import subprocess
import sys
import tempfile

shader = Path(__file__).resolve().parents[1] / "src/nx/gpu/vk/shaders/bls_lit.frag"
text = shader.read_text()
start = text.index("\n", text.index("    recv = max(recv, 0.0);"))
taps = text[start:text.index("        float tap = texture(u_cascade", start)]

fixture = r"""
#include <assert.h>
#include <math.h>
#include <stdint.h>
typedef float vec2 __attribute__((ext_vector_type(2)));
#define precise
#define floor __builtin_elementwise_floor
#define textureSize(sampler, lod) (sampler)
#define SPLAT(x) ((vec2)(x))
#define PAIR(x,y) ((vec2){x,y})
#define SELECT(x,y,fn,...) fn
#define vec2(...) SELECT(__VA_ARGS__, PAIR, SPLAT)(__VA_ARGS__)
#define b1f(value) (value)
#define b3f(value) (value)

static void check(unsigned mask, float scale, vec2 device, vec2 guest, unsigned BLS_FAST_FLAGS) {
    struct { struct { unsigned x, y, z, w; } texel; } pc = {{mask, 0, ~mask, 0}};
    struct { struct { float x, y, z, w; } scale[2]; } render_scale = {{{1.f / scale, 0, scale, 0}}};
    struct { vec2 xy; } u_cascade = {device};
    const vec2 cascade_uv = {0.25f, 0.75f};
    const float BLS_CASCADE_TAP_SCALE = 1.5f;
    float BLS_TAP_X[16], BLS_TAP_Y[16];
    for (int i = 0; i < 16; ++i) {
        BLS_TAP_X[i] = i + 1;
        BLS_TAP_Y[i] = i - 16;
    }
""" + taps + r"""
        assert(cascade_size.x == guest.x && cascade_size.y == guest.y);
        assert(fabsf(tap_uv.x - (0.25f + (t + 1) * 1.5f / guest.x)) < 1e-6f);
        assert(fabsf(tap_uv.y - (0.75f + (t - 16) * 1.5f / guest.y)) < 1e-6f);
        tap_lit += 1.0f; /* every test tap is lit */
    }
    assert(tap_lit == 16.0f);
}
int main(void) {
    const vec2 native = {1024, 512}, doubled = {2048, 1024};
    for (unsigned flags = 0; flags < 4; ++flags) {
        check(8, 1, native, native, flags);
        check(8, 2, doubled, native, flags);
        check(8, 4.f / 3.f, (vec2){1365, 683}, native, flags);
        check(8, 2.f / 3.f, (vec2){640, 320}, (vec2){960, 480}, flags);
        check(0, 2, doubled, doubled, flags);
        check(~8u, 2, doubled, doubled, flags);
        check(~0u, 3, (vec2){3073, 1535}, native, flags);
        check(8, 2, (vec2){2047, 1023}, native, flags);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "cascade.c"
    exe = source.with_suffix(".exe")
    source.write_text(fixture)
    subprocess.run((sys.argv[1:] or ["clang"]) + ["-std=gnu11", str(source), "-lm", "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
