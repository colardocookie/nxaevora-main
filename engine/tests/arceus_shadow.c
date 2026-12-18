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
#include <string.h>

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

/* Decision: choices 0, 1 and 2 give 1, 2 and 4; -1 and 3 give 1. */
static void test_map_factor(void) {
    assert(arceus_shadow_map_factor(0) == 1);
    assert(arceus_shadow_map_factor(1) == 2);
    assert(arceus_shadow_map_factor(2) == 4);
    assert(arceus_shadow_map_factor(-1) == 1);
    assert(arceus_shadow_map_factor(3) == 1);
}

/* Decision: need is size * size * L * (4 + 1) bytes in 64-bit math. */
static void test_map_need(void) {
    assert(arceus_shadow_map_need(1024, 2) == 10485760ull);
    assert(arceus_shadow_map_need(2048, 2) == 41943040ull);
    assert(arceus_shadow_map_need(4096, 2) == 167772160ull);
    assert(arceus_shadow_map_need(4096, 1) == 83886080ull);
}

/* Decision: extra is need(1024 * factor, 2) - need(1024, 2): 0, 30 MiB and 150 MiB. */
static void test_map_extra(void) {
    assert(arceus_shadow_map_extra(1) == 0ull);
    assert(arceus_shadow_map_extra(2) == 31457280ull);
    assert(arceus_shadow_map_extra(4) == 157286400ull);
}

/* Decision: the game's 300, 250 and 40 MiB sizes are accepted; each changed by one is refused. */
static void test_map_pool_sizes(void) {
    assert(arceus_shadow_map_pool_sizes_ok(0x12c00000ull, 0x0fa00000ull, 0x02800000ull));
    assert(!arceus_shadow_map_pool_sizes_ok(0x12c00001ull, 0x0fa00000ull, 0x02800000ull));
    assert(!arceus_shadow_map_pool_sizes_ok(0x12c00000ull, 0x0fa00001ull, 0x02800000ull));
    assert(!arceus_shadow_map_pool_sizes_ok(0x12c00000ull, 0x0fa00000ull, 0x02800001ull));
}

/* Decision: with a ready pool, enough free bytes scales to size * factor and one byte less keeps 1024 with
   the reason "no room". */
static void test_map_decision_room(void) {
    const ArceusShadowMapDecision four_l2 = arceus_shadow_map_decide(1024, 2, 4, true, 167772160ull);
    assert(four_l2.size == 4096 && four_l2.reason == ARCEUS_SHADOW_MAP_RESULT_SCALED);
    const ArceusShadowMapDecision four_l2_short = arceus_shadow_map_decide(1024, 2, 4, true, 167772159ull);
    assert(four_l2_short.size == 1024 && four_l2_short.reason == ARCEUS_SHADOW_MAP_RESULT_NO_ROOM);
    const ArceusShadowMapDecision two_l2 = arceus_shadow_map_decide(1024, 2, 2, true, 41943040ull);
    assert(two_l2.size == 2048 && two_l2.reason == ARCEUS_SHADOW_MAP_RESULT_SCALED);
    const ArceusShadowMapDecision two_l2_short = arceus_shadow_map_decide(1024, 2, 2, true, 41943039ull);
    assert(two_l2_short.size == 1024 && two_l2_short.reason == ARCEUS_SHADOW_MAP_RESULT_NO_ROOM);
    assert(!strcmp(arceus_shadow_map_reason(two_l2_short.reason), "no room"));
    const ArceusShadowMapDecision four_l1 = arceus_shadow_map_decide(1024, 1, 4, true, 83886080ull);
    assert(four_l1.size == 4096 && four_l1.reason == ARCEUS_SHADOW_MAP_RESULT_SCALED);
    const ArceusShadowMapDecision four_l1_short = arceus_shadow_map_decide(1024, 1, 4, true, 83886079ull);
    assert(four_l1_short.size == 1024 && four_l1_short.reason == ARCEUS_SHADOW_MAP_RESULT_NO_ROOM);
}

/* Decision: every reason value has its own word. */
static void test_map_reason(void) {
    static const char* const expected[] = {
        "scaled", "factor one", "pool not ready", "size below 1024",
        "size above 1024", "layers below 1", "layers above 2", "no room",
    };
    const unsigned count = (unsigned)(sizeof expected / sizeof expected[0]);
    assert(count == (unsigned)ARCEUS_SHADOW_MAP_RESULT_NO_ROOM + 1);
    for (unsigned i = 0; i < count; ++i) {
        const char* word = arceus_shadow_map_reason((ArceusShadowMapReason)i);
        assert(!strcmp(word, expected[i]));
        for (unsigned j = 0; j < i; ++j)
            assert(strcmp(word, arceus_shadow_map_reason((ArceusShadowMapReason)j)) != 0);
    }
}

/* Decision: each failed check keeps the old size with its own reason; factor 1 keeps 1024 with its own reason. */
static void test_map_decision_refuse(void) {
    const ArceusShadowMapDecision not_ready = arceus_shadow_map_decide(1024, 2, 4, false, 167772160ull);
    assert(not_ready.size == 1024 && not_ready.reason == ARCEUS_SHADOW_MAP_RESULT_POOL_NOT_READY);
    const ArceusShadowMapDecision small = arceus_shadow_map_decide(512, 2, 4, true, 167772160ull);
    assert(small.size == 512 && small.reason == ARCEUS_SHADOW_MAP_RESULT_SIZE_BELOW);
    const ArceusShadowMapDecision large = arceus_shadow_map_decide(2048, 2, 4, true, 167772160ull);
    assert(large.size == 2048 && large.reason == ARCEUS_SHADOW_MAP_RESULT_SIZE_ABOVE);
    const ArceusShadowMapDecision no_layers = arceus_shadow_map_decide(1024, 0, 4, true, 167772160ull);
    assert(no_layers.size == 1024 && no_layers.reason == ARCEUS_SHADOW_MAP_RESULT_LAYERS_BELOW);
    const ArceusShadowMapDecision too_many_layers = arceus_shadow_map_decide(1024, 3, 4, true, 167772160ull);
    assert(too_many_layers.size == 1024 && too_many_layers.reason == ARCEUS_SHADOW_MAP_RESULT_LAYERS_ABOVE);
    const ArceusShadowMapDecision unity = arceus_shadow_map_decide(1024, 2, 1, true, 167772160ull);
    assert(unity.size == 1024 && unity.reason == ARCEUS_SHADOW_MAP_RESULT_FACTOR_ONE);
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
    test_map_factor();
    test_map_need();
    test_map_extra();
    test_map_pool_sizes();
    test_map_decision_room();
    test_map_decision_refuse();
    test_map_reason();
    puts("arceus_shadow: ok");
    return 0;
}
