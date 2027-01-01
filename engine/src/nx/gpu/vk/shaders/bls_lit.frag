// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The Better Lighting System's lit program: our own code for the game's two lit fragment programs. BLS_LIT_SECOND=0 (or
// absent) is 0x89619027ba43e5d3; BLS_LIT_SECOND=1 is 0xfddd1ce88da11da0, the second lit draw that lights the terrain
// ground. Both have the game program's interface (fragment set 1, the textures at 34 + slot, the constant banks, the
// render scale, the 48-byte push constant and output 0) and read every value from them at run time.
// Section and line numbers below are the specification of the BLS explorer reports (bls-explorer-3c.md, and
// bls-explorer-8.md for the second program).
#version 450
#ifndef BLS_LIT_SECOND
#define BLS_LIT_SECOND 0
#endif

// SNX_ARCEUS_BLS_FAST_4K defaults to 1. Bit 0 reuses calculations. Bit 1 scales the sample count.
layout(constant_id = 0) const uint BLS_FAST_FLAGS = 0u;

layout(location = 0) in vec4 v_attr0; // the game program's fragment input
layout(location = 0) out vec4 o_colour;

#if BLS_LIT_SECOND
// fddd1ce8's fragment set 1 (explorer-8 Inputs): 12 slots at 34-45, binding 37 the cascade 2D array (explorer-7 Q3).
layout(set = 1, binding = 34) uniform sampler2D u_depth;         // slot 0, 0x32
layout(set = 1, binding = 35) uniform sampler2D u_normal;        // slot 1, 0x2C
layout(set = 1, binding = 36) uniform sampler2D u_size;          // slot 2, 0x36 as 2D, the cube size query
layout(set = 1, binding = 37) uniform sampler2DArray u_cascade;  // slot 3, 0x28: the cascade shadow layers
layout(set = 1, binding = 38) uniform sampler2D u_specular_vol;  // slot 4, 0xA
layout(set = 1, binding = 39) uniform samplerCube u_reflection;  // slot 5, 0x36 as a cube
layout(set = 1, binding = 40) uniform samplerCube u_diffuse;     // slot 6, 0x34
layout(set = 1, binding = 41) uniform sampler2D u_material;      // slot 7, 0x2A: base colour and the material byte
layout(set = 1, binding = 42) uniform sampler2D u_diffuse_vol;   // slot 8, 0x8
layout(set = 1, binding = 43) uniform sampler2D u_cloud;         // slot 9, 0x40: the cloud shadow
layout(set = 1, binding = 44) uniform sampler2D u_unknown;       // slot 10, 0x3A
layout(set = 1, binding = 45) uniform sampler2D u_metal;         // slot 11, 0x2E: the material record in .b/.a
layout(set = 1, binding = 1) uniform BlsBank1 { uvec4 word[4096]; } b1;
layout(set = 1, binding = 3) uniform BlsBank3 { uvec4 word[4096]; } b3;
layout(set = 1, binding = 4) uniform BlsBank4 { uvec4 word[4096]; } b4;
layout(set = 1, binding = 5) uniform BlsBank5 { uvec4 word[4096]; } b5;
layout(set = 1, binding = 16) uniform BlsBank16 { uvec4 word[4096]; } b16;
layout(set = 1, binding = 106) uniform BlsScale { vec4 scale[3]; } render_scale; // [0].x: 1 / the resolution scale; [1].x: the terrain shine; [1].y: the sky ambient; [1].z: the contact shadows; [1].w 1 for the Contact shadows debug view; [2].x the foliage light on; [2].y the foliage strength; [2].z the foliage debug view
#else
// The game program's fragment set 1: its texture slots and constant banks (spec 6-9).
layout(set = 1, binding = 34) uniform sampler2D u_normal;       // slot 0, 0x2C: octahedral normal and roughness
layout(set = 1, binding = 35) uniform sampler2D u_depth;        // slot 1, 0x32
layout(set = 1, binding = 36) uniform sampler2D u_size;         // slot 2, 0x36 as 2D
layout(set = 1, binding = 37) uniform sampler2D u_occlusion;    // slot 3, 0x38
layout(set = 1, binding = 38) uniform sampler2D u_material;     // slot 4, 0x2A: base colour and the material byte
layout(set = 1, binding = 39) uniform sampler2D u_metal;        // slot 5, 0x2E: 1 - occlusion in R, metalness in G
layout(set = 1, binding = 40) uniform samplerCube u_diffuse;     // slot 6, 0x34
layout(set = 1, binding = 41) uniform sampler2D u_diffuse_vol;   // slot 7, 0x8
layout(set = 1, binding = 42) uniform samplerCube u_reflection;  // slot 8, 0x36 as a cube
layout(set = 1, binding = 43) uniform sampler2D u_specular_vol;  // slot 9, 0xA
layout(set = 1, binding = 44) uniform sampler2D u_shadow;        // slot 10, 0xC: the sun shadow mask
layout(set = 1, binding = 45) uniform sampler2D u_emissive;      // slot 11, 0x30
layout(set = 1, binding = 46) uniform sampler2D u_unknown;       // slot 12, 0x3A
layout(set = 1, binding = 1) uniform BlsBank1 { uvec4 word[4096]; } b1;
layout(set = 1, binding = 3) uniform BlsBank3 { uvec4 word[4096]; } b3;
layout(set = 1, binding = 4) uniform BlsBank4 { uvec4 word[4096]; } b4;
layout(set = 1, binding = 16) uniform BlsBank16 { uvec4 word[4096]; } b16;
layout(set = 1, binding = 106) uniform BlsScale { vec4 scale[3]; } render_scale; // [0].x: 1 / the resolution scale; [1].x: the terrain shine; [1].y: the sky ambient; [1].z: the contact shadows; [1].w 1 for the Contact shadows debug view; [2].x the foliage light on; [2].y the foliage strength; [2].z the foliage debug view
#endif
// The host AO of the indirect term at binding 47: the resolved AO, or white (1) when the AO is not applied.
layout(set = 1, binding = 47) uniform sampler2D u_ao;

layout(push_constant) uniform BlsPush {
    vec4 vert;   // offset 0
    vec4 frag;   // offset 16
    uvec4 texel; // offset 32: x/y the scaled slots 0-31/32-63, z/w the same for the own-position bit
} pc;

const float PI = 3.141592653589793;

// The host AO factor of this pixel: the resolved AO's red, or white (1) when the AO is not applied. The resolve writes
// the scene's full size, so the lit pixel index is the texel.
float ao_indirect(void) {
    // texelFetch ignores the sampler's clamp: hold the coordinate in the image, so the 1 x 1 white image reads (0, 0).
    const ivec2 at = clamp(ivec2(gl_FragCoord.xy), ivec2(0), textureSize(u_ao, 0) - ivec2(1));
    return texelFetch(u_ao, at, 0).r;
}

