/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The cloud and cascade shadow multipliers without guest access: the game's ramp, reach and split floats scaled by
   the settings rows. A refused call gives the values back and says that nothing changed. */
#ifndef SNX_ARCEUS_SHADOW_H
#define SNX_ARCEUS_SHADOW_H
#include <math.h>
#include <stdbool.h>

/* A multiplier of exactly one is the game's own and writes nothing; zero and below are refused. */
#define ARCEUS_SHADOW_MULTIPLIER_ONE 1.0f
#define ARCEUS_SHADOW_MULTIPLIER_FLOOR 0.0f

/* The most of the shadow distance one split fraction may cover: the far map keeps the rest. */
#define ARCEUS_SHADOW_SPLIT_MAX 0.95f
#define ARCEUS_SHADOW_SPLIT_COUNT 3

/* The one rule for a live multiplier: not one, finite and above zero. */
static inline bool arceus_shadow_multiplier_ok(float multiplier) {
    return multiplier != ARCEUS_SHADOW_MULTIPLIER_ONE && isfinite(multiplier) &&
           multiplier > ARCEUS_SHADOW_MULTIPLIER_FLOOR;
}

/* A live multiplier, or one when the value is unusable: not finite or not above zero. */
static inline float arceus_shadow_multiplier_or_one(float multiplier) {
    return arceus_shadow_multiplier_ok(multiplier) ? multiplier : ARCEUS_SHADOW_MULTIPLIER_ONE;
}

/* start and end are the camera distances over which the cloud shadow fades in and out. Scale both by the same
   positive, finite multiplier. Return true with the scaled values, or false with the values as they came. */
static inline bool arceus_shadow_scale(float start, float end, float multiplier, float* out_start, float* out_end) {
    *out_start = start;
    *out_end = end;
    if (!arceus_shadow_multiplier_ok(multiplier)) return false;
    if (!isfinite(start) || !isfinite(end)) return false;
    const float scaled_start = start * multiplier;
    const float scaled_end = end * multiplier;
    if (!isfinite(scaled_start) || !isfinite(scaled_end)) return false;
    *out_start = scaled_start;
    *out_end = scaled_end;
    return true;
}

/* One reach float follows the ramp's rule. Return true with the scaled value, or false with the value as it came. */
static inline bool arceus_shadow_scale_reach(float reach, float multiplier, float* out_reach) {
    *out_reach = reach;
    if (!arceus_shadow_multiplier_ok(multiplier) || !isfinite(reach)) return false;
    const float scaled = reach * multiplier;
    if (!isfinite(scaled)) return false;
    *out_reach = scaled;
    return true;
}

/* Three split fractions scale by sharp / distance; each stays at or below ARCEUS_SHADOW_SPLIT_MAX. A multiplier
   that is not finite or not above zero counts as one. The multiply and clamp keep s0 <= s1 <= s2 when the input has
   that order. Return true with the scaled values, or false with the values as they came. */
static inline bool arceus_shadow_scale_splits(const float splits[ARCEUS_SHADOW_SPLIT_COUNT], float distance,
                                              float sharp, float out[ARCEUS_SHADOW_SPLIT_COUNT]) {
    for (unsigned i = 0; i < ARCEUS_SHADOW_SPLIT_COUNT; ++i) out[i] = splits[i];
    const float factor = arceus_shadow_multiplier_or_one(sharp) / arceus_shadow_multiplier_or_one(distance);
    if (factor == ARCEUS_SHADOW_MULTIPLIER_ONE) return false;
    for (unsigned i = 0; i < ARCEUS_SHADOW_SPLIT_COUNT; ++i)
        if (!isfinite(splits[i])) return false;
    float scaled[ARCEUS_SHADOW_SPLIT_COUNT];
    for (unsigned i = 0; i < ARCEUS_SHADOW_SPLIT_COUNT; ++i) {
        scaled[i] = splits[i] * factor;
        if (!isfinite(scaled[i])) return false;
        if (scaled[i] > ARCEUS_SHADOW_SPLIT_MAX) scaled[i] = ARCEUS_SHADOW_SPLIT_MAX;
    }
    for (unsigned i = 0; i < ARCEUS_SHADOW_SPLIT_COUNT; ++i) out[i] = scaled[i];
    return true;
}
#endif
