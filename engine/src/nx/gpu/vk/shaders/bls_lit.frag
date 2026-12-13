// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The Better Lighting System's lit program: our own code for the behavior of the game's lit fragment program
// 0x89619027ba43e5d3. It has the game program's interface (fragment set 1, the textures at 34 + slot, the banks 1, 3,
// 4 and 16, the render scale, the 48-byte push constant and output 0) and reads every value from them at run time.
// Section and line numbers below are the specification of the BLS explorer report (reports/bls-explorer-3c.md).
#version 450

layout(location = 0) in vec4 v_attr0; // the game program's fragment input
layout(location = 0) out vec4 o_colour;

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
layout(set = 1, binding = 106) uniform BlsScale { vec4 scale[1]; } render_scale; // x: 1 / the resolution scale

layout(push_constant) uniform BlsPush {
    vec4 vert;   // offset 0
    vec4 frag;   // offset 16
    uvec4 texel; // offset 32: x/y the scaled slots 0-31/32-63, z/w the same for the own-position bit
} pc;

const float PI = 3.141592653589793;

// A constant of a bank at its byte offset, as cbN[offset] in the game program (spec 1).
float b1f(uint off) { return uintBitsToFloat(b1.word[off >> 4][(off >> 2) & 3u]); }
float b3f(uint off) { return uintBitsToFloat(b3.word[off >> 4][(off >> 2) & 3u]); }
uint b3u(uint off) { return b3.word[off >> 4][(off >> 2) & 3u]; }
float b4f(uint off) { return uintBitsToFloat(b4.word[off >> 4][(off >> 2) & 3u]); }
uint b16u(uint off) { return b16.word[off >> 4][(off >> 2) & 3u]; }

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

// The pixel of a texture slot: its scaled and own-position bits in the push block give the mapping (spec 5, 9).
ivec2 fetch_pixel(uint slot) {
    float reciprocal = render_scale.scale[0].x;
    float scale = render_scale.scale[0].z;
    bool scaled = ((pc.texel.x >> slot) & 1u) != 0u;
    bool own = ((pc.texel.z >> slot) & 1u) != 0u;
    return ivec2(fetch_axis(gl_FragCoord.x, reciprocal, scale, scaled, own),
                 fetch_axis(gl_FragCoord.y, reciprocal, scale, scaled, own));
}