#if BLS_LIT_SECOND
// fddd1ce8's constants, each with its specification line (reports/bls-explorer-8.md). The offsets are byte offsets in
// their bank. Bank 1 is read to 0xB8, so BLS_VOLUME is its last word.
const uint BLS_ENV_F0 = 0x1Cu;             // F2 item 2: the environment BRDF's F0 (bank 1)
const uint BLS_BRDF_C = 0x04u;             // F2 item 2: c = r * cb1[0x04] + 0.0425 (bank 1)
const uint BLS_BRDF_A1 = 0x08u;            // F2 item 2: A = g * cb1[0x14] + r * cb1[0x08] + 1.04 (bank 1)
const uint BLS_BRDF_B1 = 0x0Cu;            // F2 item 2: B = g * cb1[0x18] + r * cb1[0x0C] - 0.04 (bank 1)
const uint BLS_BRDF_A0 = 0x14u;            // F2 item 2: cb1[0x14] (bank 1)
const uint BLS_BRDF_B0 = 0x18u;            // F2 item 2: cb1[0x18] (bank 1)
const uint BLS_VOLUME = 0xB8u;             // new line 14: cb1[0xB8] scales the volume term (bank 1)
const uint BLS_RECV_ROUGH = 0x24u;         // F1 item 3: cb1[0x24] in the receiver depth (bank 1)
const uint BLS_RATIO_SCALE = 0x650u;       // new line 1: ratio = Vlen / cb3[0x650] (bank 3)
const uint BLS_CASCADE_COUNT = 0x65Cu;     // new line 2: the cap int(cb3[0x65C]) - 1 (bank 3)
const uint BLS_CASCADE_T0 = 0x660u;        // new line 2: the first distance threshold (bank 3)
const uint BLS_CASCADE_T1 = 0x664u;        // new line 2: the second distance threshold (bank 3)
const uint BLS_CASCADE_T2 = 0x668u;        // new line 2: the third distance threshold (bank 3)
const uint BLS_CASCADE_FADE = 0x654u;      // new line 6: the cascade fade exponent (bank 3)
const uint BLS_CASCADE_TAP_SCALE = 0x344u; // new line 4: the tap uv scale (bank 3)
const uint BLS_RECV_SLOPE = 0x340u;        // F1 item 3: cb3[0x340] in the receiver depth (bank 3)
const uint BLS_CLOUD_U = 0x5A0u;           // new line 8: the cloud u scale (bank 3)
const uint BLS_CLOUD_V = 0x5A4u;           // new line 8: the cloud v scale (bank 3)
const uint BLS_CLOUD_OFF_U = 0x5A8u;       // new line 8: the cloud u offset (bank 3)
const uint BLS_CLOUD_OFF_V = 0x5ACu;       // new line 8: the cloud v offset (bank 3)
const uint BLS_CLOUD_RAMP_START = 0x5B0u;  // new line 9: the cloud ramp start (bank 3)
const uint BLS_CLOUD_RAMP_END = 0x5B4u;    // new line 9: the cloud ramp end (bank 3)
const uint BLS_CLOUD_STRENGTH = 0x52Cu;    // new line 10: the cloud strength (bank 3)
const uint BLS_SUN_SHADOW = 0x678u;        // new line 13: the sun shadow scale (bank 3)
const float BLS_SUN_F0 = 0.04;             // F2 item 3: the sun BRDF's F0
const float BLS_TAP_ONE = 0.0625;          // new line 5: 1/16
// The 16 (dx, dy) pairs of cb1[0x28..0xA4] in tap order (new line 5; F3).
const uint BLS_TAP_X[16] = uint[16](0x30u, 0x38u, 0x28u, 0x40u, 0x48u, 0x50u, 0x58u, 0x60u,
                                    0x68u, 0x70u, 0x78u, 0x80u, 0x88u, 0x90u, 0x98u, 0xA0u);
const uint BLS_TAP_Y[16] = uint[16](0x34u, 0x3Cu, 0x2Cu, 0x44u, 0x4Cu, 0x54u, 0x5Cu, 0x64u,
                                    0x6Cu, 0x74u, 0x7Cu, 0x84u, 0x8Cu, 0x94u, 0x9Cu, 0xA4u);
#endif

// A constant of a bank at its byte offset, as cbN[offset] in the game program (spec 1).
float b1f(uint off) { return uintBitsToFloat(b1.word[off >> 4][(off >> 2) & 3u]); }
float b3f(uint off) { return uintBitsToFloat(b3.word[off >> 4][(off >> 2) & 3u]); }
uint b3u(uint off) { return b3.word[off >> 4][(off >> 2) & 3u]; }
float b4f(uint off) { return uintBitsToFloat(b4.word[off >> 4][(off >> 2) & 3u]); }
uint b16u(uint off) { return b16.word[off >> 4][(off >> 2) & 3u]; }
#if BLS_LIT_SECOND
float b5f(uint off) { return uintBitsToFloat(b5.word[off >> 4][(off >> 2) & 3u]); }

// The cascade's 4x4 matrix: 16 floats at byte 64 * k of bank 5 (new line 3).
// SPEC-OPEN: the spec does not state the storage order; the four consecutive vec4 are used as the four columns.
mat4 cascade_matrix(uint k) {
    const uint base = 64u * k;
    return mat4(b5f(base + 0u), b5f(base + 4u), b5f(base + 8u), b5f(base + 12u),
                b5f(base + 16u), b5f(base + 20u), b5f(base + 24u), b5f(base + 28u),
                b5f(base + 32u), b5f(base + 36u), b5f(base + 40u), b5f(base + 44u),
                b5f(base + 48u), b5f(base + 52u), b5f(base + 56u), b5f(base + 60u));
}
#endif

// A colour of bank 3: the three channels at the byte offsets off, off+4 and off+8 (spec 15, 20, 21).
vec3 b3c(uint off) { return vec3(b3f(off), b3f(off + 4u), b3f(off + 8u)); }

// The specification's max and min are NaN-safe: one NaN argument returns the other (spec header).
float nmin(float a, float b) { return isnan(a) ? b : (isnan(b) ? a : min(a, b)); }
float nmax(float a, float b) { return isnan(a) ? b : (isnan(b) ? a : max(a, b)); }
vec3 nmax3(vec3 a, vec3 b) { return vec3(nmax(a.x, b.x), nmax(a.y, b.y), nmax(a.z, b.z)); }

// A lerp as the game's fused multiply-add, a + (b - a) * t (spec "Verification").
float lerp1(float a, float b, float t) { return fma(b - a, t, a); }
vec3 lerp3(vec3 a, vec3 b, float t) { return fma(b - a, vec3(t), a); }
vec4 lerp4(vec4 a, vec4 b, float t) { return fma(b - a, vec4(t), a); }

float sat(float x) { return clamp(x, 0.0, 1.0); }

// Unit B, the terrain shine. The host helpers bls_terrain_shine_clamp, bls_terrain_factor and bls_terrain_roughness in
// bls_math.h are the reference for the tests; these use the same formulas.
const float BLS_TERRAIN_ROUGH_MIN = 0.6;
const uint BLS_TERRAIN_MODEL_BYTE = 66u; // the material alpha byte of terrain (BLS_TERRAIN_MODEL_BYTE in bls_math.h)

// 1 when the pixel is terrain: the material alpha byte is 66 and all four 0x2E bytes are 0 (the clear value C).
bool bls_terrain(float alpha, vec4 metal) {
    const uint model = uint(clamp(alpha, 0.0, 1.0) * 255.0 + 0.5);
    const uvec4 record = uvec4(clamp(metal, 0.0, 1.0) * 255.0 + 0.5);
    return model == BLS_TERRAIN_MODEL_BYTE && all(equal(record, uvec4(0u)));
}

// The world-up normal gate of the grass card: the decoded normal's y minimum and the x/z absolute maximum.
const float BLS_GRASS_NORMAL_Y_MIN = 0.999;
const float BLS_GRASS_NORMAL_XZ_MAX = 0.02;

// 1 when the normal is world up: the tall grass card writes the constant normal (0,1,0) to the G-buffer.
// Contact shadows skip these pixels; ground flatter than about 1 degree also matches (accepted).
bool bls_grass_up(vec3 N) { return N.y > BLS_GRASS_NORMAL_Y_MIN && abs(N.x) < BLS_GRASS_NORMAL_XZ_MAX && abs(N.z) < BLS_GRASS_NORMAL_XZ_MAX; }

// The G-buffer normal decode, the same steps as spec 12-14 in main: the 12-bit split of r/g/b, the octahedral
// fold, the normalize. Shared with the contact march's occluder check.
vec3 bls_decode_normal(vec4 normal_tex) {
    float gscaled = normal_tex.g * 15.9375;
    float Nx = clamp((normal_tex.r * 4080.0 + floor(gscaled)) * b1f(0x00u) - 1.0, -1.0, 1.0);
    float Ny = clamp((fract(gscaled) * 4096.0 + normal_tex.b * 255.0) * b1f(0x00u) - 1.0, -1.0, 1.0);
    float Nz = 1.0 - abs(Nx) - abs(Ny);
    if (Nz < 0.0) {
        float fx = (1.0 - abs(Ny)) * (Nx < 0.0 ? -1.0 : 1.0);
        float fy = (1.0 - abs(Nx)) * (Ny < 0.0 ? -1.0 : 1.0);
        Nx = fx;
        Ny = fy;
    }
    return normalize(vec3(Nx, Ny, Nz));
}

// m = mix(1, shine, terrain): the shine on a terrain pixel, 1 on every other pixel.
float bls_terrain_factor(float shine, bool terrain) { return terrain ? shine : 1.0; }

