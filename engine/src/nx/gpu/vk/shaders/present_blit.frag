// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// Linear swapchain present pass: samples the flipped sub-rect of the game frame with half-texel edge clamp
// and outputs opaque alpha (1.0) so it matches vkCmdBlitImage(VK_FILTER_LINEAR) + vk_ui_draw in one TBDR pass.
#version 450
layout(location = 0) in vec2 v_uv;
layout(set = 0, binding = 0) uniform sampler2D u_src;
layout(push_constant) uniform Pass {
    vec4 dst;   // dx, dy, width, height in swapchain pixels
    vec4 uv;    // u0, v0, u1, v1 (may be reversed by flip_src)
    vec2 size;  // source image width, height in texels
    float pad0;
    uint pad1;
} pc;
layout(location = 0) out vec4 o;
void main() {
    vec2 t = (gl_FragCoord.xy - pc.dst.xy) / pc.dst.zw;
    vec2 uv = mix(pc.uv.xy, pc.uv.zw, t);
    vec2 half_texel = vec2(0.5) / max(pc.size, vec2(1.0));
    vec2 lo = min(pc.uv.xy, pc.uv.zw) + half_texel;
    vec2 hi = max(pc.uv.xy, pc.uv.zw) - half_texel;
    vec2 c_lo = min(lo, hi);
    vec2 c_hi = max(lo, hi);
    o = vec4(texture(u_src, clamp(uv, c_lo, c_hi)).rgb, 1.0);
}
