/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The rules of the cloud shadow distance multiplier (src/nx/runtime/arceus_shadow.h): a positive, finite multiplier
   scales the two ramp floats and keeps their order; one, a non-finite or a non-positive multiplier and a non-finite
   ramp give the values back unchanged. The expected values come from the caller's decisions, not from the code. */
#include "nx/runtime/arceus_shadow.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>

/* Decision: 2.0 doubles both floats and 0.5 halves both, changed in each case. */
static void test_scales(void) {
    float start = -1.0f, end = -1.0f;
    assert(arceus_shadow_scale(40.0f, 80.0f, 2.0f, &start, &end));
    assert(start == 80.0f && end == 160.0f);
    assert(arceus_shadow_scale(40.0f, 80.0f, 0.5f, &start, &end));
    assert(start == 20.0f && end == 40.0f);
}

/* Decision: exactly 1.0 leaves the floats as they were and reports no change. */
static void test_unity(void) {
    float start = -1.0f, end = -1.0f;
    assert(!arceus_shadow_scale(40.0f, 80.0f, 1.0f, &start, &end));
    assert(start == 40.0f && end == 80.0f);
}

/* Decision: a NaN, +inf, 0.0 or -1.0 multiplier leaves the floats as they were and reports no change. */
static void test_bad_multiplier(void) {
    const float bad[4] = {NAN, INFINITY, 0.0f, -1.0f};
    for (int i = 0; i < 4; ++i) {
        float start = -1.0f, end = -1.0f;
        assert(!arceus_shadow_scale(40.0f, 80.0f, bad[i], &start, &end));
        assert(start == 40.0f && end == 80.0f);
    }
}

/* Decision: a NaN or +inf start or end leaves both floats as they were and reports no change. */
static void test_bad_ramp(void) {
    float start, end;
    assert(!arceus_shadow_scale(NAN, 80.0f, 2.0f, &start, &end));
    assert(isnan(start) && end == 80.0f);
    assert(!arceus_shadow_scale(INFINITY, 80.0f, 2.0f, &start, &end));
    assert(isinf(start) && end == 80.0f);
    assert(!arceus_shadow_scale(40.0f, NAN, 2.0f, &start, &end));
    assert(start == 40.0f && isnan(end));
    assert(!arceus_shadow_scale(40.0f, INFINITY, 2.0f, &start, &end));
    assert(start == 40.0f && isinf(end));
}

/* Decision: products above FLT_MAX (3.4028235e38) give the floats back unchanged and report no change. */
static void test_overflow(void) {
    float start = -1.0f, end = -1.0f;
    assert(!arceus_shadow_scale(3.0e38f, 3.2e38f, 2.0f, &start, &end));
    assert(start == 3.0e38f && end == 3.2e38f);
}

/* Decision: a reach of FLT_MAX times 2.0 gives the reach back unchanged and reports no change. */
static void test_reach_overflow(void) {
    float value = -1.0f;
    assert(!arceus_shadow_scale_reach(FLT_MAX, 2.0f, &value));
    assert(value == FLT_MAX);
}

/* Decision: one split of FLT_MAX times 2.0 gives all three splits back unchanged and reports no change. */
static void test_splits_overflow(void) {
    const float splits[3] = {0.33f, FLT_MAX, 0.50f};
    float out[3] = {-1.0f, -1.0f, -1.0f};
    assert(!arceus_shadow_scale_splits(splits, 1.0f, 2.0f, out));
    assert(out[0] == 0.33f && out[1] == FLT_MAX && out[2] == 0.50f);
}

/* Decision: a positive multiplier keeps start <= end. */
static void test_order(void) {
    float start, end;
    assert(arceus_shadow_scale(30.0f, 70.0f, 1.5f, &start, &end));
    assert(start == 45.0f && end == 105.0f);
    assert(start <= end);
}

/* Decision: 2.0 doubles the reach and 0.5 halves it, changed in each case. */
static void test_reach_scales(void) {
    float value = -1.0f;
    assert(arceus_shadow_scale_reach(50.0f, 2.0f, &value));
    assert(value == 100.0f);
    assert(arceus_shadow_scale_reach(50.0f, 0.5f, &value));
    assert(value == 25.0f);
}

