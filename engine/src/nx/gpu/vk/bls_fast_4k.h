// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
/* Pure-C helpers for SNX_ARCEUS_BLS_FAST_4K (4K specialization flags for bls_lit.frag).
   Bit 0 (0x1): reuse loop invariants (clip-space march, w reuse, sky_ambient guard, PCF hoist).
   Bit 1 (0x2): 4K contact-shadow step-count decouple (guest-pixel march stride). */
#ifndef SNX_VK_BLS_FAST_4K_H
#define SNX_VK_BLS_FAST_4K_H
#include <math.h>
#include <stdint.h>

enum {
    BLS_FAST_4K_BIT_REUSE = 1u,
    BLS_FAST_4K_BIT_STEPS = 2u,
    BLS_FAST_4K_MASK = 3u,
};

/* Parses SNX_ARCEUS_BLS_FAST_4K strictly: NULL -> 1, ""/"0" -> 0, "1".."3" -> 1..3, invalid -> 0 (*bad = 1). */
static inline uint32_t bls_fast_4k_parse(const char* text, int* bad) {
    if (bad) *bad = 0;
    if (!text) return 1u;
    if (!*text) return 0u;
    if (text[0] >= '0' && text[0] <= '3' && text[1] == '\0') return (uint32_t)(text[0] - '0');
    if (bad) *bad = 1;
    return 0u;
}

/* Row-vector projection matching bls_contact_project(p) in bls_lit.frag (bank 4 offsets 0x00..0x3C). */
static inline void bls_fast_4k_project(const float m[16], const float p[3], float out[4]) {
    out[0] = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
    out[1] = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
    out[2] = p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14];
    out[3] = p[0] * m[3] + p[1] * m[7] + p[2] * m[11] + m[15];
}

/* Linear clip-space interpolation matching mix(clip_start, clip_end, t). */
static inline void bls_fast_4k_clip_mix(const float cs[4], const float ce[4], float t, float out[4]) {
    for (int i = 0; i < 4; ++i) out[i] = cs[i] * (1.0f - t) + ce[i] * t;
}

/* 1 when ivec2(floor(frag)) is bit-exact with fetch_pixel(slot, floor(frag) + 0.5). */
static inline int bls_fast_4k_px_fast_ok(int scaled, int own, float scale, float fx, float fy, int dw, int dh) {
    return scaled && own && scale > 0.0f && floorf(scale) == scale && fx >= 0.0f && fy >= 0.0f &&
           fx < (float)dw && fy < (float)dh;
}

/* Screen-space ray length passed to bls_contact_steps(): scales by 1/render_scale under Bit 1. */
static inline float bls_fast_4k_ray_pixels(float frag_len, float scale_recip, uint32_t flags) {
    return (flags & BLS_FAST_4K_BIT_STEPS) ? frag_len * scale_recip : frag_len;
}

#endif
