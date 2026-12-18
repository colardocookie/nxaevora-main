/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The cloud and cascade shadow multipliers without guest access: the game's ramp, reach and split floats scaled by
   the settings rows. A refused call gives the values back and says that nothing changed. */
#ifndef SNX_ARCEUS_SHADOW_H
#define SNX_ARCEUS_SHADOW_H
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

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

/* The shadow map resolution row: choice 0 keeps the console's 1024, 1 doubles and 2 quadruples it. */
#define ARCEUS_SHADOW_MAP_SIZE 1024u
#define ARCEUS_SHADOW_MAP_LAYERS 2u
#define ARCEUS_SHADOW_MAP_LAYER_MIN 1u
#define ARCEUS_SHADOW_MAP_LAYER_MAX 2u
#define ARCEUS_SHADOW_MAP_TEXEL_BYTES 5ull /* D32 (4 bytes) and R8 (1 byte) per texel */
#define ARCEUS_SHADOW_MAP_FACTOR_MIN 1u
/* The three pool sizes the pool set-up receives: 300, 250 and 40 MiB. */
#define ARCEUS_SHADOW_POOL_FIRST_SIZE 0x12c00000ull
#define ARCEUS_SHADOW_POOL_SECOND_SIZE 0x0fa00000ull
#define ARCEUS_SHADOW_POOL_THIRD_SIZE 0x02800000ull

typedef enum {
    ARCEUS_SHADOW_MAP_RESULT_SCALED,
    ARCEUS_SHADOW_MAP_RESULT_FACTOR_ONE,
    ARCEUS_SHADOW_MAP_RESULT_POOL_NOT_READY,
    ARCEUS_SHADOW_MAP_RESULT_SIZE_BELOW,
    ARCEUS_SHADOW_MAP_RESULT_SIZE_ABOVE,
    ARCEUS_SHADOW_MAP_RESULT_LAYERS_BELOW,
    ARCEUS_SHADOW_MAP_RESULT_LAYERS_ABOVE,
    ARCEUS_SHADOW_MAP_RESULT_NO_ROOM,
} ArceusShadowMapReason;

typedef struct {
    uint32_t size;
    ArceusShadowMapReason reason;
} ArceusShadowMapDecision;

/* The factor of the row's choice: 0 gives 1, 1 gives 2, 2 gives 4, all other values give 1. */
static inline unsigned arceus_shadow_map_factor(int choice) {
    if (choice == 1) return 2;
    if (choice == 2) return 4;
    return ARCEUS_SHADOW_MAP_FACTOR_MIN;
}

/* The bytes the two targets need: size * size * layers * (4 + 1), in 64-bit math. */
static inline uint64_t arceus_shadow_map_need(uint32_t size, uint32_t layers) {
    return (uint64_t)size * (uint64_t)size * (uint64_t)layers * ARCEUS_SHADOW_MAP_TEXEL_BYTES;
}

/* The extra pool bytes for a factor: need(1024 * factor, 2) - need(1024, 2). */
static inline uint64_t arceus_shadow_map_extra(unsigned factor) {
    const uint64_t enlarged = arceus_shadow_map_need((uint32_t)(ARCEUS_SHADOW_MAP_SIZE * factor),
                                                      ARCEUS_SHADOW_MAP_LAYERS);
    const uint64_t console = arceus_shadow_map_need(ARCEUS_SHADOW_MAP_SIZE, ARCEUS_SHADOW_MAP_LAYERS);
    return enlarged > console ? enlarged - console : 0;
}

/* True only for the game's exact 300, 250 and 40 MiB pool sizes. */
static inline bool arceus_shadow_map_pool_sizes_ok(uint64_t first, uint64_t second, uint64_t third) {
    return first == ARCEUS_SHADOW_POOL_FIRST_SIZE && second == ARCEUS_SHADOW_POOL_SECOND_SIZE &&
           third == ARCEUS_SHADOW_POOL_THIRD_SIZE;
}

/* The reason word for a size decision's log line. */
static inline const char* arceus_shadow_map_reason(ArceusShadowMapReason reason) {
    switch (reason) {
        case ARCEUS_SHADOW_MAP_RESULT_SCALED: return "scaled";
        case ARCEUS_SHADOW_MAP_RESULT_FACTOR_ONE: return "factor one";
        case ARCEUS_SHADOW_MAP_RESULT_POOL_NOT_READY: return "pool not ready";
        case ARCEUS_SHADOW_MAP_RESULT_SIZE_BELOW: return "size below 1024";
        case ARCEUS_SHADOW_MAP_RESULT_SIZE_ABOVE: return "size above 1024";
        case ARCEUS_SHADOW_MAP_RESULT_LAYERS_BELOW: return "layers below 1";
        case ARCEUS_SHADOW_MAP_RESULT_LAYERS_ABOVE: return "layers above 2";
        case ARCEUS_SHADOW_MAP_RESULT_NO_ROOM: return "no room";
    }
    return "unknown";
}

/* The size to write and its reason: scale only a ready pool, base size, L 1 or 2 and enough free range. */
static inline ArceusShadowMapDecision arceus_shadow_map_decide(uint32_t size, uint32_t layers, unsigned factor,
                                                               bool pool_ready, uint64_t largest_free) {
    ArceusShadowMapDecision decision = {size, ARCEUS_SHADOW_MAP_RESULT_FACTOR_ONE};
    if (factor <= ARCEUS_SHADOW_MAP_FACTOR_MIN) return decision;
    decision.reason = ARCEUS_SHADOW_MAP_RESULT_POOL_NOT_READY;
    if (!pool_ready) return decision;
    if (size < ARCEUS_SHADOW_MAP_SIZE) {
        decision.reason = ARCEUS_SHADOW_MAP_RESULT_SIZE_BELOW;
        return decision;
    }
    if (size > ARCEUS_SHADOW_MAP_SIZE) {
        decision.reason = ARCEUS_SHADOW_MAP_RESULT_SIZE_ABOVE;
        return decision;
    }
    if (layers < ARCEUS_SHADOW_MAP_LAYER_MIN) {
        decision.reason = ARCEUS_SHADOW_MAP_RESULT_LAYERS_BELOW;
        return decision;
    }
    if (layers > ARCEUS_SHADOW_MAP_LAYER_MAX) {
        decision.reason = ARCEUS_SHADOW_MAP_RESULT_LAYERS_ABOVE;
        return decision;
    }
    const uint32_t scaled_size = size * factor;
    if (largest_free < arceus_shadow_map_need(scaled_size, layers)) {
        decision.reason = ARCEUS_SHADOW_MAP_RESULT_NO_ROOM;
        return decision;
    }
    decision.size = scaled_size;
    decision.reason = ARCEUS_SHADOW_MAP_RESULT_SCALED;
    return decision;
}
#endif