/* Decision: 1.0, NaN, +inf, 0.0 or -1.0 leaves the reach as it was; a NaN reach does too. */
static void test_reach_refused(void) {
    const float bad[5] = {1.0f, NAN, INFINITY, 0.0f, -1.0f};
    for (int i = 0; i < 5; ++i) {
        float value = -1.0f;
        assert(!arceus_shadow_scale_reach(50.0f, bad[i], &value));
        assert(value == 50.0f);
    }
    float value = -1.0f;
    assert(!arceus_shadow_scale_reach(NAN, 2.0f, &value));
    assert(isnan(value));
}

/* Decision: sharp 1.0 over distance 2.0 and sharp 2.0 over distance 4.0 both halve the splits. */
static void test_splits_draw(void) {
    const float splits[3] = {0.33f, 0.40f, 0.50f};
    float out[3];
    assert(arceus_shadow_scale_splits(splits, 2.0f, 1.0f, out));
    assert(fabsf(out[0] - 0.165f) < 1e-6f);
    assert(fabsf(out[1] - 0.20f) < 1e-6f);
    assert(fabsf(out[2] - 0.25f) < 1e-6f);
    assert(arceus_shadow_scale_splits(splits, 4.0f, 2.0f, out));
    assert(fabsf(out[0] - 0.165f) < 1e-6f);
    assert(fabsf(out[1] - 0.20f) < 1e-6f);
    assert(fabsf(out[2] - 0.25f) < 1e-6f);
}

/* Decision: distance 1.0 with sharp 2.0 and distance 0.5 with sharp 1.0 both double the splits; 0.50 clamps to 0.95. */
static void test_splits_sharp(void) {
    const float splits[3] = {0.33f, 0.40f, 0.50f};
    float out[3];
    assert(arceus_shadow_scale_splits(splits, 1.0f, 2.0f, out));
    assert(fabsf(out[0] - 0.66f) < 1e-6f);
    assert(fabsf(out[1] - 0.80f) < 1e-6f);
    assert(out[2] == 0.95f);
    assert(out[0] <= out[1] && out[1] <= out[2]);
    assert(arceus_shadow_scale_splits(splits, 0.5f, 1.0f, out));
    assert(fabsf(out[0] - 0.66f) < 1e-6f);
    assert(fabsf(out[1] - 0.80f) < 1e-6f);
    assert(out[2] == 0.95f);
    assert(out[0] <= out[1] && out[1] <= out[2]);
}

/* Decision: equal multipliers leave the splits as they were and report no change. */
static void test_splits_unity(void) {
    const float splits[3] = {0.33f, 0.40f, 0.50f};
    float out[3] = {-1.0f, -1.0f, -1.0f};
    assert(!arceus_shadow_scale_splits(splits, 2.0f, 2.0f, out));
    for (int k = 0; k < 3; ++k) assert(out[k] == splits[k]);
    out[0] = -1.0f;
    out[1] = -1.0f;
    out[2] = -1.0f;
    assert(!arceus_shadow_scale_splits(splits, 1.0f, 1.0f, out));
    for (int k = 0; k < 3; ++k) assert(out[k] == splits[k]);
}

/* Decision: a NaN distance counts as one and a zero sharp counts as one; one NaN split gives all three back. */
static void test_splits_bad(void) {
    const float splits[3] = {0.33f, 0.40f, 0.50f};
    float out[3];
    assert(arceus_shadow_scale_splits(splits, NAN, 2.0f, out));
    assert(fabsf(out[0] - 0.66f) < 1e-6f);
    assert(fabsf(out[1] - 0.80f) < 1e-6f);
    assert(out[2] == 0.95f);
    assert(arceus_shadow_scale_splits(splits, 2.0f, 0.0f, out));
    assert(fabsf(out[0] - 0.165f) < 1e-6f);
    assert(fabsf(out[1] - 0.20f) < 1e-6f);
    assert(fabsf(out[2] - 0.25f) < 1e-6f);
    const float one_nan[3] = {0.33f, NAN, 0.50f};
    out[0] = -1.0f;
    out[1] = -1.0f;
    out[2] = -1.0f;
    assert(!arceus_shadow_scale_splits(one_nan, 1.0f, 2.0f, out));
    assert(out[0] == 0.33f && isnan(out[1]) && out[2] == 0.50f);
}

int main(void) {
    test_scales();
    test_unity();
    test_bad_multiplier();
    test_bad_ramp();
    test_overflow();
    test_reach_overflow();
    test_splits_overflow();
    test_order();
    test_reach_scales();
    test_reach_refused();
    test_splits_draw();
    test_splits_sharp();
    test_splits_unity();
    test_splits_bad();
    puts("arceus_shadow: ok");
    return 0;
}
