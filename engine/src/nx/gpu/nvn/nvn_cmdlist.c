/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/nvn/nvn_cmdlist.h"
#include <stdlib.h>
#include <string.h>

#define OPLIST_MIN_CAPACITY 256u
#define STORE_MIN_CAPACITY  64u
#define HANDLE_INDEX_LIMIT  0x40000000u /* index + 1 fits in the 31 bits above bit 0 */

static uint32_t padded(uint32_t bytes) { return (bytes + NVN_OP_ALIGN - 1) & ~(NVN_OP_ALIGN - 1); }

int g_nvn_oplist_marks, g_perf_nvn_unref, g_nvn_asagiri_native;
/* the op stored at pos is marked. One that cannot be (no memory, or past 32 bits) loses the list's marks, never
   the op */
static void mark(NvnOpList* list, size_t pos) {
    if (list->marks_lost) return;
    if (pos > UINT32_MAX) {
        list->marks_lost = 1;
        return;
    }
    if (list->nmarks == list->marks_cap) {
        const uint32_t cap = list->marks_cap ? list->marks_cap * 2 : 16;
        uint32_t* fresh = cap > list->marks_cap ? realloc(list->marks, (size_t)cap * sizeof *fresh) : NULL;
        if (!fresh) {
            list->marks_lost = 1;
            return;
        }
        list->marks = fresh;
        list->marks_cap = cap;
    }
    list->marks[list->nmarks++] = (uint32_t)pos;
}
int nvn_opcode_has_native_side(NvnOpCode code) {
    switch (code) {
    case NVN_OP_BIND_STATE:
    case NVN_OP_BIND_PROGRAM:
    case NVN_OP_BIND_VERTEX_ATTRIB:
    case NVN_OP_SET_RASTER:
    case NVN_OP_REPORT_COUNTER:
    case NVN_OP_RESET_COUNTER:
    case NVN_OP_BIND_TEXTURE:
    case NVN_OP_BIND_BUFFER:
        return 1;
    default:
        return 0;
    }
}

int nvn_oplist_side_append(NvnOpList* list, NvnOpCode code, uint32_t op_ordinal, const void* block,
                           uint32_t block_bytes) {
    if (!list || !g_nvn_asagiri_native || !nvn_opcode_has_native_side(code)) return 0;
    if (op_ordinal >= list->ops) return 0;
    list->side_state = NVN_SIDE_UNCHECKED;
    list->asagiri_flat_state = NVN_FLAT_NONE;
    return nvn_side_append_valid(&list->side, op_ordinal, block, block_bytes);
}

int nvn_oplist_append(NvnOpList* list, NvnOpCode code, const void* payload, uint32_t bytes) {
    if (!list || code <= NVN_OP_NONE || code >= NVN_OP_COUNT) return 0;
    if (bytes > NVN_OP_MAX_PAYLOAD || (bytes && !payload)) return 0;
    uint32_t body = padded(bytes);
    size_t need = list->used + sizeof(NvnOpHeader) + body;
    if (need > list->cap) {
        size_t cap = list->cap ? list->cap : OPLIST_MIN_CAPACITY;
        while (cap < need) cap *= 2;
        uint8_t* fresh = realloc(list->data, cap);
        if (!fresh) return 0;
        list->data = fresh;
        list->cap = cap;
    }
    NvnOpHeader header = {(uint32_t)code, body};
    memcpy(list->data + list->used, &header, sizeof header);
    if (bytes) memcpy(list->data + list->used + sizeof header, payload, bytes); /* NULL with 0 bytes */
    memset(list->data + list->used + sizeof header + bytes, 0, body - bytes);
    if (code == NVN_OP_FENCE_SYNC || code == NVN_OP_WAIT_SYNC || code == NVN_OP_CALL) {
        if (g_nvn_oplist_marks)
            mark(list, list->used); /* the offset of the op entry: its header beginning */
        else
            list->marks_lost = 1;
    }
    if (g_nvn_asagiri_native) {
        list->asagiri_flat_state = NVN_FLAT_NONE;
        if (code == NVN_OP_CALL) list->has_call = 1;
        if (code == NVN_OP_SET_TEXTURE_POOL && bytes == sizeof(NvnOpPool)) {
            list->has_texture_pool = 1;
            memcpy(&list->last_texture_pool, payload, sizeof list->last_texture_pool);
        }
    }
    list->used = need;
    list->ops++;
    return 1;
}

int nvn_oplist_next(const NvnOpList* list, size_t* pos, NvnOpHeader* header, const void** payload) {
    if (!list || !pos || !header || !payload) return 0;
    const size_t at = *pos;
    if (at > list->used || list->used - at < sizeof *header) return 0;
    memcpy(header, list->data + at, sizeof *header);
    if (header->bytes > list->used - at - sizeof *header) return 0;
    *payload = list->data + at + sizeof *header;
    *pos = at + sizeof *header + header->bytes;
    return 1;
}

static void oplist_report_pool_call(const NvnOpHeader* header, const void* payload, NvnOpPoolWalkFn pool_fn,
                                    NvnOpCallWalkFn call_fn, void* ctx) {
    if (header->code == NVN_OP_SET_TEXTURE_POOL && header->bytes == sizeof(NvnOpPool) && pool_fn) {
        NvnOpPool op;
        memcpy(&op, payload, sizeof op);
        pool_fn(ctx, &op);
    } else if (header->code == NVN_OP_CALL && header->bytes == sizeof(NvnOpCall) && call_fn) {
        NvnOpCall op;
        memcpy(&op, payload, sizeof op);
        call_fn(ctx, op.handle);
    }
}