// The roughness with the terrain floor: the floor when m is 0, r when m is 1, the mix between. m = 1 keeps r exactly.
float bls_terrain_roughness(float r, float m) {
    const float floor_ = max(r, BLS_TERRAIN_ROUGH_MIN);
    return floor_ * (1.0 - m) + r * m;
}

// Unit C, the sky ambient. The host helpers bls_luma, bls_tint and bls_hemi_weight in bls_math.h are the reference
// for the tests; these use the same formulas.
const float BLS_TINT_LUMA_MIN = 1e-4;

// The Rec. 709 luma of a colour.
float bls_luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// The hue of a colour: c / luma(c), or white when the luma is below BLS_TINT_LUMA_MIN or NaN (so the divisor is not zero).
vec3 bls_tint(vec3 c) {
    const float l = bls_luma(c);
    return !(l >= BLS_TINT_LUMA_MIN) ? vec3(1.0) : c / l;
}

// t = clamp(0.5 * up + 0.5, 0, 1): the sky weight of a surface whose normal faces up by this component.
float bls_hemi_weight(float up) { return clamp(0.5 * up + 0.5, 0.0, 1.0); }

// One axis of the G-buffer pixel: the guest pixel from the fragment over the reciprocal, clamped, then the scaled and
// rounded pixel or, with the own-position bit, the fragment's own pixel (spec 5).
int fetch_axis(float fragment, float reciprocal, float scale, bool scaled, bool own) {
    float guest = fragment * reciprocal;
    if (isnan(guest)) guest = 0.0;
    guest = clamp(trunc(guest), 0.0, 2147483647.0);
    float factor = scaled ? scale : 1.0;
    float pixel = own ? guest * factor + mod(fragment, factor) : (guest + 0.5) * factor;
    return int(floor(pixel));
}

// The pixel of a texture slot at a fragment position: its scaled and own-position bits in the push block give the
// mapping (spec 5, 9).
ivec2 fetch_pixel(uint slot, vec2 pos) {
    float reciprocal = render_scale.scale[0].x;
    float scale = render_scale.scale[0].z;
    bool scaled = ((pc.texel.x >> slot) & 1u) != 0u;
    bool own = ((pc.texel.z >> slot) & 1u) != 0u;
    return ivec2(fetch_axis(pos.x, reciprocal, scale, scaled, own),
                 fetch_axis(pos.y, reciprocal, scale, scaled, own));
}

// The pixel of a texture slot at this fragment.
ivec2 fetch_pixel(uint slot) { return fetch_pixel(slot, gl_FragCoord.xy); }

// Unit E, the contact shadows: a short depth-buffer ray march toward the sun. The host mirrors in bls_math.h use the
// same formulas. The constants are start values for the trial.
const int BLS_CONTACT_STEPS_MIN = 4;
const int BLS_CONTACT_STEPS_MAX = 64;
const int BLS_CONTACT_REFINE = 5;
const float BLS_CONTACT_LENGTH = 0.5;
const float BLS_CONTACT_THICKNESS = 0.1;
const float BLS_CONTACT_BIAS = 0.002;
const float BLS_CONTACT_FADE_START = 30.0;
const float BLS_CONTACT_FADE_END = 60.0;
// Below this sun factor the contact shadow can change the sun by 1 % at most, and the cascade value does not reach 0.
const float BLS_CONTACT_MIN_SUN = 0.01;

// True when the sun factor shadow is above BLS_CONTACT_MIN_SUN (a NaN gives false), so the march can run.
bool bls_contact_lit(float shadow) { return shadow > BLS_CONTACT_MIN_SUN; }

// The step count from the screen length of the ray in fragment pixels: ceil(pixels) held to
// BLS_CONTACT_STEPS_MIN..BLS_CONTACT_STEPS_MAX; a value not > 0, a NaN or an infinite value gives the minimum.
int bls_contact_steps(float pixels) {
    if (!(pixels > 0.0) || isinf(pixels)) return BLS_CONTACT_STEPS_MIN;
    const float steps = ceil(pixels);
    if (steps < float(BLS_CONTACT_STEPS_MIN)) return BLS_CONTACT_STEPS_MIN;
    if (steps > float(BLS_CONTACT_STEPS_MAX)) return BLS_CONTACT_STEPS_MAX;
    return int(steps);
}

// Distance fade of the contact shadows: 1 up to the start, 0 from the end, linear between.
float bls_contact_fade(float view_depth) {
    if (!(view_depth > BLS_CONTACT_FADE_START)) return 1.0;
    if (view_depth >= BLS_CONTACT_FADE_END) return 0.0;
    return (BLS_CONTACT_FADE_END - view_depth) / (BLS_CONTACT_FADE_END - BLS_CONTACT_FADE_START);
}

// View depth of a stored depth at NDC: 1 / (row 0xCC..0xFC of bank 4), or 0 when the divisor is not > 0.
float bls_contact_scene_depth(vec2 ndc, float d) {
    const float denom = b4f(0xCCu) * ndc.x + b4f(0xDCu) * ndc.y + b4f(0xECu) * d + b4f(0xFCu);
    return denom > 0.0 ? 1.0 / denom : 0.0;
}

// The weight of a surface depth scene_w for a ray depth ray_w, 0..1: 0 when the scene depth is not > 0 or delta =
// ray_w - scene_w is not > BLS_CONTACT_BIAS * ray_w; 1 up to half BLS_CONTACT_THICKNESS; then linear to 0 at
// BLS_CONTACT_THICKNESS.
float bls_contact_weight(float ray_w, float scene_w) {
    if (!(scene_w > 0.0)) return 0.0;
    const float delta = ray_w - scene_w;
    if (!(delta > BLS_CONTACT_BIAS * ray_w)) return 0.0;
    const float half_thickness = 0.5 * BLS_CONTACT_THICKNESS;
    if (delta <= half_thickness) return 1.0;
    if (delta >= BLS_CONTACT_THICKNESS) return 0.0;
    return (BLS_CONTACT_THICKNESS - delta) / (BLS_CONTACT_THICKNESS - half_thickness);
}

// The contact shadow amount of a weight at t: weight * (1 - t * t).
float bls_contact_amount(float weight, float t) { return weight * (1.0 - t * t); }

// Visibility: 1 - strength * fade * amount, and 1 when the strength or the amount is not > 0.
float bls_contact_visibility(float strength, float fade, float amount) {
    if (!(strength > 0.0) || !(amount > 0.0)) return 1.0;
    return 1.0 - strength * fade * amount;
}

// Step parameter t = (i + 1) / steps, so the last sample is t = 1.
float bls_contact_step(int i, int steps) { return (float(i) + 1.0) / float(steps); }

// Project a world point with bank 4's row-vector view-projection: clip.x is x*[0x00] + y*[0x10] +
// z*[0x20] + [0x30], and the same for y, z and w from 0x04, 0x08 and 0x0C.
vec4 bls_contact_project(vec3 p) {
    return vec4(
        p.x * b4f(0x00u) + p.y * b4f(0x10u) + p.z * b4f(0x20u) + b4f(0x30u),
        p.x * b4f(0x04u) + p.y * b4f(0x14u) + p.z * b4f(0x24u) + b4f(0x34u),
        p.x * b4f(0x08u) + p.y * b4f(0x18u) + p.z * b4f(0x28u) + b4f(0x38u),
        p.x * b4f(0x0Cu) + p.y * b4f(0x1Cu) + p.z * b4f(0x2Cu) + b4f(0x3Cu));
}

// 1 when the occluder at the marched screen position is a grass card: its G-buffer normal decodes to world up.
// Grass does not cast the contact shadows; the march skips these occluders.
bool bls_contact_occluder_grass(vec2 frag) {
#if BLS_LIT_SECOND
    const uint normal_slot = 1u; // u_normal is slot 1 in the second program (u_depth is slot 0)
#else
    const uint normal_slot = 0u; // u_normal is slot 0 in the first program (u_depth is slot 1)
#endif
    const ivec2 at = fetch_pixel(normal_slot, floor(frag) + 0.5);
    if (any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, textureSize(u_normal, 0)))) return false;
    return bls_grass_up(bls_decode_normal(texelFetch(u_normal, at, 0)));
}

