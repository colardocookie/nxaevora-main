// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "nx/gpu/vk/bls_fast_4k.h"
#include "nx/gpu/vk/bls_math.h"

static int ref_fetch_axis(float fragment, float reciprocal, float scale, int scaled, int own) {
    float guest = fragment * reciprocal;
    if (isnan(guest)) guest = 0.0f;
    guest = truncf(guest);
    if (guest < 0.0f) guest = 0.0f;
    if (guest > 2147483647.0f) guest = 2147483647.0f;
    const float factor = scaled ? scale : 1.0f;
    const float rem = fragment - factor * floorf(fragment / factor);
    const float pixel = own ? guest * factor + rem : (guest + 0.5f) * factor;
    return (int)floorf(pixel);
}

static void test_parse(void) {
    int bad = -1;
    assert(bls_fast_4k_parse(NULL, &bad) == 1u && bad == 0);
    assert(bls_fast_4k_parse("", &bad) == 0u && bad == 0);
    assert(bls_fast_4k_parse("0", &bad) == 0u && bad == 0);
    assert(bls_fast_4k_parse("1", &bad) == 1u && bad == 0);
    assert(bls_fast_4k_parse("2", &bad) == 2u && bad == 0);
    assert(bls_fast_4k_parse("3", &bad) == 3u && bad == 0);
    assert(bls_fast_4k_parse("3", NULL) == 3u);

    const char* invalid[] = {"4", "-1", "01", "10", "1a", " 1", "true", "0x1"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        bad = 0;
        assert(bls_fast_4k_parse(invalid[i], &bad) == 0u && bad == 1);
    }
}

/* Check the row-vector layout independently of the interpolation reference. */
static void test_projection(void) {
    const float m[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    const float point[3] = {2, 3, 5};
    float clip[4];
    bls_fast_4k_project(m, point, clip);
    assert(clip[0] == 75 && clip[1] == 86 && clip[2] == 97 && clip[3] == 108);
}

static void test_clip_mix_parity(void) {
    /* Realistic perspective view-projection matrix (row-vector convention). */
    const float vp[16] = {
        1.125f,  0.15f,  -0.08f,  0.22f,
        -0.05f,  2.05f,   0.11f, -0.14f,
        0.18f,  -0.09f,  -1.01f,  0.97f,
        -12.5f,   4.25f,  31.75f, 42.5f,
    };
    const float start[3] = {15.25f, 3.5f, -22.75f};
    const float end[3] = {15.55f, 3.85f, -22.45f};
    float cs[4], ce[4];
    bls_fast_4k_project(vp, start, cs);
    bls_fast_4k_project(vp, end, ce);

    for (int i = 0; i <= 64; ++i) {
        const float t = (float)i / 64.0f;
        const float p[3] = {
            start[0] * (1.0f - t) + end[0] * t,
            start[1] * (1.0f - t) + end[1] * t,
            start[2] * (1.0f - t) + end[2] * t,
        };
        float ref[4], fast[4];
        bls_fast_4k_project(vp, p, ref);
        bls_fast_4k_clip_mix(cs, ce, t, fast);
        for (int c = 0; c < 4; ++c) {
            const float diff = fabsf(ref[c] - fast[c]);
            assert(diff < 2e-5f);
        }
    }
}

static void test_fast_px_guard(void) {
    const int dw = 3840, dh = 2160;
    const float int_scales[] = {1.0f, 2.0f, 3.0f};
    for (size_t s = 0; s < sizeof(int_scales) / sizeof(int_scales[0]); ++s) {
        const float sc = int_scales[s];
        const float rc = 1.0f / sc;
        for (int y = 0; y < 12; ++y) {
            for (int x = 0; x < 12; ++x) {
                const float fx = (float)x + 0.37f;
                const float fy = (float)y + 0.81f;
                assert(bls_fast_4k_px_fast_ok(1, 1, sc, fx, fy, dw, dh) == 1);
                const int rx = ref_fetch_axis(floorf(fx) + 0.5f, rc, sc, 1, 1);
                const int ry = ref_fetch_axis(floorf(fy) + 0.5f, rc, sc, 1, 1);
                assert(rx == (int)floorf(fx));
                assert(ry == (int)floorf(fy));
            }
        }
    }

    /* Non-integer scale, non-positive scale, unscaled/non-own, negative or OOB frag must all fail closed. */
    assert(bls_fast_4k_px_fast_ok(1, 1, 1.5f, 10.2f, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 1, 2.5f, 10.2f, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 1, 0.0f, 10.2f, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 1, -2.0f, 10.2f, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(0, 1, 3.0f, 10.2f, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 0, 3.0f, 10.2f, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 1, 3.0f, -0.1f, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 1, 3.0f, 10.2f, -0.01f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 1, 3.0f, (float)dw, 20.4f, dw, dh) == 0);
    assert(bls_fast_4k_px_fast_ok(1, 1, 3.0f, 10.2f, (float)dh, dw, dh) == 0);
}

static void test_step_scaling(void) {
    const float recip_4k = 1.0f / 3.0f;
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(66.0f, recip_4k, 0u)) == 64);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(66.0f, recip_4k, 1u)) == 64);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(66.0f, recip_4k, 2u)) == 22);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(66.0f, recip_4k, 3u)) == 22);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(3.0f, recip_4k, 3u)) == 4);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(300.0f, recip_4k, 3u)) == 64);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(0.0f, recip_4k, 3u)) == 4);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(NAN, recip_4k, 3u)) == 4);
    assert(bls_contact_steps(bls_fast_4k_ray_pixels(INFINITY, recip_4k, 3u)) == 4);
}

int main(void) {
    test_parse();
    test_projection();
    test_clip_mix_parity();
    test_fast_px_guard();
    test_step_scaling();
    printf("bls_fast_4k: all tests passed\n");
    return 0;
}