int nvn_oplist_walk_pool_calls(const NvnOpList* list, uint32_t from, NvnOpPoolWalkFn pool_fn, NvnOpCallWalkFn call_fn,
                               void* ctx) {
    if (!list || from > list->ops) return 0;
    if (from == list->ops || (!pool_fn && !call_fn)) return 1;
    size_t pos = 0;
    NvnOpHeader header;
    const void* payload;
    uint32_t index = 0;
    while (index < list->ops && nvn_oplist_next(list, &pos, &header, &payload)) {
        if (index >= from) oplist_report_pool_call(&header, payload, pool_fn, call_fn, ctx);
        index++;
    }
    return 1;
}

int nvn_oplist_walk_pool_calls_bytes(const NvnOpList* list, size_t from_byte, NvnOpPoolWalkFn pool_fn,
                                     NvnOpCallWalkFn call_fn, void* ctx) {
    if (!list || from_byte > list->used) return 0;
    if (from_byte == list->used) return 1;
    size_t pos = from_byte;
    NvnOpHeader header;
    const void* payload;
    while (nvn_oplist_next(list, &pos, &header, &payload))
        oplist_report_pool_call(&header, payload, pool_fn, call_fn, ctx);
    return pos == list->used;
}

static uint32_t pool_track_hash(const NvnOpList* list, uint32_t depth, uint32_t mask) {
    const uint64_t v = (uint64_t)(uintptr_t)list;
    const uint64_t mixed = (v >> 4) ^ (v >> 12) ^ (uint64_t)depth * 0x9E3779B1u;
    return (uint32_t)(mixed ^ (mixed >> 6)) & mask;
}

/* Grows the open-addressing cache to double capacity. 0 when out of memory. */
static int pool_track_cache_grow(NvnPoolTracker* track) {
    const uint32_t old_cap = track->capacity;
    uint32_t cap = old_cap ? old_cap * 2u : NVN_POOL_TRACK_CACHE_MIN_CAPACITY;
    if (cap < old_cap) return 0;
    NvnPoolTrackEntry* fresh = calloc(cap, sizeof *fresh);
    if (!fresh) return 0;
    if (old_cap) {
        for (uint32_t i = 0; i < old_cap; i++) {
            const NvnPoolTrackEntry* e = &track->cache[i];
            if (!e->valid) continue;
            uint32_t slot = pool_track_hash(e->list, e->depth, cap - 1u);
            while (fresh[slot].valid) slot = (slot + 1u) & (cap - 1u);
            fresh[slot] = *e;
        }
        free(track->cache);
    }
    track->cache = fresh;
    track->capacity = cap;
    return 1;
}

/* Finds the cache entry for (list, depth), or the slot to insert at. Returns the slot index. */
static uint32_t pool_track_cache_slot(NvnPoolTracker* track, const NvnOpList* list, uint32_t depth) {
    const uint32_t mask = track->capacity - 1u;
    uint32_t slot = pool_track_hash(list, depth, mask);
    while (track->cache[slot].valid) {
        if (track->cache[slot].list == list && track->cache[slot].depth == depth) return slot;
        slot = (slot + 1u) & mask;
    }
    return slot;
}

static void pool_track_pool(void* ctx, const NvnOpPool* op) {
    NvnPoolTracker* track = ctx;
    track->seen = 1;
    track->last = *op;
    track->pool_visits++;
}

static void pool_track_list_cached(NvnPoolTracker* track, const NvnOpList* list);

static void pool_track_call(void* ctx, uint64_t handle) {
    NvnPoolTracker* track = ctx;
    if (track->depth >= NVN_CALL_DEPTH_MAX) return;
    const NvnOpList* target = nvn_list_find(track->store, handle);
    if (!target) return;
    track->depth++;
    pool_track_list_cached(track, target);
    track->depth--;
}

static void pool_track_list_cached(NvnPoolTracker* track, const NvnOpList* list) {
    const uint32_t depth = track->depth;
    /* Check the cache first. Grow only when needed; on growth failure, walk without caching. */
    if (track->capacity) {
        const uint32_t slot = pool_track_cache_slot(track, list, depth);
        const NvnPoolTrackEntry* hit = &track->cache[slot];
        if (hit->valid) {
            if (hit->seen) {
                track->seen = 1;
                track->last = hit->last;
            }
            return;
        }
    }
    const int previous_seen = track->seen;
    const NvnOpPool previous_last = track->last;
    track->seen = 0;
    track->last = (NvnOpPool){0, 0, 0};
    (void)nvn_oplist_walk_pool_calls_bytes(list, 0, pool_track_pool, pool_track_call, track);
    /* Select the insertion slot AFTER the walk: children may have used or grown the cache. */
    if (!track->capacity ||
        (uint64_t)(track->used + 1u) * NVN_POOL_TRACK_CACHE_MAX_LOAD_DEN >
            (uint64_t)track->capacity * NVN_POOL_TRACK_CACHE_MAX_LOAD_NUM) {
        if (!pool_track_cache_grow(track)) {
            /* Cache full and cannot grow: keep the walk result, skip caching. */
            if (!track->seen) {
                track->seen = previous_seen;
                track->last = previous_last;
            }
            return;
        }
    }
    const uint32_t slot = pool_track_cache_slot(track, list, depth);
    if (!track->cache[slot].valid) {
        track->cache[slot] = (NvnPoolTrackEntry){
            .list = list, .last = track->last, .depth = depth, .valid = 1,
            .seen = (uint8_t)(track->seen ? 1u : 0u)};
        track->used++;
    }
    if (!track->seen) {
        track->seen = previous_seen;
        track->last = previous_last;
    }
}