// One sample of the march at t: x is the weight, y is 1 when the sample is out of the screen or the depth image.
vec2 bls_contact_sample(uint slot, vec3 start, vec3 end, vec2 ndc_pixel, vec2 ndc_grad, ivec2 depth_size, float t) {
    const vec3 p = mix(start, end, t);
    const vec4 clip = bls_contact_project(p);
    if (!(clip.w > 0.0)) return vec2(0.0, 0.0);
    const vec2 ndc_step = clip.xy / clip.w;
    if (any(lessThan(ndc_step, vec2(-1.0))) || any(greaterThan(ndc_step, vec2(1.0)))) return vec2(0.0, 1.0);
    const vec2 frag = gl_FragCoord.xy + (ndc_step - ndc_pixel) / ndc_grad;
    const ivec2 at = fetch_pixel(slot, floor(frag) + 0.5);
    if (any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, depth_size))) return vec2(0.0, 1.0);
    const float d = texelFetch(u_depth, at, 0).r;
    const float scene_w = bls_contact_scene_depth(ndc_step, d);
    const float weight = bls_contact_weight(clip.w, scene_w);
    if (weight > 0.0 && bls_contact_occluder_grass(frag)) return vec2(0.0, 0.0);
    return vec2(weight, 0.0);
}

// Fast sample using pre-projected clip endpoints and hoisted invariants (BLS_FAST_FLAGS bit 0).
vec2 bls_contact_sample_fast(uint slot, vec4 clip_start, vec4 clip_end, vec2 ndc_pixel, vec2 inv_ndc_grad,
                             ivec2 depth_size, vec4 depth_proj, bool fast_px, float t) {
    const vec4 clip = mix(clip_start, clip_end, t);
    if (!(clip.w > 0.0)) return vec2(0.0, 0.0);
    const vec2 ndc_step = clip.xy / clip.w;
    if (any(lessThan(ndc_step, vec2(-1.0))) || any(greaterThan(ndc_step, vec2(1.0)))) return vec2(0.0, 1.0);
    const vec2 frag = gl_FragCoord.xy + (ndc_step - ndc_pixel) * inv_ndc_grad;
    const ivec2 at = (fast_px && all(greaterThanEqual(frag, vec2(0.0))) && all(lessThan(frag, vec2(depth_size))))
                         ? ivec2(floor(frag))
                         : fetch_pixel(slot, floor(frag) + 0.5);
    if (any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, depth_size))) return vec2(0.0, 1.0);
    const float d = texelFetch(u_depth, at, 0).r;
    const float denom = dot(depth_proj, vec4(ndc_step, d, 1.0));
    const float scene_w = denom > 0.0 ? 1.0 / denom : 0.0;
    const float weight = bls_contact_weight(clip.w, scene_w);
    if (weight > 0.0 && bls_contact_occluder_grass(frag)) return vec2(0.0, 0.0);
    return vec2(weight, 0.0);
}

// The contact visibility in 0..1: a short depth-buffer march from world toward the sun; 1 when the strength is 0,
// the sun is below the horizon, the surface faces away, the depth or gradient is not valid, or the fade is at its end.
float bls_contact(uint slot, vec3 world, vec3 N, vec3 L, vec2 ndc_pixel, vec2 ndc_grad, float strength, float w_pixel) {
    if (!(strength > 0.0) || !(L.y > 0.0) || !(dot(N, L) > 0.0)) return 1.0;
    if (!(abs(ndc_grad.x) > 0.0) || !(abs(ndc_grad.y) > 0.0)) return 1.0;
    float w;
    if ((BLS_FAST_FLAGS & 1u) != 0u) {
        w = w_pixel;
    } else {
        const float d_pixel = texelFetch(u_depth, fetch_pixel(slot), 0).r;
        w = b4f(0xCCu) * ndc_pixel.x + b4f(0xDCu) * ndc_pixel.y + b4f(0xECu) * d_pixel + b4f(0xFCu);
    }
    if (!(w > 0.0)) return 1.0;
    const float view_depth = 1.0 / w;
    if (!(view_depth < BLS_CONTACT_FADE_END)) return 1.0;
    const vec3 start = world + N * (BLS_CONTACT_BIAS * view_depth);
    const vec3 end = start + L * BLS_CONTACT_LENGTH;
    const float fade = bls_contact_fade(view_depth);
    const ivec2 depth_size = textureSize(u_depth, 0);
    int steps = BLS_CONTACT_STEPS_MAX;
    const vec4 clip_end = bls_contact_project(end);
    vec4 clip_start = vec4(0.0);
    if ((BLS_FAST_FLAGS & 1u) != 0u) {
        clip_start = bls_contact_project(start);
        if (clip_end.w > 0.0) {
            const vec2 ndc_start = clip_start.xy / clip_start.w;
            const vec2 ndc_end = clip_end.xy / clip_end.w;
            float ray_px = length((ndc_end - ndc_start) / ndc_grad);
            if ((BLS_FAST_FLAGS & 2u) != 0u) ray_px *= render_scale.scale[0].x;
            steps = bls_contact_steps(ray_px);
        }
    } else if (clip_end.w > 0.0) {
        clip_start = bls_contact_project(start);
        const vec2 ndc_start = clip_start.xy / clip_start.w;
        const vec2 ndc_end = clip_end.xy / clip_end.w;
        float ray_px = length((ndc_end - ndc_start) / ndc_grad);
        if ((BLS_FAST_FLAGS & 2u) != 0u) ray_px *= render_scale.scale[0].x;
        steps = bls_contact_steps(ray_px);
    }
    const vec2 inv_ndc_grad = ((BLS_FAST_FLAGS & 1u) != 0u) ? (vec2(1.0) / ndc_grad) : vec2(0.0);
    const vec4 depth_proj = ((BLS_FAST_FLAGS & 1u) != 0u)
                                ? vec4(b4f(0xCCu), b4f(0xDCu), b4f(0xECu), b4f(0xFCu))
                                : vec4(0.0);
    const float sc = render_scale.scale[0].z;
    const bool fast_px = ((BLS_FAST_FLAGS & 1u) != 0u) && (((pc.texel.x >> slot) & 1u) != 0u) &&
                         (((pc.texel.z >> slot) & 1u) != 0u) && sc > 0.0 && floor(sc) == sc;
    float best = 0.0;
    float entry_t = 0.0;
    float previous_t = 0.0;
    float previous_weight = 0.0;
    for (int i = 0; i < steps; ++i) {
        const float t = bls_contact_step(i, steps);
        const vec2 sampled = ((BLS_FAST_FLAGS & 1u) != 0u)
                                 ? bls_contact_sample_fast(slot, clip_start, clip_end, ndc_pixel, inv_ndc_grad,
                                                           depth_size, depth_proj, fast_px, t)
                                 : bls_contact_sample(slot, start, end, ndc_pixel, ndc_grad, depth_size, t);
        if (sampled.y > 0.0) break;
        const float weight = sampled.x;
        if (weight > 0.0 && !(previous_weight > 0.0)) {
            float lower_t = previous_t;
            float upper_t = t;
            for (int r = 0; r < BLS_CONTACT_REFINE; ++r) {
                const float middle_t = 0.5 * (lower_t + upper_t);
                const float middle_weight =
                    ((BLS_FAST_FLAGS & 1u) != 0u)
                        ? bls_contact_sample_fast(slot, clip_start, clip_end, ndc_pixel, inv_ndc_grad, depth_size,
                                                  depth_proj, fast_px, middle_t).x
                        : bls_contact_sample(slot, start, end, ndc_pixel, ndc_grad, depth_size, middle_t).x;
                if (middle_weight > 0.0) upper_t = middle_t;
                else lower_t = middle_t;
            }
            entry_t = upper_t;
        }
        if (weight > 0.0) best = max(best, bls_contact_amount(weight, entry_t));
        if (weight >= 1.0) break;
        previous_t = t;
        previous_weight = weight;
    }
    return bls_contact_visibility(strength, fade, best);
}

// Debug view, the shadow that the game has without the contact shadows: clamp(1 - shadow_f, 0, 1).
float bls_contact_game(float shadow_f) { return clamp(1.0 - shadow_f, 0.0, 1.0); }

// Debug view, the shadow that the contact shadows add: clamp(shadow_f - shadow_direct, 0, 1).
float bls_contact_added(float shadow_f, float shadow_direct) {
    return clamp(shadow_f - shadow_direct, 0.0, 1.0);
}

