// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#version 450
layout(location = 0) in vec2 v_uv;
layout(set = 0, binding = 0) uniform sampler2D u_depth;
layout(push_constant) uniform DepthBlitPC {
    uvec4 src_rect;  // origin, extent
    uvec4 dst_rect;  // origin, extent
    uvec4 src_clamp; // inclusive lower and upper corners
} pc;
void main() {
    // Integer pixel centers avoid rounding down at exact texel boundaries.
    uvec2 pixel = uvec2(gl_FragCoord.xy) - pc.dst_rect.xy;
    uvec2 extent = pc.src_rect.zw;
    uvec2 offset = (pixel * extent + (extent >> 1u)) / pc.dst_rect.zw;
    uvec2 coord = clamp(pc.src_rect.xy + offset, pc.src_clamp.xy, pc.src_clamp.zw);
    gl_FragDepth = texelFetch(u_depth, ivec2(coord), 0).r;
}