int nvn_oplist_pool_track_init(NvnPoolTracker* track, const NvnListStore* store, uint32_t depth) {
    if (!track || !store) return 0;
    memset(track, 0, sizeof *track);
    track->store = store;
    track->depth = depth;
    return 1;
}

void nvn_oplist_pool_track_free(NvnPoolTracker* track) {
    if (!track) return;
    free(track->cache);
    track->cache = NULL;
    track->capacity = track->used = 0;
}

int nvn_oplist_pool_track_list(NvnPoolTracker* track, const NvnOpList* list, size_t from_byte) {
    if (!track || !track->store || !list) return 0;
    return nvn_oplist_walk_pool_calls_bytes(list, from_byte, pool_track_pool, pool_track_call, track);
}

int nvn_oplist_copy(NvnOpList* dst, const NvnOpList* src, NvnListStore* store, uint64_t* failed) {
    if (!dst || !src || !store || !failed) return 0;
    *failed = 0;
    const size_t old_used = dst->used;
    const uint32_t old_marks = dst->nmarks;
    const int lost = dst->marks_lost;
    const uint8_t state = dst->side_state;
    const uint8_t flat_state = dst->asagiri_flat_state;
    const uint8_t had_call = dst->has_call, had_pool = dst->has_texture_pool;
    const NvnOpPool pool = dst->last_texture_pool;
    const int had_side = dst->side != NULL;
    const uint32_t side_bytes_before = had_side ? dst->side->bytes : 0;
    const uint32_t records = had_side ? dst->side->records : 0;
    const uint32_t last = had_side ? dst->side->last_ordinal : 0;
    const uint32_t base = dst->ops;
    const NvnNativeSide* src_side = g_nvn_asagiri_native ? src->side : NULL;
    const int src_side_ok = src_side && (src->side_state == NVN_SIDE_VALID ||
                                          (src->side_state == NVN_SIDE_UNCHECKED && nvn_side_valid(src_side)));
    size_t side_pos = NVN_SIDE_HEADER_BYTES;
    uint32_t side_ordinal = 0, side_bytes = 0;
    const void* side_block = NULL;
    int have_side = src_side_ok && nvn_side_next(src_side, &side_pos, &side_ordinal, &side_block, &side_bytes);
    size_t pos = 0;
    uint32_t src_k = 0;
    NvnOpHeader header;
    const void* payload;
    while (nvn_oplist_next(src, &pos, &header, &payload)) {
        uint64_t call = 0;
        if (header.code == NVN_OP_CALL) {
            if (header.bytes < sizeof(NvnOpCall)) goto fail;
            memcpy(&call, payload, sizeof call);
            if (!nvn_list_ref(store, call)) {
                *failed = call;
                goto fail;
            }
        }
        if (!nvn_oplist_append(dst, (NvnOpCode)header.code, payload, header.bytes)) {
            if (header.code == NVN_OP_CALL) nvn_list_unref(store, call);
            goto fail;
        }
        if (src_side_ok) {
            while (have_side && side_ordinal < src_k)
                have_side = nvn_side_next(src_side, &side_pos, &side_ordinal, &side_block, &side_bytes);
            if (have_side && side_ordinal == src_k) {
                if (!nvn_oplist_side_append(dst, (NvnOpCode)header.code, base + src_k, side_block, side_bytes))
                    goto fail;
                have_side = nvn_side_next(src_side, &side_pos, &side_ordinal, &side_block, &side_bytes);
            }
        }
        src_k++;
    }
    return 1;

fail:
    if (!g_nvn_asagiri_native) return 0;
    pos = old_used;
    while (nvn_oplist_next(dst, &pos, &header, &payload)) {
        if (header.code != NVN_OP_CALL || header.bytes < sizeof(NvnOpCall)) continue;
        NvnOpCall call;
        memcpy(&call, payload, sizeof call);
        nvn_list_unref(store, call.handle);
    }
    dst->used = old_used;
    dst->ops = base;
    dst->nmarks = old_marks;
    dst->marks_lost = lost;
    dst->side_state = state;
    dst->asagiri_flat_state = flat_state;
    dst->has_call = had_call;
    dst->has_texture_pool = had_pool;
    dst->last_texture_pool = pool;
    if (!had_side) {
        nvn_side_free(dst->side);
        dst->side = NULL;
    } else {
        dst->side->bytes = side_bytes_before;
        dst->side->records = records;
        dst->side->last_ordinal = last;
        NvnNativeSideHeader* hdr = (NvnNativeSideHeader*)dst->side->data;
        hdr->native_bytes = side_bytes_before;
        hdr->record_count = records;
    }
    return 0;
}

