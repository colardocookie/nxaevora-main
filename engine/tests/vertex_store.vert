// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// XS-1's T1 (tests/vertex_store.c): a vertex program that stores its output words as the translator's capture by
// stores does (spirv_translate.c xfb_store): slot = VertexIndex - first_vertex, each buffer's words only where
// slot < slots[b], at slot * stride + offset. BIG uses every uniform buffer and every other storage buffer of the
// vertex set besides, as the most a capturing program may bind (D1-c: Metal counts the slots used).
#version 450

layout(std430, set = 0, binding = 0) readonly buffer Words { uint w[]; } words; // first_vertex, slots[0], slots[1]
layout(std430, set = 0, binding = 1) writeonly buffer Out0 { uint w[]; } out0;
layout(std430, set = 0, binding = 2) writeonly buffer Out1 { uint w[]; } out1;
layout(push_constant) uniform Strides { uint stride0, stride1; } p; // in words

#ifdef BIG
layout(std140, set = 0, binding = 3) uniform Block { vec4 v; } u[18];
layout(std430, set = 0, binding = 4) readonly buffer Global { uint w[]; } g[11];
#endif

layout(location = 0) out vec4 attr;

void main() {
    uint slot = uint(gl_VertexIndex) - words.w[0];
    vec4 v = vec4(float(slot), float(slot) * 0.5 + 1.0, -float(slot), 3.0);
#ifdef BIG
    vec4 s = u[0].v + u[1].v + u[2].v + u[3].v + u[4].v + u[5].v + u[6].v + u[7].v + u[8].v + u[9].v + u[10].v +
             u[11].v + u[12].v + u[13].v + u[14].v + u[15].v + u[16].v + u[17].v;
    uint t = g[0].w[0] + g[1].w[0] + g[2].w[0] + g[3].w[0] + g[4].w[0] + g[5].w[0] + g[6].w[0] + g[7].w[0] +
             g[8].w[0] + g[9].w[0] + g[10].w[0];
    v += s * 0.0 + vec4(float(t) * 0.0); // used, and zero: the test fills both with zeros
#endif
    attr = v;
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
    gl_PointSize = 1.0;
    if (slot < words.w[1])
        for (uint k = 0u; k < 4u; k++) out0.w[slot * p.stride0 + k] = floatBitsToUint(v[k]);
    if (slot < words.w[2]) out1.w[slot * p.stride1 + 1u] = floatBitsToUint(v.y); // one word at offset 4
}