void main() {
    // spec 4: the screen UV, from the fragment's NDC and the bank-3 scale.
    float ndcx = v_attr0.x / v_attr0.w;
    float ndcy = v_attr0.y / v_attr0.w;
    vec2 u = vec2((ndcx * 0.5 + 0.5) * b3f(0x628u), (ndcy * (-0.5) + 0.5) * b3f(0x62Cu));

    // spec 6-9: the G-buffer and volume reads, each at its pixel or screen UV.
    vec4 normal_tex = texelFetch(u_normal, fetch_pixel(0u), 0);
    float depth = texelFetch(u_depth, fetch_pixel(1u), 0).r;
    vec4 material_tex = texelFetch(u_material, fetch_pixel(4u), 0);
    vec4 metal_tex = texelFetch(u_metal, fetch_pixel(5u), 0);

    // spec 1-3: the material fields and the shading model.
    uint id = uint(trunc(material_tex.a * 255.0 + 0.5));
    vec3 base = material_tex.rgb;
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
    vec3 N = normalize(vec3(Nx, Ny, Nz));
    vec3 L = -normalize(vec3(b3f(0x490u), b3f(0x494u), b3f(0x498u)));
    vec3 H = normalize(Vv + L);
    float nv = sat(nmax(dot(N, Vv), b1f(0x08u)));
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
    float one_minus_r = 1.0 - r;
    float tbrdf = nmin(one_minus_r * one_minus_r, exp2(-9.28 * nv));
    float cbrdf = b1f(0x0Cu) * r + 0.0425;
    float gbrdf = (1.0 - r) * tbrdf + cbrdf;
    float Abrdf = b1f(0x1Cu) * gbrdf + b1f(0x10u) * r + 1.04;
    float Bbrdf = b1f(0x18u) * gbrdf + b1f(0x14u) * r - 0.04;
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

    // spec 18-19: the occlusion and the fade.
    float occ_tex = texture(u_occlusion, u).r;
    float occ = b3f(0x708u) > 0.0 ? nmin(1.0 - occ_raw, occ_tex) : (1.0 - occ_raw);
    float fade = model == 1u ? 1.0
                             : sat((W - b3f(0xB8u)) / nmax(b3f(0xBCu) - b3f(0xB8u), b1f(0x20u)));
    float occ_mix = model != 1u ? 1.0 + fade * (occ - 1.0) : occ;

    // spec 20-23: the environment, emissive, sun colour, sun mask, ramp and shadow factor.
    vec3 env = (amb + refl) * b3f(0x95Cu) * b3c(0x950u) * occ * b3f(0x3E0u);
    vec3 emi = texelFetch(u_emissive, fetch_pixel(11u), 0).rgb;
    vec3 sun = PI * b3c(0x240u + 16u * li);
    float mask = 1.0;
    if (bit1 != 0u) mask = texelFetch(u_shadow, fetch_pixel(10u), 0).r;
    float nlr = sat((NdotL - b3f(0x1C8u + 16u * li)) /
                    nmax(b3f(0x1CCu + 16u * li) - b3f(0x1C8u + 16u * li), b1f(0x20u)));
    float shadow_f = 1.0 + fade * b3f(0x678u) * (nlr * mask - 1.0);

    // spec 24-25: the specular lobe, GGX when bit 5 is clear and the grazing lobe when it is set.
    float R2 = nmax(r * r, b1f(0x24u));
    float R4 = R2 * R2;
    vec3 lobe;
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

    // spec 26-29: the diffuse term, the light-2 scale and the two shading models.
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

    // spec 30-31: the direct light and the first-path sum.
    vec3 direct = shadow_f * occ_mix * sun * (lobe + b1f(0x34u) * a) +
                  (1.0 - shadow_f * occ_mix) * diffuse;
    vec3 vol3a = texture(u_unknown, u).rgb;
    vec3 S0 = emi + env + direct;
    S0 = fma(a * vol3a * occ_mix, vec3(b1f(0x34u)), S0);

    // spec 32-35: the per-material record of bank 16 and the local-light mix.
    uint qa = uint(trunc(metal_tex.a * 255.0 + 0.5));
    uint qb = uint(trunc(metal_tex.b * 255.0 + 0.5));
    uint bi = 16u * ((qb << 8) + qa);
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
    float wloc = pow(1.0 - nv, E) * (1.0 + b3f(0x1C4u + 16u * li) * (0.5 * N.y + 0.5 - 1.0)) * sigma;
    vec3 lit = lerp3(S0, loc, wloc);
    uint n = (w8 >> 8) & 0xFFu;
    if (n != 0u) {
        float rim_w = b3f(0x68Cu + 16u * (n - 1u)) * pow(1.0 - nv, b3f(0x67Cu));
        lit = lerp3(lit, b3c(0x680u + 16u * (n - 1u)), rim_w);
    }

    // spec 36-37: the second colour mix and the distance fog.
    float w2 = float(w0 & 0xFFu) / 255.0;
    vec3 tint = vec3(float((w0 >> 24) & 0xFFu), float((w0 >> 16) & 0xFFu), float((w0 >> 8) & 0xFFu)) *
                b1f(0x38u);
    vec3 mixed = lerp3(lit, tint, w2);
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
    o_colour = vec4(out_rgb, 1.0);

    // spec 42: the push-constant debug kill, after the store, with the game program's condition.
    bool keep = pc.frag.y == 7.0 || (pc.frag.y == 1.0 && 1.0 < pc.frag.z) ||
                (pc.frag.y == 2.0 && 1.0 == pc.frag.z) || (pc.frag.y == 3.0 && 1.0 <= pc.frag.z) ||
                (pc.frag.y == 4.0 && 1.0 > pc.frag.z) || (pc.frag.y == 5.0 && 1.0 != pc.frag.z) ||
                (pc.frag.y == 6.0 && 1.0 >= pc.frag.z);
    if (pc.frag.x != 0.0 && !keep) discard;
}