static int asagiri_reserve(NvnAsagiriBuffer* out, size_t add) {
    if (add > (size_t)-1 - out->used) return 0;
    const size_t need = out->used + add;
    if (need <= out->cap) return 1;
    size_t cap = out->cap ? out->cap : OPLIST_MIN_CAPACITY;
    while (cap < need) {
        if (cap > (size_t)-1 / 2) { cap = need; break; }
        cap *= 2;
    }
    uint8_t* fresh = realloc(out->data, cap);
    if (!fresh) return 0;
    out->data = fresh;
    out->cap = cap;
    return 1;
}
static void asagiri_tex_bind_note(NvnAsagiriBuffer* out, size_t side_off) {
    out->has_texture_binds = 1;
    if (out->tex_bind_overflow || side_off > UINT32_MAX) {
        out->tex_bind_overflow = 1;
        return;
    }
    if (out->tex_bind_count == out->tex_bind_cap) {
        const size_t cur_cap = out->tex_bind_cap;
        if (cur_cap > UINT32_MAX / 2u || cur_cap > SIZE_MAX / 2u / sizeof *out->tex_bind_offsets) {
            out->tex_bind_overflow = 1;
            return;
        }
        const uint32_t next_cap = out->tex_bind_cap ? out->tex_bind_cap * 2u : 16u;
        uint32_t* fresh = realloc(out->tex_bind_offsets, (size_t)next_cap * sizeof *fresh);
        if (!fresh) {
            out->tex_bind_overflow = 1;
            return;
        }
        out->tex_bind_offsets = fresh;
        out->tex_bind_cap = next_cap;
    }
    out->tex_bind_offsets[out->tex_bind_count++] = (uint32_t)side_off;
}
static int asagiri_append(NvnAsagiriBuffer* out, uint32_t code, const void* raw, uint32_t raw_bytes,
                          const void* native, uint32_t native_bytes) {
    if ((raw_bytes && !raw) || (native_bytes && !native) || raw_bytes > UINT32_MAX - native_bytes) return 0;
    const uint32_t bytes = raw_bytes + native_bytes;
    const NvnAsagiriEntryHeader header = {code, bytes, raw_bytes, native_bytes};
    if (!asagiri_reserve(out, sizeof header + (size_t)bytes)) return 0;
    const size_t start = out->used;
    memcpy(out->data + start, &header, sizeof header);
    if (raw_bytes) memcpy(out->data + start + sizeof header, raw, raw_bytes);
    if (native_bytes) memcpy(out->data + start + sizeof header + raw_bytes, native, native_bytes);
    out->used = start + sizeof header + bytes;
    if (native_bytes && (code == NVN_OP_BIND_TEXTURE || code == NVN_OP_BIND_BUFFER)) out->has_bind_side = 1;
    if (code == NVN_OP_BIND_TEXTURE && native_bytes) {
        if (native_bytes != sizeof(NvnNativeBindTexture)) {
            out->has_texture_binds = 1;
            out->tex_bind_overflow = 1;
        } else {
            NvnNativeBindTexture bind;
            memcpy(&bind, native, sizeof bind);
            if (bind.resolved) asagiri_tex_bind_note(out, start + sizeof header + raw_bytes);
        }
    }
    out->ops++;
    return 1;
}

/* Synthetic Asagiri op payload headers (designer-asagiri-unit6-3, section 4). Both are followed by the NUL-padded
   UTF-8 name, so the raw payload stays 8-byte aligned. */
#define NVN_ASAGIRI_EFFECT_POINT_HEADER_BYTES 8u
#define NVN_ASAGIRI_BIND_TARGET_HEADER_BYTES  16u
typedef struct {
    uint32_t name_bytes, flags;
} NvnAsagiriEffectPointHeader;
typedef struct {
    uint64_t texture_address;
    uint32_t texture_generation, name_bytes;
} NvnAsagiriBindTargetHeader;
_Static_assert(sizeof(NvnAsagiriEffectPointHeader) == NVN_ASAGIRI_EFFECT_POINT_HEADER_BYTES,
               "the effect point payload header is 8 bytes");
_Static_assert(sizeof(NvnAsagiriBindTargetHeader) == NVN_ASAGIRI_BIND_TARGET_HEADER_BYTES,
               "the bind target payload header is 16 bytes");

/* 1 and the padded raw payload bytes for a name, else 0 (empty, or too long for the 32-bit length). */
static int asagiri_name_raw_bytes(uint32_t header_bytes, const char* name, uint32_t* out_raw_bytes) {
    if (!name || !out_raw_bytes) return 0;
    const size_t name_bytes = strlen(name);
    if (name_bytes == 0 || name_bytes > UINT32_MAX - header_bytes - (NVN_OP_ALIGN - 1u)) return 0;
    *out_raw_bytes = padded(header_bytes + (uint32_t)name_bytes);
    return 1;
}
/* Appends code with header then the name padded with NUL bytes, and native_bytes 0. 0 when out or name is NULL, the
   name is empty or too long, or memory is out (out is unchanged). */
