/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The rules of the cloud shadow distance multiplier (src/nx/runtime/arceus_shadow.h): a positive, finite multiplier
   scales the two ramp floats and keeps their order; one, a non-finite or a non-positive multiplier and a non-finite
   ramp give the values back unchanged. The expected values come from the caller's decisions, not from the code. */
#include "nx/runtime/arceus_shadow.h"
#include <assert.h>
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

/* Decision: a positive multiplier keeps start <= end. */
static void test_order(void) {
    float start, end;
    assert(arceus_shadow_scale(30.0f, 70.0f, 1.5f, &start, &end));
    assert(start == 45.0f && end == 105.0f);
    assert(start <= end);
}

int main(void) {
    test_scales();
    test_unity();
    test_bad_multiplier();
    test_bad_ramp();
    test_overflow();
    test_order();
    puts("arceus_shadow: ok");
    return 0;
}