// Contact shadows debug view: base * 0.25 with blue for the shadow that the game already has, and red for the shadow
// that the contact shadows add.
vec3 bls_contact_debug(vec3 base, float shadow_f, float shadow_direct) {
    const float game = bls_contact_game(shadow_f);
    const float added = bls_contact_added(shadow_f, shadow_direct);
    return mix(base * 0.25 + vec3(0.0, 0.0, 0.5 * game), vec3(1.0, 0.0, 0.0), added);
}

// The foliage light ids, weights and back-light terms folded into the lit variants: the shape and ids of
// foliage_math.h and foliage_apply.frag. The host helper bls_foliage_back in bls_math.h is the reference for tests.
const float BLS_FOLIAGE_DISTORTION = 0.2;
const float BLS_FOLIAGE_POWER = 6.0;
const float BLS_FOLIAGE_TRANSMISSION = 0.5;
const float BLS_FOLIAGE_LEAF_WEIGHT = 1.0;
const float BLS_FOLIAGE_GRASS_WEIGHT = 0.7;
const float BLS_FOLIAGE_EPSILON = 1e-9;
const float BLS_FOLIAGE_DEBUG_SCALE = 4.0;
const uint BLS_FOLIAGE_ID_BITS = 63u;
const uint BLS_FOLIAGE_ID_LEAF_A = 13u;
const uint BLS_FOLIAGE_ID_LEAF_B = 17u;
const uint BLS_FOLIAGE_ID_LEAF_C = 18u;
const uint BLS_FOLIAGE_ID_GRASS_A = 15u;
const uint BLS_FOLIAGE_ID_GRASS_B = 19u;

bool bls_foliage_is_leaf(uint mat_id) {
    return mat_id == BLS_FOLIAGE_ID_LEAF_A || mat_id == BLS_FOLIAGE_ID_LEAF_B || mat_id == BLS_FOLIAGE_ID_LEAF_C;
}

bool bls_foliage_is_grass(uint mat_id) {
    return mat_id == BLS_FOLIAGE_ID_GRASS_A || mat_id == BLS_FOLIAGE_ID_GRASS_B;
}