static int asagiri_emit_named(NvnAsagiriBuffer* out, uint32_t code, const void* header, uint32_t header_bytes,
                              const char* name) {
    if (!out || !header) return 0;
    uint32_t raw_bytes = 0;
    if (!asagiri_name_raw_bytes(header_bytes, name, &raw_bytes)) return 0;
    uint8_t stack_payload[128];
    uint8_t* payload = raw_bytes <= sizeof stack_payload ? stack_payload : calloc(1, raw_bytes);
    if (!payload) return 0;
    if (payload == stack_payload) memset(stack_payload, 0, raw_bytes);
    memcpy(payload, header, header_bytes);
    memcpy(payload + header_bytes, name, strlen(name));
    const int ok = asagiri_append(out, code, payload, raw_bytes, NULL, 0u);
    if (payload != stack_payload) free(payload);
    return ok;
}
int nvn_asagiri_emit_effect_point(NvnAsagiriBuffer* out, const char* point_name) {
    if (!out || !point_name) return 0;
    const size_t name_bytes = strlen(point_name);
    if (name_bytes == 0 || name_bytes > UINT32_MAX - NVN_ASAGIRI_EFFECT_POINT_HEADER_BYTES - (NVN_OP_ALIGN - 1u))
        return 0;
    const NvnAsagiriEffectPointHeader header = {(uint32_t)name_bytes, 0u};
    return asagiri_emit_named(out, NVN_ASAGIRI_OP_EFFECT_POINT, &header, sizeof header, point_name);
}
int nvn_asagiri_emit_bind_target_name(NvnAsagiriBuffer* out, uint64_t texture_address, uint32_t texture_generation,
                                      const char* target_name) {
    if (!out || !target_name) return 0;
    const size_t name_bytes = strlen(target_name);
    if (name_bytes == 0 || name_bytes > UINT32_MAX - NVN_ASAGIRI_BIND_TARGET_HEADER_BYTES - (NVN_OP_ALIGN - 1u))
        return 0;
    const NvnAsagiriBindTargetHeader header = {texture_address, texture_generation, (uint32_t)name_bytes};
    return asagiri_emit_named(out, NVN_ASAGIRI_OP_BIND_TARGET_NAME, &header, sizeof header, target_name);
}

