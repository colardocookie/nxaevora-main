/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/nvn/nvn_objtab.h"
#include <stdlib.h>

#define OBJTAB_MIN_CAPACITY 256u
#define OBJTAB_MAX_LOAD_NUM 3u /* grow when used slots pass 3/4 of the capacity */
#define OBJTAB_MAX_LOAD_DEN 4u

static uint32_t hash_addr(uint64_t addr, uint32_t mask) {
    return (uint32_t)(((addr >> 2) * 0x9E3779B97F4A7C15ull) >> 32) & mask;
}

/* the slot that holds addr (live or removed), or NULL */
static NvnObj* probe(const NvnObjTab* t, uint64_t addr) {
    if (!t->capacity) return NULL;
    uint32_t mask = t->capacity - 1;
    for (uint32_t n = 0, i = hash_addr(addr, mask); n < t->capacity; n++, i = (i + 1) & mask) {
        if (t->slot[i].addr == addr) return &t->slot[i];
        if (!t->slot[i].addr) return NULL;
    }
    return NULL;
}

/* rebuilds the table with room for more records; removed ones are dropped. 0 when out of memory */
static int grow(NvnObjTab* t) {
    uint32_t live = 0, cap = t->capacity ? t->capacity : OBJTAB_MIN_CAPACITY;
    for (uint32_t i = 0; i < t->capacity; i++) live += t->slot[i].addr && t->slot[i].kind != NVN_OBJ_NONE;
    while (live + 1 > cap / 2) cap *= 2; /* at most half full after the rebuild */
    NvnObj* fresh = calloc(cap, sizeof *fresh);
    if (!fresh) return 0;
    for (uint32_t i = 0; i < t->capacity; i++) {
        NvnObj* o = &t->slot[i];
        if (!o->addr) continue;
        if (o->kind == NVN_OBJ_NONE) continue; /* its data was freed at the removal */
        uint32_t mask = cap - 1, j = hash_addr(o->addr, mask);
        while (fresh[j].addr) j = (j + 1) & mask;
        fresh[j] = *o;
    }
    free(t->slot);
    t->slot = fresh;
    t->capacity = cap;
    t->used = live;
    return 1;
}

void nvn_objtab_free(NvnObjTab* t) {
    if (t->hooks.release) t->hooks.release(t->hooks.ctx);
    for (uint32_t i = 0; i < t->capacity; i++) free(t->slot[i].data);
    free(t->slot);
    t->slot = NULL;
    t->capacity = t->used = 0;
    __atomic_fetch_add(&t->epoch, 1u, __ATOMIC_RELAXED);
}

NvnObj* nvn_objtab_find(const NvnObjTab* t, uint64_t addr) {
    NvnObj* o = addr ? probe(t, addr) : NULL;
    return o && o->kind != NVN_OBJ_NONE ? o : NULL;
}

/* a fresh non-zero native epoch; 0 is never one (skip it on wrap) */
static uint32_t take_native_epoch(NvnObjTab* t) {
    if (++t->next_native_epoch == 0) t->next_native_epoch = 1;
    return t->next_native_epoch;
}

NvnObj* nvn_objtab_put(NvnObjTab* t, uint64_t addr, NvnObjKind kind, size_t size) {
    if (!addr || kind == NVN_OBJ_NONE) return NULL;
    void* data = calloc(1, size ? size : 1);
    if (!data) return NULL;
    NvnObj* o = probe(t, addr);
    if (!o) {
        if (!t->capacity || (t->used + 1) * OBJTAB_MAX_LOAD_DEN > t->capacity * OBJTAB_MAX_LOAD_NUM) {
            if (!grow(t)) {
                free(data);
                return NULL;
            }
        }
        uint32_t mask = t->capacity - 1, i = hash_addr(addr, mask);
        while (t->slot[i].addr) i = (i + 1) & mask;
        o = &t->slot[i];
        o->addr = addr;
        t->used++;
    }
    const uint32_t prev_kind = o->kind;
    if (prev_kind != NVN_OBJ_NONE && t->hooks.forget) t->hooks.forget(t->hooks.ctx, addr, prev_kind, o->data);
    free(o->data);
    o->data = data;
    o->kind = kind;
    o->generation = ++t->next_generation;
    o->native_epoch = take_native_epoch(t);
    o->native_finalized = 0;
    __atomic_fetch_add(&t->epoch, 1u, __ATOMIC_RELAXED);
    if (prev_kind == NVN_OBJ_TEXTURE || kind == NVN_OBJ_TEXTURE)
        __atomic_fetch_add(&t->tex_epoch, 1u, __ATOMIC_RELEASE);
    return o;
}

int nvn_objtab_remove(NvnObjTab* t, uint64_t addr) {
    NvnObj* o = nvn_objtab_find(t, addr);
    if (!o) return 0;
    const uint32_t prev_kind = o->kind;
    if (t->hooks.forget) t->hooks.forget(t->hooks.ctx, addr, prev_kind, o->data);
    free(o->data);
    o->data = NULL;
    o->kind = NVN_OBJ_NONE;
    o->native_finalized = 1;
    o->generation = ++t->next_generation; /* a recorded handle to the removed record no longer matches */
    __atomic_fetch_add(&t->epoch, 1u, __ATOMIC_RELAXED);
    if (prev_kind == NVN_OBJ_TEXTURE) __atomic_fetch_add(&t->tex_epoch, 1u, __ATOMIC_RELEASE);
    return 1;
}

int nvn_objtab_valid(const NvnObjTab* t, uint64_t addr, uint32_t generation) {
    NvnObj* o = nvn_objtab_find(t, addr);
    return o && o->generation == generation;
}