void main() {
    // spec 4: the screen UV, from the fragment's NDC and the bank-3 scale.
    float ndcx = v_attr0.x / v_attr0.w;
    float ndcy = v_attr0.y / v_attr0.w;
    const vec2 ndc_grad = vec2(dFdx(ndcx), dFdy(ndcy));
    vec2 u = vec2((ndcx * 0.5 + 0.5) * b3f(0x628u), (ndcy * (-0.5) + 0.5) * b3f(0x62Cu));

#if BLS_LIT_SECOND
    // explorer-8 Inputs: depth is slot 0, normal slot 1, material slot 7, and 0x2E's record in slot 11.
    float depth = texelFetch(u_depth, fetch_pixel(0u), 0).r;
    vec4 normal_tex = texelFetch(u_normal, fetch_pixel(1u), 0);
    vec4 material_tex = texelFetch(u_material, fetch_pixel(7u), 0);
    vec4 metal_tex = texelFetch(u_metal, fetch_pixel(11u), 0);
#else
    // spec 6-9: the G-buffer and volume reads, each at its pixel or screen UV.
    vec4 normal_tex = texelFetch(u_normal, fetch_pixel(0u), 0);
    float depth = texelFetch(u_depth, fetch_pixel(1u), 0).r;
    vec4 material_tex = texelFetch(u_material, fetch_pixel(4u), 0);
    vec4 metal_tex = texelFetch(u_metal, fetch_pixel(5u), 0);
#endif

    // spec 1-3: the material fields and the shading model.
    uint id = uint(trunc(material_tex.a * 255.0 + 0.5));
    vec3 base = material_tex.rgb;
#if BLS_LIT_SECOND
    // explorer-8 Differs 1 and 5: no metal or occlusion, a = base, and no 0x49C model override.
    float r_raw = normal_tex.a;
    float r = r_raw;
    vec3 a = base;
    vec3 F0 = vec3(b1f(BLS_ENV_F0)); // F2 item 2: the environment F0, one constant word
    uint li = (id >> 2) & 7u;
    uint bit0 = id & 1u;
#else
    float metal = metal_tex.g;
    float occ_raw = metal_tex.r;
    float r_raw = normal_tex.a;
    uint bit5 = (id >> 5) & 1u;
    float r = bit5 != 0u ? 0.5 * r_raw + 0.5 : r_raw;
    vec3 a = base * (1.0 - metal);
    vec3 F0 = lerp3(vec3(b1f(0x04u)), base, metal);
    vec3 F0b5 = lerp3(vec3(1.0), base, metal);
    uint li = (id >> 2) & 7u;
    uint model = b3u(0x49Cu) > 0u ? b3u(0x49Cu) : ((id >> 6) & 3u);
    uint bit0 = id & 1u;
    uint bit1 = (id >> 1) & 1u;
#endif

    // Unit B: on a terrain pixel the shine scales the reflection and the sun lobe, and raises the roughness floor.
    const bool terrain = bls_terrain(material_tex.a, metal_tex);
    const float m = bls_terrain_factor(render_scale.scale[1].x, terrain);
    r = bls_terrain_roughness(r, m);

    // spec 10-11: the world position, the to-camera vector, and W.
    float w = b4f(0xCCu) * ndcx + b4f(0xDCu) * ndcy + b4f(0xECu) * depth + b4f(0xFCu);
    vec3 world = vec3(
        (b4f(0xC0u) * ndcx + b4f(0xD0u) * ndcy + b4f(0xE0u) * depth + b4f(0xF0u)) / w,
        (b4f(0xC4u) * ndcx + b4f(0xD4u) * ndcy + b4f(0xE4u) * depth + b4f(0xF4u)) / w,
        (b4f(0xC8u) * ndcx + b4f(0xD8u) * ndcy + b4f(0xE8u) * depth + b4f(0xF8u)) / w);
    vec3 cam_pos = vec3(b4f(0x130u), b4f(0x134u), b4f(0x138u));
    vec3 V = cam_pos - world;
    float Vlen = sqrt(dot(V, V));
    vec3 Vv = V / Vlen;
    float W = dot(V, vec3(b4f(0x120u), b4f(0x124u), b4f(0x128u)));

    // spec 12-14: the octahedral normal, the sun and half vectors, and the clamped dot products.
    vec3 N = bls_decode_normal(normal_tex);
    vec3 L = -normalize(vec3(b3f(0x490u), b3f(0x494u), b3f(0x498u)));
    vec3 H = normalize(Vv + L);
#if BLS_LIT_SECOND
    float nv = sat(nmax(dot(N, Vv), b1f(0x10u)));
#else
    float nv = sat(nmax(dot(N, Vv), b1f(0x08u)));
#endif
    float nh = clamp(dot(N, H), 0.0, 1.0);
    float NdotL = dot(N, L);
    float nl = clamp(NdotL, 0.0, 1.0);
    float lh = clamp(dot(L, H), 0.0, 1.0);

    // spec 15-17: the ambient and reflection terms, the environment BRDF and the reflection cube LOD.
    float cubeNden = nmax(nmax(abs(N.x), abs(N.y)), abs(N.z));
    vec3 cube_dir_n = vec3(N.x, N.y, -N.z) / cubeNden;
    vec3 diffuse_cube = textureLod(u_diffuse, cube_dir_n, 0.0).rgb;
    vec4 diffuse_vol = texture(u_diffuse_vol, u);
    vec3 amb = a * lerp3(diffuse_cube * b3c(0x960u) / PI,
                         diffuse_vol.rgb / (diffuse_vol.a + 1e-5), nmin(diffuse_vol.a, 1.0));
    // Unit C, the sky ambient: the hue of the sky on an up-facing surface and of the ground on a down-facing one. Only
    // the hue changes; s = 0 keeps the term exactly (mix(vec3(1), hemi, 0) is vec3(1)).
    if ((BLS_FAST_FLAGS & 1u) == 0u || render_scale.scale[1].y > 0.0) {
        const vec3 sky_amb_tint = bls_tint(b3c(0x590u));
        const vec3 ground_amb_tint = bls_tint(textureLod(u_diffuse, vec3(0.0, -1.0, 0.0), 0.0).rgb);
        const vec3 hemi = lerp3(ground_amb_tint, sky_amb_tint, bls_hemi_weight(N.y));
        amb = amb * lerp3(vec3(1.0), hemi, render_scale.scale[1].y);
    }
    float one_minus_r = 1.0 - r;
    float tbrdf = nmin(one_minus_r * one_minus_r, exp2(-9.28 * nv));
#if BLS_LIT_SECOND
    // F2 item 2: the second program's environment BRDF constant offsets.
    float cbrdf = r * b1f(BLS_BRDF_C) + 0.0425;
    float gbrdf = (1.0 - r) * tbrdf + cbrdf;
    float Abrdf = gbrdf * b1f(BLS_BRDF_A0) + r * b1f(BLS_BRDF_A1) + 1.04;
    float Bbrdf = gbrdf * b1f(BLS_BRDF_B0) + r * b1f(BLS_BRDF_B1) - 0.04;
#else
    float cbrdf = b1f(0x0Cu) * r + 0.0425;
    float gbrdf = (1.0 - r) * tbrdf + cbrdf;
    float Abrdf = b1f(0x1Cu) * gbrdf + b1f(0x10u) * r + 1.04;
    float Bbrdf = b1f(0x18u) * gbrdf + b1f(0x14u) * r - 0.04;
#endif
    vec3 spec = F0 * Abrdf + Bbrdf;
    vec3 R = reflect(-Vv, N);
    float cubeRden = nmax(nmax(abs(R.x), abs(R.y)), abs(R.z));
    vec3 cube_dir_r = vec3(R.x, R.y, -R.z) / cubeRden;
    bool scaled2 = ((pc.texel.x >> 2u) & 1u) != 0u;
    float cube_width = float(textureSize(u_size, 0).x);
    float cube_lod = log2(float(uint(cube_width * (scaled2 ? render_scale.scale[0].x : 1.0) + 0.5))) * r;
    vec3 refl_cube = textureLod(u_reflection, cube_dir_r, cube_lod).rgb;
    vec4 spec_vol = texture(u_specular_vol, u);
    vec3 refl = lerp3(spec * refl_cube * b3c(0x970u), spec_vol.rgb / (spec_vol.a + 1e-5),
                      nmin(spec_vol.a, 1.0));

#if BLS_LIT_SECOND
    // explorer-8 new lines 1-13: the second program's own cascade shadow and cloud shadow; no occlusion, fade, emissive
    // or sun mask. The mask of the first program's diffuse light-2 scale is its cascadeCloud here (Differs 4).
    float ratio = Vlen / b3f(BLS_RATIO_SCALE);
    int cascade_k = int(ratio > b3f(BLS_CASCADE_T0)) + int(ratio > b3f(BLS_CASCADE_T1)) +
                     int(ratio > b3f(BLS_CASCADE_T2));
    cascade_k = min(cascade_k, int(b3f(BLS_CASCADE_COUNT)) - 1);
    vec4 cascade = cascade_matrix(uint(cascade_k)) * vec4(world, 1.0);
    vec2 cascade_uv = vec2(0.5 * cascade.x / cascade.w + 0.5, 1.0 - (0.5 * cascade.y / cascade.w + 0.5));
    float inv_w = 1.0 / cascade.w;
    float recv = fma(sqrt(max(1.0 / (NdotL * NdotL + b1f(BLS_RECV_ROUGH)) - 1.0, 0.0)) *
                     b3f(BLS_RECV_SLOPE), inv_w, cascade.z * inv_w);
    recv = max(recv, 0.0);
    // Slot 3's TXQ returns guest dimensions, rounded as in scaled_coords, for both tap paths.
    precise vec2 cascade_size = vec2(textureSize(u_cascade, 0).xy);
    if ((pc.texel.x & (1u << 3u)) != 0u)
        cascade_size = floor(cascade_size * render_scale.scale[0].x + 0.5);
    float tap_lit = 0.0;
    const vec2 tap_scale =
        ((BLS_FAST_FLAGS & 1u) != 0u) ? (vec2(b3f(BLS_CASCADE_TAP_SCALE)) / cascade_size) : vec2(0.0);
    for (int t = 0; t < 16; ++t) {
        vec2 tap_uv = ((BLS_FAST_FLAGS & 1u) != 0u)
                          ? (cascade_uv + vec2(b1f(BLS_TAP_X[t]), b1f(BLS_TAP_Y[t])) * tap_scale)
                          : (cascade_uv +
                             vec2(b1f(BLS_TAP_X[t]), b1f(BLS_TAP_Y[t])) * b3f(BLS_CASCADE_TAP_SCALE) / cascade_size);
        float tap = texture(u_cascade, vec3(tap_uv, float(cascade_k)), float(cascade_k)).r;
        tap_lit += recv >= tap ? 1.0 : 0.0;
    }
    float cascade_fade = exp2(log2(abs(nmin(ratio, 2.0 * length(cascade_uv - vec2(0.5))))) *
                              b3f(BLS_CASCADE_FADE));
    float cascade_vis = sat(fma(tap_lit, BLS_TAP_ONE, cascade_fade));
    vec2 cloud_uv = vec2(world.x * b3f(BLS_CLOUD_U) + b3f(BLS_CLOUD_OFF_U),
                         world.z * b3f(BLS_CLOUD_V) + b3f(BLS_CLOUD_OFF_V));
    float cloud = texture(u_cloud, cloud_uv).r;
    float cloud_ramp = sat((Vlen - b3f(BLS_CLOUD_RAMP_START)) /
                           nmax(b3f(BLS_CLOUD_RAMP_END) - b3f(BLS_CLOUD_RAMP_START), b1f(0x20u)));
    float cloud_strength = b3f(BLS_CLOUD_STRENGTH) * (1.0 - cloud_ramp);
    float cascade_cloud = cascade_vis * (1.0 + cloud_strength * (cloud - 1.0));

    vec3 env = (amb + refl * m) * ao_indirect() * b3f(0x95Cu) * b3c(0x950u) * b3f(0x3E0u);
    vec3 sun = PI * b3c(0x240u + 16u * li);
    float nlr = sat((NdotL - b3f(0x1C8u + 16u * li)) /
                    nmax(b3f(0x1CCu + 16u * li) - b3f(0x1C8u + 16u * li), b1f(0x20u)));
    float shadow_f = 1.0 + b3f(BLS_SUN_SHADOW) * (nlr * cascade_cloud - 1.0);
    float contact = 1.0;
    if (render_scale.scale[1].z > 0.0 && L.y > 0.0 && NdotL > 0.0 && bls_contact_lit(nlr * cascade_cloud) && !bls_grass_up(N))
        contact = bls_contact(0u, world, N, L, vec2(ndcx, ndcy), ndc_grad, render_scale.scale[1].z, w);
    float shadow_direct = 1.0 + b3f(BLS_SUN_SHADOW) * (nlr * cascade_cloud * contact - 1.0);
#else
    // spec 18-19: the occlusion and the fade.
    float occ_tex = texture(u_occlusion, u).r;
    float occ = b3f(0x708u) > 0.0 ? nmin(1.0 - occ_raw, occ_tex) : (1.0 - occ_raw);
    float fade = model == 1u ? 1.0
                             : sat((W - b3f(0xB8u)) / nmax(b3f(0xBCu) - b3f(0xB8u), b1f(0x20u)));
    float occ_mix = model != 1u ? 1.0 + fade * (occ - 1.0) : occ;

    // spec 20-23: the environment, emissive, sun colour, sun mask, ramp and shadow factor.
    vec3 env = (amb + refl * m) * ao_indirect() * b3f(0x95Cu) * b3c(0x950u) * occ * b3f(0x3E0u);
    vec3 emi = texelFetch(u_emissive, fetch_pixel(11u), 0).rgb;
    vec3 sun = PI * b3c(0x240u + 16u * li);
    float mask = 1.0;
    if (bit1 != 0u) mask = texelFetch(u_shadow, fetch_pixel(10u), 0).r;
    float nlr = sat((NdotL - b3f(0x1C8u + 16u * li)) /
                    nmax(b3f(0x1CCu + 16u * li) - b3f(0x1C8u + 16u * li), b1f(0x20u)));
    float shadow_f = 1.0 + fade * b3f(0x678u) * (nlr * mask - 1.0);
    float contact = 1.0;
    if (render_scale.scale[1].z > 0.0 && L.y > 0.0 && NdotL > 0.0 && bit1 != 0u && bls_contact_lit(nlr * mask) && !bls_grass_up(N))
        contact = bls_contact(1u, world, N, L, vec2(ndcx, ndcy), ndc_grad, render_scale.scale[1].z, w);
    float shadow_direct = 1.0 + fade * b3f(0x678u) * (nlr * mask * contact - 1.0);
#endif

    // spec 24-25: the specular lobe; the second program always uses GGX (explorer-8 Differs 4).
    float R2 = nmax(r * r, b1f(0x24u));
    float R4 = R2 * R2;
    vec3 lobe;
#if BLS_LIT_SECOND
    {
        float G = b1f(0xA8u) + nh * nh * (R4 - 1.0);
        float D1 = nv * sqrt(nl * nl * (1.0 - R4) + R4) + nl * sqrt(nv * nv * (1.0 - R4) + R4);
        // F2 item 3: the sun BRDF's F0 is the constant 0.04.
        vec3 F = fma(vec3(pow(1.0 - lh, 5.0)), vec3(b1f(0xACu)), vec3(BLS_SUN_F0));
        lobe = nl * F * R4 / (G * G * D1) * (0.5 / PI);
    }
#else
    if (bit5 == 0u) {
        float G = b1f(0x28u) + nh * nh * (R4 - 1.0);
        float D1 = nv * sqrt(nl * nl * (1.0 - R4) + R4) + nl * sqrt(nv * nv * (1.0 - R4) + R4);
        vec3 F = F0 + (vec3(1.0) - F0) * pow(1.0 - lh, 5.0);
        lobe = nl * F * R4 / (G * G * D1) * (0.5 / PI);
    } else {
        float d = nmax(1.0 - nh * nh, 1.0 / 128.0);
        vec3 F = F0b5 + (vec3(1.0) - F0b5) * pow(1.0 - lh, 5.0);
        lobe = nl * F * (4.0 * exp(-nh * nh / (d * R4)) + d * d) /
               (d * d * (4.0 * R4 + 1.0) * (nv + nl - nv * nl)) * 0.0795774683;
    }
#endif

    // spec 26-29: the diffuse term; the second program has no light-2 scale and no model 2 branch.
#if BLS_LIT_SECOND
    float luma = 0.299 * a.r + b1f(0xB0u) * a.g + b1f(0xB4u) * a.b;
    vec3 light2 = b3c(0x2C0u + 16u * li);
    vec3 diffuse = lerp3(a, luma * light2, b3f(0x2CCu + 16u * li));
#else
    float light2_scale = model == 1u ? mask
                                     : lerp1(b3f(0x24Cu + 16u * li), 1.0, nmin(nlr + mask, 1.0));
    vec3 diffuse;
    if (model != 2u) {
        float luma = 0.299 * a.r + b1f(0x2Cu) * a.g + b1f(0x30u) * a.b;
        vec3 light2 = b3c(0x2C0u + 16u * li);
        vec3 local_light = model == 1u ? light2 : light2_scale * light2;
        diffuse = lerp3(a, luma * local_light, b3f(0x2CCu + 16u * li));
    } else {
        vec3 Lc = lerp3(b3c(0x240u + 16u * li), light2_scale * b3c(0x2C0u + 16u * li), b3f(0x2CCu + 16u * li));
        float MAXL = nmax(nmax(Lc.r, Lc.g), Lc.b);
        float DEN = nmax(MAXL, b1f(0x24u));
        float MAXA = nmax(nmax(a.r, a.g), a.b);
        float MINA = nmin(nmin(a.r, a.g), a.b);
        float P = MAXA * MAXL;
        float Q = MINA * MAXL;
        float DEN2 = nmax(P - Q, b1f(0x24u));
        float m2 = nmin(MAXA - MINA, P) / DEN2;
        vec3 relu = nmax3(vec3(0.0), Lc * (1.0 - 1.0 / DEN));
        diffuse = relu + (Lc / DEN) * (P - m2 * (P - a * MAXL));
    }
#endif

    // spec 30-31: the direct light and the first-path sum.
#if BLS_LIT_SECOND
    // new line 14: shadowF enters as the fused Fma(shadowF, lit - D, D) with the direct light lit.
    vec3 direct_lit = sun * (lobe * m + b1f(BLS_VOLUME) * a);
    vec3 direct = fma(vec3(shadow_direct), direct_lit - diffuse, diffuse);
#else
    vec3 direct = shadow_direct * occ_mix * sun * (lobe * m + b1f(0x34u) * a) +
                  (1.0 - shadow_direct * occ_mix) * diffuse;
#endif
    vec3 vol3a = texture(u_unknown, u).rgb;
#if BLS_LIT_SECOND
    vec3 S0 = env + direct;
    S0 = fma(base * vol3a, vec3(b1f(BLS_VOLUME)), S0);
#else
    vec3 S0 = emi + env + direct;
    S0 = fma(a * vol3a * occ_mix, vec3(b1f(0x34u)), S0);
#endif

    // spec 32-35: the per-material record of bank 16 and the local-light mix.
    uint qa = uint(trunc(metal_tex.a * 255.0 + 0.5));
    uint qb = uint(trunc(metal_tex.b * 255.0 + 0.5));
    uint bi = 16u * ((qb << 8) + qa);
#if BLS_LIT_SECOND
    // explorer-8: bank 16 is read only for the cookie (w4); E, loc and sigma are always the bank-3 path.
    uint w4 = b16u(bi + 4u);
    float E = b3f(0x1C0u + 16u * li);
    vec3 loc = vec3(
        lerp1(b3f(0x140u + 16u * li), b3f(0xC0u + 16u * li), shadow_f),
        lerp1(b3f(0x144u + 16u * li), b3f(0xC4u + 16u * li), shadow_f),
        lerp1(b3f(0x148u + 16u * li), b3f(0xC8u + 16u * li), shadow_f));
    float sigma = lerp1(b3f(0x14Cu + 16u * li), b3f(0xCCu + 16u * li), shadow_f);
#else
    uint w0 = b16u(bi);
    uint w4 = b16u(bi + 4u);
    uint w8 = b16u(bi + 8u);
    uint w12 = b16u(bi + 12u);
    uint hi16 = w8 >> 16;
    float E;
    vec3 loc;
    float sigma;
    if (hi16 > 0u) {
        E = float(hi16) * (10.0 / 65535.0);
        loc = float(w8 & 0xFFu) *
              vec3(float((w12 >> 24) & 0xFFu), float((w12 >> 16) & 0xFFu), float((w12 >> 8) & 0xFFu)) / 255.0;
        sigma = float(w12 & 0xFFu) / 255.0;
    } else {
        E = b3f(0x1C0u + 16u * li);
        loc = vec3(
            lerp1(b3f(0x140u + 16u * li), b3f(0xC0u + 16u * li), shadow_f),
            lerp1(b3f(0x144u + 16u * li), b3f(0xC4u + 16u * li), shadow_f),
            lerp1(b3f(0x148u + 16u * li), b3f(0xC8u + 16u * li), shadow_f));
        sigma = lerp1(b3f(0x14Cu + 16u * li), b3f(0xCCu + 16u * li), shadow_f);
    }
#endif
    float wloc = pow(1.0 - nv, E) * (1.0 + b3f(0x1C4u + 16u * li) * (0.5 * N.y + 0.5 - 1.0)) * sigma;
    vec3 lit = lerp3(S0, loc, wloc);
#if BLS_LIT_SECOND
    // explorer-8 Differs 2: the second program reads no per-light rim record and no tint mix.
    vec3 mixed = lit;
#else
    uint n = (w8 >> 8) & 0xFFu;
    if (n != 0u) {
        float rim_w = b3f(0x68Cu + 16u * (n - 1u)) * pow(1.0 - nv, b3f(0x67Cu));
        lit = lerp3(lit, b3c(0x680u + 16u * (n - 1u)), rim_w);
    }
    float w2 = float(w0 & 0xFFu) / 255.0;
    vec3 tint = vec3(float((w0 >> 24) & 0xFFu), float((w0 >> 16) & 0xFFu), float((w0 >> 8) & 0xFFu)) *
                b1f(0x38u);
    vec3 mixed = lerp3(lit, tint, w2);
#endif
    float fa = sat((abs(world.y - b4f(0x134u)) - b3f(0x408u)) /
                   nmax(b3f(0x40Cu) - b3f(0x408u), b1f(0x20u)));
    float fb = sat((Vlen - b3f(0x400u)) / nmax(b3f(0x404u) - b3f(0x400u), b1f(0x20u)));
    float k = sat(fa + fb);
    vec3 fogged = lerp3(mixed, b3c(0x3F0u), k * b3f(0x3FCu));

    // spec 38-42: the fog gate, the light cookie and the output.
    bool fog_gate = ((1u << (li & 31u)) & b3u(0x79Cu)) != 0u;
    vec3 out_rgb = fogged;
    if (fog_gate && bit0 == 0u) {
        vec4 S1 = vec4(b3f(0x5C0u), b3f(0x5C4u), b3f(0x5C8u), b3f(0x5CCu));
        vec4 S2 = vec4(b3f(0x5D0u), b3f(0x5D4u), b3f(0x5D8u), b3f(0x5DCu));
        vec4 S3 = vec4(b3f(0x5E0u), b3f(0x5E4u), b3f(0x5E8u), b3f(0x5ECu));
        vec4 S4 = vec4(b3f(0x5F0u), b3f(0x5F4u), b3f(0x5F8u), b3f(0x5FCu));
        float f1 = sat((W - b3f(0x600u)) / nmax(b3f(0x604u) - b3f(0x600u), b1f(0x20u)));
        float f3 = sat((W - b3f(0x604u)) / nmax(b3f(0x608u) - b3f(0x604u), b1f(0x20u)));
        float f4 = sat((W - b3f(0x608u)) / nmax(b3f(0x60Cu) - b3f(0x608u), b1f(0x20u)));
        vec4 C = lerp4(lerp4(lerp4(S1, S2, f1), S3, f3), S4, f4);
        float f2 = sat((W - b3f(0x620u)) / nmax(b3f(0x624u) - b3f(0x620u), b1f(0x20u)));
        vec2 hh = unpackHalf2x16(w4);
        float tc = sat((world.y - (hh.x + hh.y * b3f(0x61Cu))) /
                       (hh.y * (b3f(0x618u) - b3f(0x61Cu))));
        float mx = nmax(nmax(fogged.r, fogged.g), fogged.b);
        float a4 = C.a;
        float cov = mx + sat(2.0 * a4 - 1.0) * (1.0 - mx);
        float gate = nmin(2.0 * a4, 1.0) * f2 * (1.0 - tc * tc * (3.0 - 2.0 * tc));
        out_rgb = lerp3(fogged, C.rgb * cov, gate);
    }
#if BLS_LIT_SECOND
    // The second variant has no slot 0xC, so views 3 (shadow mask) and 4 (light) show black. Views 1 and 2 work.
    if (render_scale.scale[2].x > 0.5) {
        const uint fmode = uint(render_scale.scale[2].z + 0.5);
        if (fmode >= 1u && fmode <= 4u) {
            const uint mat_id = id & BLS_FOLIAGE_ID_BITS;
            const bool is_leaf = bls_foliage_is_leaf(mat_id);
            const bool is_grass = bls_foliage_is_grass(mat_id);
            float grey = 0.0;
            if (fmode == 1u) {
                grey = is_leaf ? 1.0 : (is_grass ? 0.5 : 0.0);
            } else if (is_leaf || is_grass) {
                if (fmode == 2u) {
                    const vec3 T = -L;
                    const bool has_view = depth > 0.0 && abs(w) > BLS_FOLIAGE_EPSILON && Vlen > BLS_FOLIAGE_EPSILON;
                    vec3 Nf = N;
                    if (is_leaf && has_view && dot(Nf, Vv) < 0.0) Nf = -Nf;
                    const vec3 half_dir = -T + Nf * BLS_FOLIAGE_DISTORTION;
                    const float half_len = length(half_dir);
                    const bool has_half = half_len > BLS_FOLIAGE_EPSILON;
                    const vec3 Hf = has_half ? half_dir / half_len : vec3(0.0);
                    const float lobe =
                        (has_view && has_half) ? pow(clamp(dot(Vv, -Hf), 0.0, 1.0), BLS_FOLIAGE_POWER) : 0.0;
                    const float transmission = (has_view && has_half) ? clamp(dot(Nf, T), 0.0, 1.0) : 0.0;
                    grey = clamp(lobe + BLS_FOLIAGE_TRANSMISSION * transmission, 0.0, 1.0);
                }
                // Views 3 and 4 need slot 0xC and stay black.
            }
            out_rgb = vec3(grey);
        }
    }
#else
    // The foliage light folded into the first lit variant, after the fog and cookie and before the contact debug view.
    if (render_scale.scale[2].x > 0.5) {
        const uint mat_id = id & BLS_FOLIAGE_ID_BITS;
        const bool is_leaf = bls_foliage_is_leaf(mat_id);
        const bool is_grass = bls_foliage_is_grass(mat_id);
        const uint fmode = uint(render_scale.scale[2].z + 0.5);
        // Skip the back-light math for non-foliage pixels in normal rendering (weight would be 0).
        if (fmode != 0u || is_leaf || is_grass) {
            const float weight = is_leaf ? BLS_FOLIAGE_LEAF_WEIGHT : (is_grass ? BLS_FOLIAGE_GRASS_WEIGHT : 0.0);
            const vec3 sun_rgb = b3c(0x950u);
            const float sun_i = b3f(0x95Cu);
            const bool sun_ok = !any(isnan(sun_rgb)) && !any(isinf(sun_rgb)) && all(greaterThanEqual(sun_rgb, vec3(0.0))) &&
                                !isnan(sun_i) && !isinf(sun_i) && sun_i >= 0.0;
            const vec3 T = -L;
            const bool has_view = depth > 0.0 && abs(w) > BLS_FOLIAGE_EPSILON && Vlen > BLS_FOLIAGE_EPSILON;
            vec3 Nf = N;
            if (is_leaf && has_view && dot(Nf, Vv) < 0.0) Nf = -Nf;
            const vec3 half_dir = -T + Nf * BLS_FOLIAGE_DISTORTION;
            const float half_len = length(half_dir);
            const bool has_half = half_len > BLS_FOLIAGE_EPSILON;
            const vec3 Hf = has_half ? half_dir / half_len : vec3(0.0);
            const float lobe = (has_view && has_half) ? pow(clamp(dot(Vv, -Hf), 0.0, 1.0), BLS_FOLIAGE_POWER) : 0.0;
            const float transmission = (has_view && has_half) ? clamp(dot(Nf, T), 0.0, 1.0) : 0.0;
            const float back = lobe + BLS_FOLIAGE_TRANSMISSION * transmission;
            const vec3 light = (sun_ok && has_view && has_half)
                                   ? base * sun_rgb * (sun_i * render_scale.scale[2].y) * mask * back * weight
                                   : vec3(0.0);
            if (fmode >= 1u && fmode <= 4u) {
                const bool selected = is_leaf || is_grass;
                float grey = 0.0;
                if (fmode == 1u) grey = is_leaf ? 1.0 : (is_grass ? 0.5 : 0.0);
                else if (selected && fmode == 2u) grey = clamp(back, 0.0, 1.0);
                else if (selected && fmode == 3u) grey = mask;
                else if (selected && fmode == 4u)
                    grey = clamp(dot(light, vec3(0.2126, 0.7152, 0.0722)) * BLS_FOLIAGE_DEBUG_SCALE, 0.0, 1.0);
                out_rgb = vec3(grey);
            } else {
                out_rgb += light;
            }
        }
    }
#endif
    if (render_scale.scale[1].w > 0.5) out_rgb = bls_contact_debug(base, shadow_f, shadow_direct);
    o_colour = vec4(out_rgb, 1.0);

    // spec 42: the push-constant debug kill, after the store, with the game program's condition.
    bool keep = pc.frag.y == 7.0 || (pc.frag.y == 1.0 && 1.0 < pc.frag.z) ||
                (pc.frag.y == 2.0 && 1.0 == pc.frag.z) || (pc.frag.y == 3.0 && 1.0 <= pc.frag.z) ||
                (pc.frag.y == 4.0 && 1.0 > pc.frag.z) || (pc.frag.y == 5.0 && 1.0 != pc.frag.z) ||
                (pc.frag.y == 6.0 && 1.0 >= pc.frag.z);
    if (pc.frag.x != 0.0 && !keep) discard;
}