static void asagiri_report(const NvnAsagiriSerializer* ser, const char* what, uint64_t value) {
    if (ser->log) ser->log(ser->ctx, what, value);
}
static int asagiri_seg_push(NvnAsagiriSegSink* sink, const NvnAsagiriBuffer* pinned, uint64_t handle,
                            uint32_t scratch_idx, size_t offset, size_t length) {
    if (sink->count == sink->cap) {
        const size_t cur_cap = sink->cap;
        if (cur_cap > UINT32_MAX / 2u || cur_cap > SIZE_MAX / 2u / sizeof *sink->items) {
            sink->oom = 1;
            return 0;
        }
        const uint32_t next_cap = sink->cap ? sink->cap * 2u : 64u;
        NvnAsagiriWireSeg* next;
        if (sink->items == sink->stack_items) {
            next = malloc((size_t)next_cap * sizeof *next);
            if (next && sink->count) memcpy(next, sink->stack_items, (size_t)sink->count * sizeof *next);
        } else {
            next = realloc(sink->items, (size_t)next_cap * sizeof *next);
        }
        if (!next) {
            sink->oom = 1;
            return 0;
        }
        sink->items = next;
        sink->cap = next_cap;
    }
    sink->items[sink->count++] = (NvnAsagiriWireSeg){pinned, handle, scratch_idx, offset, length};
    return 1;
}
static int asagiri_list_at_segs(NvnAsagiriBuffer* out, const NvnOpList* list, const NvnNativeSide* side,
                                const NvnAsagiriSerializer* ser, uint32_t depth, uint32_t* ops_left,
                                NvnAsagiriSegSink* sink, size_t* seg_start) {
    const NvnNativeSide* valid_side = side;
    const NvnSideState state = side == list->side ? list->side_state : NVN_SIDE_UNCHECKED;
    if (valid_side && (state == NVN_SIDE_INVALID || (state == NVN_SIDE_UNCHECKED && !nvn_side_valid(side)))) {
        if (ser->stats) ser->stats->malformed_sides++;
        asagiri_report(ser, "side malformed", valid_side->bytes);
        valid_side = NULL;
    }
    size_t side_pos = NVN_SIDE_HEADER_BYTES;
    uint32_t side_ordinal = 0, side_bytes = 0;
    const void* side_block = NULL;
    int have_side = valid_side && nvn_side_next(valid_side, &side_pos, &side_ordinal, &side_block, &side_bytes);
    size_t pos = 0;
    uint32_t ordinal = 0;
    NvnOpHeader header;
    const void* payload;
    while (nvn_oplist_next(list, &pos, &header, &payload)) {
        if (*ops_left == 0) {
            if (ser->stats) ser->stats->budget_exhausted = 1;
            asagiri_report(ser, "op budget", NVN_ASAGIRI_OPS_BUDGET);
            return 1;
        }
        (*ops_left)--;
        while (have_side && side_ordinal < ordinal)
            have_side = nvn_side_next(valid_side, &side_pos, &side_ordinal, &side_block, &side_bytes);
        const int matched = have_side && side_ordinal == ordinal;
        if (header.code == NVN_OP_CALL) {
            if (!ser->store) return 0; /* a leaf prepared outside the list lock cannot follow a CALL */
            if (header.bytes != sizeof(NvnOpCall)) {
                if (ser->stats) ser->stats->bad_calls++;
                asagiri_report(ser, "call size", header.bytes);
            } else {
                NvnOpCall call;
                memcpy(&call, payload, sizeof call);
                const NvnOpList* target = nvn_list_find(ser->store, call.handle);
                if (!target) {
                    if (ser->stats) ser->stats->dead_calls++;
                    asagiri_report(ser, "call dead", call.handle);
                } else if (depth >= NVN_CALL_DEPTH_MAX) {
                    if (ser->stats) ser->stats->depth_skips++;
                    asagiri_report(ser, "call depth", call.handle);
                } else if (target->asagiri_flat_state == NVN_FLAT_READY && target->asagiri_flat.ops <= *ops_left) {
                    const NvnAsagiriBuffer* flat = &target->asagiri_flat;
                    if (!flat->used) {
                        out->ops += flat->ops;
                        *ops_left -= flat->ops;
                    } else if (sink && sink->allow_split && sink->pin_store && !flat->has_texture_binds &&
                               flat->used >= NVN_ASAGIRI_ZERO_COPY_MIN_BYTES &&
                               nvn_list_ref(sink->pin_store, call.handle)) {
                        if (out->used > *seg_start &&
                            !asagiri_seg_push(sink, NULL, 0, sink->scratch_idx, *seg_start, out->used - *seg_start)) {
                            nvn_list_unref(sink->pin_store, call.handle);
                            return 0;
                        }
                        if (!asagiri_seg_push(sink, flat, call.handle, UINT32_MAX, 0, flat->used)) {
                            nvn_list_unref(sink->pin_store, call.handle);
                            return 0;
                        }
                        *seg_start = out->used;
                        out->ops += flat->ops;
                        *ops_left -= flat->ops;
                    } else {
                        const size_t base = out->used;
                        if (!asagiri_reserve(out, flat->used)) return 0;
                        memcpy(out->data + base, flat->data, flat->used);
                        out->used = base + flat->used;
                        out->ops += flat->ops;
                        out->has_bind_side |= flat->has_bind_side;
                        if (flat->has_texture_binds) {
                            out->has_texture_binds = 1;
                            if (flat->tex_bind_overflow || !flat->tex_bind_offsets || base > UINT32_MAX) {
                                out->tex_bind_overflow = 1;
                            } else {
                                for (uint32_t k = 0; k < flat->tex_bind_count; k++) {
                                    if (flat->tex_bind_offsets[k] > UINT32_MAX - (uint32_t)base) {
                                        out->tex_bind_overflow = 1;
                                        break;
                                    }
                                    asagiri_tex_bind_note(out, base + flat->tex_bind_offsets[k]);
                                }
                            }
                        }
                        *ops_left -= flat->ops;
                    }
                } else if (!asagiri_list_at_segs(out, target, target->side, ser, depth + 1u, ops_left, sink,
                                                 seg_start)) {
                    return 0;
                }
            }
        } else if (!asagiri_append(out, header.code, payload, header.bytes, matched ? side_block : NULL,
                                   matched ? side_bytes : 0u)) {
            return 0;
        }
        if (matched)
            have_side = nvn_side_next(valid_side, &side_pos, &side_ordinal, &side_block, &side_bytes);
        ordinal++;
    }
    return 1;
}
int nvn_asagiri_serialize_list(NvnAsagiriBuffer* out, const NvnOpList* list, const NvnNativeSide* side,
                               const NvnAsagiriSerializer* ser) {
    if (!out || !list || !ser || !ser->store) return 0;
    out->used = 0;
    out->ops = 0;
    out->tex_bind_count = 0;
    out->has_bind_side = 0;
    out->has_texture_binds = 0;
    out->tex_bind_overflow = 0;
    uint32_t ops_left = NVN_ASAGIRI_OPS_BUDGET;
    return asagiri_list_at_segs(out, list, side, ser, 0u, &ops_left, NULL, NULL);
}
int nvn_asagiri_serialize_list_segs(NvnAsagiriBuffer* out, const NvnOpList* list, const NvnNativeSide* side,
                                    const NvnAsagiriSerializer* ser, NvnAsagiriSegSink* sink) {
    if (!out || !list || !ser || !ser->store || !sink) return 0;
    out->used = 0;
    out->ops = 0;
    out->tex_bind_count = 0;
    out->has_bind_side = 0;
    out->has_texture_binds = 0;
    out->tex_bind_overflow = 0;
    uint32_t ops_left = NVN_ASAGIRI_OPS_BUDGET;
    const uint32_t before = sink->count;
    size_t seg_start = 0;
    if (!asagiri_list_at_segs(out, list, side, ser, 0u, &ops_left, sink, &seg_start)) return 0;
    if (out->used > seg_start) {
        if (!asagiri_seg_push(sink, NULL, 0, sink->scratch_idx, seg_start, out->used - seg_start)) return 0;
    } else if (sink->count == before) {
        if (!asagiri_seg_push(sink, NULL, 0, sink->scratch_idx, 0, 0)) return 0;
    }
    return 1;
}
void nvn_asagiri_buffer_free(NvnAsagiriBuffer* buffer) {
    if (!buffer) return;
    free(buffer->data);
    free(buffer->tex_bind_offsets);
    *buffer = (NvnAsagiriBuffer){0};
}

static void validate_side(NvnOpList* list) {
    if (list->side_state == NVN_SIDE_UNCHECKED)
        list->side_state = !list->side || nvn_side_valid(list->side) ? NVN_SIDE_VALID : NVN_SIDE_INVALID;
}

void nvn_oplist_preserialize(NvnOpList* list) {
    if (!list || !g_nvn_asagiri_native || list->has_call || list->asagiri_flat_state != NVN_FLAT_NONE) return;
    validate_side(list);
    NvnAsagiriBuffer* flat = &list->asagiri_flat;
    nvn_asagiri_buffer_free(flat);
    list->asagiri_flat_state = NVN_FLAT_FAILED;
    if (list->side_state == NVN_SIDE_INVALID) return;
    if (list->ops > NVN_ASAGIRI_OPS_BUDGET) {
        list->asagiri_flat_state = NVN_FLAT_BUDGET;
        return;
    }
    if (list->ops) {
        /* The budget bounds the header expansion. The side buffer includes its own headers. */
        const size_t extra = sizeof(NvnAsagiriEntryHeader) - sizeof(NvnOpHeader);
        const size_t side = list->side ? list->side->bytes : 0;
        if (list->used > SIZE_MAX - side || list->ops > (SIZE_MAX - side - list->used) / extra) return;
        const size_t cap = list->used + list->ops * extra + side;
        if (!asagiri_reserve(flat, cap)) return;
        const NvnAsagiriSerializer ser = {0};
        uint32_t left = NVN_ASAGIRI_OPS_BUDGET;
        if (!asagiri_list_at_segs(flat, list, list->side, &ser, 0, &left, NULL, NULL) || flat->ops != list->ops) {
            nvn_asagiri_buffer_free(flat);
            return;
        }
    }
    list->asagiri_flat_state = NVN_FLAT_READY;
}

