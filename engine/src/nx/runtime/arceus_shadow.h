/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The cloud shadow distance multiplier without guest access: the game's ramp start and end floats, scaled by the
   settings row. A refused call gives the two values back and says that nothing changed. */
#ifndef SNX_ARCEUS_SHADOW_H
#define SNX_ARCEUS_SHADOW_H
#include <math.h>
#include <stdbool.h>

/* A multiplier of exactly one is the game's own and writes nothing; zero and below are refused. */
#define ARCEUS_SHADOW_MULTIPLIER_ONE 1.0f
#define ARCEUS_SHADOW_MULTIPLIER_FLOOR 0.0f

/* start and end are the camera distances over which the cloud shadow fades in and out. Scale both by the same
   positive, finite multiplier. Return true with the scaled values, or false with the values as they came. */
static inline bool arceus_shadow_scale(float start, float end, float multiplier, float* out_start, float* out_end) {
    *out_start = start;
    *out_end = end;
    if (multiplier == ARCEUS_SHADOW_MULTIPLIER_ONE || !isfinite(multiplier) ||
        multiplier <= ARCEUS_SHADOW_MULTIPLIER_FLOOR)
        return false;
    if (!isfinite(start) || !isfinite(end)) return false;
    const float scaled_start = start * multiplier;
    const float scaled_end = end * multiplier;
    if (!isfinite(scaled_start) || !isfinite(scaled_end)) return false;
    *out_start = scaled_start;
    *out_end = scaled_end;
    return true;
}
#endif