int nvn_objtab_native_valid(const NvnObjTab* t, uint64_t addr, NvnObjKind kind, uint32_t epoch) {
    if (!epoch) return 0;
    NvnObj* o = nvn_objtab_find(t, addr);
    return o && o->kind == (uint32_t)kind && !o->native_finalized && o->native_epoch == epoch;
}

/* 1 when memory_pool names a live memory pool record of this generation with data */
static int objtab_memory_pool_live(const NvnObjTab* t, uint64_t memory_pool, uint32_t memory_pool_generation) {
    if (!memory_pool_generation) return 0;
    const NvnObj* mp = nvn_objtab_find(t, memory_pool);
    return mp && mp->kind == (uint32_t)NVN_OBJ_MEMORY_POOL && mp->generation == memory_pool_generation &&
           mp->data != NULL;
}

int nvn_objtab_native_bind_buffer_valid(const NvnObjTab* t, uint64_t buffer, uint32_t epoch, uint32_t resolved,
                                        uint64_t pool, uint32_t pool_generation) {
    if (!t || !resolved || !nvn_objtab_native_valid(t, buffer, NVN_OBJ_BUFFER, epoch)) return 0;
    const NvnObj* p = nvn_objtab_find(t, pool);
    return p && p->kind == (uint32_t)NVN_OBJ_MEMORY_POOL && p->generation == pool_generation && p->data != NULL;
}

int nvn_objtab_native_bind_texture_valid(const NvnObjTab* t, uint64_t texture, uint32_t epoch, uint32_t resolved,
                                         uint64_t memory_pool, uint32_t memory_pool_generation) {
    if (!t || !resolved || !nvn_objtab_native_valid(t, texture, NVN_OBJ_TEXTURE, epoch)) return 0;
    return objtab_memory_pool_live(t, memory_pool, memory_pool_generation);
}

int nvn_objtab_native_descriptor_pool_valid(const NvnObjTab* t, uint64_t pool, NvnObjKind kind, uint32_t epoch,
                                            uint64_t memory_pool, uint32_t memory_pool_generation) {
    if (!t || !epoch || !nvn_objtab_native_valid(t, pool, kind, epoch)) return 0;
    return objtab_memory_pool_live(t, memory_pool, memory_pool_generation);
}

int nvn_objtab_native_reinit(NvnObjTab* t, uint64_t addr, NvnObjKind kind) {
    NvnObj* o = nvn_objtab_find(t, addr);
    if (!o || o->kind != (uint32_t)kind) return 0;
    o->native_epoch = take_native_epoch(t);
    o->native_finalized = 0;
    __atomic_fetch_add(&t->epoch, 1u, __ATOMIC_RELAXED);
    if (kind == NVN_OBJ_TEXTURE) __atomic_fetch_add(&t->tex_epoch, 1u, __ATOMIC_RELEASE);
    return 1;
}

int nvn_objtab_native_finalize(NvnObjTab* t, uint64_t addr, NvnObjKind kind) {
    NvnObj* o = nvn_objtab_find(t, addr);
    if (!o || o->kind != (uint32_t)kind || o->native_finalized) return 0;
    o->native_finalized = 1;
    __atomic_fetch_add(&t->epoch, 1u, __ATOMIC_RELAXED);
    if (kind == NVN_OBJ_TEXTURE) __atomic_fetch_add(&t->tex_epoch, 1u, __ATOMIC_RELEASE);
    return 1;
}

uint32_t nvn_objtab_count(const NvnObjTab* t, NvnObjKind kind) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < t->capacity; i++) n += t->slot[i].addr && t->slot[i].kind == (uint32_t)kind;
    return n;
}

int g_nvn_asagiri_live, g_nvn_gt_profile_on;
static uint64_t g_nvn_gt_cmd_ns, g_nvn_gt_end_ns, g_nvn_gt_state_ns, g_nvn_gt_calls;

void nvn_gt_profile_set(int on) {
    __atomic_store_n(&g_nvn_gt_profile_on, on ? 1 : 0, __ATOMIC_RELEASE);
    if (!on) {
        __atomic_store_n(&g_nvn_gt_cmd_ns, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&g_nvn_gt_end_ns, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&g_nvn_gt_state_ns, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&g_nvn_gt_calls, 0, __ATOMIC_RELAXED);
    }
}
void nvn_gt_profile_take(NvnGtProfile* out) {
    if (!out) return;
    out->cmd_ns = __atomic_exchange_n(&g_nvn_gt_cmd_ns, 0, __ATOMIC_RELAXED);
    out->end_ns = __atomic_exchange_n(&g_nvn_gt_end_ns, 0, __ATOMIC_RELAXED);
    out->state_ns = __atomic_exchange_n(&g_nvn_gt_state_ns, 0, __ATOMIC_RELAXED);
    out->calls = __atomic_exchange_n(&g_nvn_gt_calls, 0, __ATOMIC_RELAXED);
}
void nvn_gt_profile_add_cmd_ns(uint64_t ns) { __atomic_fetch_add(&g_nvn_gt_cmd_ns, ns, __ATOMIC_RELAXED); }
void nvn_gt_profile_add_end_ns(uint64_t ns) { __atomic_fetch_add(&g_nvn_gt_end_ns, ns, __ATOMIC_RELAXED); }
void nvn_gt_profile_add_state_ns(uint64_t ns) { __atomic_fetch_add(&g_nvn_gt_state_ns, ns, __ATOMIC_RELAXED); }
void nvn_gt_profile_add_call(void) { __atomic_fetch_add(&g_nvn_gt_calls, 1u, __ATOMIC_RELAXED); }