#define ASAGIRI_INSERT_MIN_CAPACITY 256u
/* Inserts insert at offset of dst's data. 1 on success; 0 on bad arguments or out of memory (dst is unchanged). */
int asagiri_insert_at(NvnAsagiriBuffer* dst, size_t offset, const NvnAsagiriBuffer* insert) {
    if (!dst || !insert || !insert->data || insert->used == 0 || offset > dst->used) return 0;
    if (insert->used > (size_t)-1 - dst->used) return 0;
    const size_t total = dst->used + insert->used;
    if (total > dst->cap) {
        size_t cap = dst->cap ? dst->cap : ASAGIRI_INSERT_MIN_CAPACITY;
        while (cap < total) {
            if (cap > (size_t)-1 / 2) { cap = total; break; }
            cap *= 2;
        }
        uint8_t* fresh = realloc(dst->data, cap);
        if (!fresh) return 0;
        dst->data = fresh;
        dst->cap = cap;
    }
    if (offset < dst->used)
        memmove(dst->data + offset + insert->used, dst->data + offset, dst->used - offset);
    memcpy(dst->data + offset, insert->data, insert->used);
    dst->used = total;
    dst->ops += insert->ops;
    return 1;
}

void nvn_oplist_free(NvnOpList* list) {
    nvn_asagiri_buffer_free(&list->asagiri_flat);
    free(list->data);
    free(list->marks); /* the only place marks go (publish moves them with the list) */
    nvn_side_free(list->side);
    *list = (NvnOpList){0};
}

static int store_reserve(NvnListStore* s) {
    if (s->free_count) return 1;
    if (s->count == s->cap) {
        uint32_t cap = s->cap ? s->cap * 2 : STORE_MIN_CAPACITY;
        if (cap > HANDLE_INDEX_LIMIT) return 0;
        NvnListSlot** fresh = realloc(s->slot, (size_t)cap * sizeof *fresh);
        if (!fresh) return 0;
        s->slot = fresh;
        s->cap = cap;
    }
    return 1;
}

static uint64_t make_handle(uint32_t index, uint32_t generation) {
    return (uint64_t)generation << 32 | (uint64_t)(index + 1) << 1;
}

static NvnListSlot* slot_of(const NvnListStore* s, uint64_t handle) {
    uint32_t low = (uint32_t)handle, generation = (uint32_t)(handle >> 32);
    if (!generation || (low & 1) || !low) return NULL;
    uint32_t index = (low >> 1) - 1;
    if (index >= s->count) return NULL;
    NvnListSlot* slot = s->slot[index];
    return slot->refs && slot->generation == generation ? slot : NULL;
}

/* Fold the already published children in replay order. A caller whose
   remaining depth is too small must use the bounded walk instead. */
static void summarize_calls(NvnListStore* store, NvnOpList* list) {
    size_t pos = 0;
    NvnOpHeader header;
    const void* payload;
    list->has_texture_pool = 0;
    while (nvn_oplist_next(list, &pos, &header, &payload)) {
        if (header.code == NVN_OP_SET_TEXTURE_POOL && header.bytes == sizeof(NvnOpPool)) {
            memcpy(&list->last_texture_pool, payload, sizeof list->last_texture_pool);
            list->has_texture_pool = 1;
        } else if (header.code == NVN_OP_CALL && header.bytes == sizeof(NvnOpCall)) {
            NvnOpCall call;
            memcpy(&call, payload, sizeof call);
            const NvnOpList* child = nvn_list_find(store, call.handle);
            if (!child) continue;
            if (child->call_depth >= NVN_CALL_DEPTH_MAX) {
                list->call_depth = NVN_CALL_DEPTH_MAX;
                continue;
            }
            if (child->call_depth >= list->call_depth) list->call_depth = child->call_depth + 1;
            if (child->has_texture_pool) {
                list->has_texture_pool = 1;
                list->last_texture_pool = child->last_texture_pool;
            }
        }
    }
}

uint64_t nvn_list_publish(NvnListStore* s, NvnOpList* list) {
    if (!store_reserve(s)) return 0;
    uint32_t index;
    if (s->free_count) {
        index = s->free_index[--s->free_count];
    } else {
        NvnListSlot* fresh = calloc(1, sizeof *fresh);
        if (!fresh) return 0;
        index = s->count++;
        s->slot[index] = fresh;
    }
    NvnListSlot* slot = s->slot[index];
    if (++s->next_generation == 0) s->next_generation = 1; /* generation 0 never names a list */
    slot->generation = s->next_generation;
    slot->refs = 1;
    slot->list = *list;
    validate_side(&slot->list);
    if (g_nvn_asagiri_native) {
        if (slot->list.has_call) summarize_calls(s, &slot->list);
        else nvn_oplist_preserialize(&slot->list);
    }
    *list = (NvnOpList){0};
    return make_handle(index, slot->generation);
}

const NvnOpList* nvn_list_find(const NvnListStore* s, uint64_t handle) {
    const NvnListSlot* slot = slot_of(s, handle);
    return slot ? &slot->list : NULL;
}

int nvn_list_ref(NvnListStore* s, uint64_t handle) {
    NvnListSlot* slot = slot_of(s, handle);
    if (!slot || slot->refs == UINT32_MAX) return 0;
    slot->refs++;
    return 1;
}

static int free_slot_remember(NvnListStore* s, uint32_t index) {
    if (s->free_count == s->free_cap) {
        uint32_t cap = s->free_cap ? s->free_cap * 2 : STORE_MIN_CAPACITY;
        uint32_t* fresh = realloc(s->free_index, (size_t)cap * sizeof *fresh);
        if (!fresh) return 0;
        s->free_index = fresh;
        s->free_cap = cap;
    }
    s->free_index[s->free_count++] = index;
    return 1;
}

/* one reference of the handle goes; the CALL targets of a freed list go on the stack, so a deep chain does not recurse */
void nvn_list_unref(NvnListStore* s, uint64_t handle) {
    const int fast = g_perf_nvn_unref != 0;
    uint64_t inline_stack[32];
    uint64_t* stack = fast ? inline_stack : NULL;
    size_t depth = 0, cap = fast ? 32u : 0u;
    for (;;) {
        NvnListSlot* slot = slot_of(s, handle);
        if (slot && --slot->refs == 0) {
            size_t pos = 0;
            NvnOpHeader header;
            const void* payload;
            const int marked = fast && nvn_oplist_marked(&slot->list);
            /* every op, or with its marks only the marked ones (each CALL among them, in list order) */
            for (uint32_t m = 0;;) {
                if (marked) {
                    if (m == slot->list.nmarks) break;
                    pos = slot->list.marks[m++];
                }
                if (!nvn_oplist_next(&slot->list, &pos, &header, &payload)) break;
                if (header.code != NVN_OP_CALL || header.bytes < sizeof(uint64_t)) continue;
                if (depth == cap) {
                    size_t grown = cap ? cap * 2 : 16;
                    uint64_t* fresh;
                    if (stack == inline_stack) {
                        fresh = malloc(grown * sizeof *fresh);
                        if (fresh) memcpy(fresh, inline_stack, depth * sizeof *fresh);
                    } else {
                        fresh = realloc(stack, grown * sizeof *fresh);
                    }
                    if (!fresh) {
                        s->leaked++;
                        continue;
                    }
                    stack = fresh;
                    cap = grown;
                }
                memcpy(&stack[depth++], payload, sizeof(uint64_t));
            }
            nvn_oplist_free(&slot->list);
            if (!free_slot_remember(s, ((uint32_t)handle >> 1) - 1)) {
                slot->refs = 1; /* the slot cannot be reused: it stays out of use and counts as leaked */
                s->leaked++;
            }
        }
        if (!depth) break;
        handle = stack[--depth];
    }
    if (stack != inline_stack) free(stack);
}

uint32_t nvn_list_live(const NvnListStore* s) {
    uint32_t live = 0;
    for (uint32_t i = 0; i < s->count; i++) live += s->slot[i]->refs != 0;
    return live;
}

void nvn_list_store_free(NvnListStore* s) {
    for (uint32_t i = 0; i < s->count; i++) {
        nvn_oplist_free(&s->slot[i]->list);
        free(s->slot[i]);
    }
    free(s->slot);
    free(s->free_index);
    *s = (NvnListStore){0};
}

int nvn_owner_claim(uint32_t* owner, uint32_t self) {
    if (!self) return 0;
    uint32_t expected = 0;
    return __atomic_compare_exchange_n(owner, &expected, self, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) ? 1 : 0;
}

void nvn_owner_release(uint32_t* owner) { __atomic_store_n(owner, 0, __ATOMIC_RELEASE); }

const char* const nvn_op_code_names[NVN_OP_COUNT] = {
    "NONE",          "SET_TEXTURE_POOL", "SET_SAMPLER_POOL",  "SET_RENDER_TARGETS", "SET_VIEWPORT",
    "SET_SCISSOR",   "CLEAR_COLOR",      "BARRIER",           "CALL",               "SET_STENCIL",
    "SET_BLEND_COLOR", "SET_ALPHA_REF",  "BIND_TEXTURE",      "BIND_BUFFER",        "BIND_STATE",
    "DRAW",          "DISPATCH",         "BIND_PROGRAM",      "SET_RASTER",         "BIND_VERTEX_ATTRIB",
    "BIND_VERTEX_STREAM", "SET_DEPTH_RANGE", "CLEAR_DEPTH_STENCIL", "CLEAR_TEXTURE", "COPY_TEXTURE",
    "REPORT_COUNTER", "BIND_IMAGE",      "RESET_COUNTER",     "TRANSFORM_FEEDBACK", "SIGNAL_EVENT",
    "WAIT_EVENT",    "REPORT_VALUE",     "FENCE_SYNC",        "WAIT_SYNC",          "COPY_BUFFER",
    "CLEAR_BUFFER",  "UPDATE_UNIFORM",   "COPY_BUFFER_TEXTURE", "DOWNSAMPLE"
};

const char* nvn_op_code_name(NvnOpCode code) {
    if ((unsigned)code >= NVN_OP_COUNT) return "?";
    return nvn_op_code_names[code];
}
