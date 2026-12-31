/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri renderer instance: created at the end of vkr_start and destroyed at exit, and the engine side of the
   frame submission path. The remaining callbacks are stubs until later units. */
#include "nx/gpu/nvn/nvn_asagiri.h"

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "nx/gpu/gpu.h"
#include "nx/gpu/nvn/nvn_native.h"
#include "nx/gpu/vk/asagiri_effects.h"
#include "nx/gpu/vk/vfog.h"
#include "nx/gpu/vk/vfog_math.h"
#include "nx/gpu/vk/vk.h"
#include "nx/gpu/nvn/asagiri_memory.h"
#include "nx/hle/services/nvdrv.h"
#include "nx/memory/mem.h"
#include "nx/memory/own.h"
#include "nx/runtime/platform/log.h"

extern int g_nvn_asagiri_native; /* defined in nvn_cmdlist.c, set from SNX_ARCEUS_ASAGIRI_NATIVE */

/* Overridable so the timeout test does not wait the full bound. */
#ifndef NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT
#define NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT 10000
#endif
#ifndef NVN_ASAGIRI_SHUTDOWN_WAIT_MS
#define NVN_ASAGIRI_SHUTDOWN_WAIT_MS 1
#endif
#ifndef NVN_ASAGIRI_SHUTDOWN_WAIT_NS
#define NVN_ASAGIRI_SHUTDOWN_WAIT_NS 100000
#endif

#define ASAGIRI_SWIZZLE_COUNT 4u
#define ASAGIRI_PROGRAM_STAGE_SLOTS 6u
#define ASAGIRI_COMPUTE_BLOCK_AXES 3u
#define ASAGIRI_RESERVED_BYTES 3u
/* SH_CODE of vk/pipeline.c: the code window that one shader translation reads. */
#define ASAGIRI_SHADER_CODE_BYTES 0x20000u
#define ASAGIRI_SHADER_CBUF_SLOTS 18u
#define ASAGIRI_SHADER_GBUF_SLOTS 16u
#define ASAGIRI_SHADER_IMAGE_SLOTS 8u
/* Above the sum of all entry sources: 18 CB, 16 SSBO, 64 TEX, 8 IMG and 4 AUX. */
#define ASAGIRI_BINDING_ENTRY_MAX 128u
#define ASAGIRI_STAGE_INVALID (-1)
#define ASAGIRI_BINDING_CB 0u
#define ASAGIRI_BINDING_SSBO 1u
#define ASAGIRI_BINDING_TEX 2u
#define ASAGIRI_BINDING_IMG 3u
#define ASAGIRI_BINDING_AUX 4u

/* Object descriptor and binding layout types are defined in <asagiri/asagiri.h> (interface v4). */

_Static_assert(sizeof(asagiri_texture_desc) == 120u && _Alignof(asagiri_texture_desc) == 8u,
               "asagiri_texture_desc is 120 bytes, aligned 8");
_Static_assert(sizeof(asagiri_pool_desc) == 64u && _Alignof(asagiri_pool_desc) == 8u,
               "asagiri_pool_desc is 64 bytes, aligned 8");
_Static_assert(sizeof(asagiri_program_desc) == 104u && _Alignof(asagiri_program_desc) == 8u,
               "asagiri_program_desc is 104 bytes, aligned 8");
_Static_assert(sizeof(asagiri_event_desc) == 40u && _Alignof(asagiri_event_desc) == 8u,
               "asagiri_event_desc is 40 bytes, aligned 8");
_Static_assert(sizeof(asagiri_sync_desc) == 32u && _Alignof(asagiri_sync_desc) == 8u,
               "asagiri_sync_desc is 32 bytes, aligned 8");
_Static_assert(sizeof(asagiri_binding_layout) == 32u && _Alignof(asagiri_binding_layout) == 4u,
               "asagiri_binding_layout is 32 bytes, aligned 4");
_Static_assert(sizeof(asagiri_binding_entry) == 32u && _Alignof(asagiri_binding_entry) == 4u,
               "asagiri_binding_entry is 32 bytes, aligned 4");
_Static_assert(ASAGIRI_PROGRAM_STAGE_SLOTS == NVN_PROGRAM_STAGES, "the program descriptor has every NVN stage");

/* Descriptor addresses stay stable until the submission completes. */
#define ASAGIRI_OBJECT_ARENA_CHUNK_BYTES 4096u
typedef struct AsagiriArenaChunk {
    struct AsagiriArenaChunk* next;
    size_t used, cap;
    _Alignas(8) uint8_t data[];
} AsagiriArenaChunk;

static AsagiriArenaChunk* asagiri_arena_chunk_new(size_t bytes) {
    const size_t cap = bytes > ASAGIRI_OBJECT_ARENA_CHUNK_BYTES ? bytes : ASAGIRI_OBJECT_ARENA_CHUNK_BYTES;
    if (cap > SIZE_MAX - sizeof(AsagiriArenaChunk)) return NULL;
    AsagiriArenaChunk* chunk = malloc(sizeof *chunk + cap);
    if (chunk) *chunk = (AsagiriArenaChunk){.cap = cap};
    return chunk;
}

static void asagiri_arena_free(AsagiriArenaChunk* chunk) {
    while (chunk) {
        AsagiriArenaChunk* next = chunk->next;
        free(chunk);
        chunk = next;
    }
}

typedef struct AsagiriInFlight {
    uint64_t sync_token;
    VkFence fence;
    AsagiriArenaChunk* arena;
    uint8_t submitted_to_queue;
    struct AsagiriInFlight* next;
} AsagiriInFlight;

/* A frame whose frame_done wakes the GPU-thread present; keyed by frame_number because submission_done removes the
   AsagiriInFlight entry first. */
typedef struct AsagiriPendingPresent {
    uint64_t frame_number;
    uint8_t done;
    struct AsagiriPendingPresent* next;
} AsagiriPendingPresent;

static asagiri* g_asagiri_instance;
static int g_asagiri_active;
static asagiri* asagiri_instance_load(void) { return __atomic_load_n(&g_asagiri_instance, __ATOMIC_ACQUIRE); }
static void asagiri_instance_store(asagiri* instance) {
    __atomic_store_n(&g_asagiri_instance, instance, __ATOMIC_RELEASE);
}
static int asagiri_active_load(void) { return __atomic_load_n(&g_asagiri_active, __ATOMIC_ACQUIRE); }
static void asagiri_active_store(int active) { __atomic_store_n(&g_asagiri_active, active, __ATOMIC_RELEASE); }
static int g_asagiri_fallen_back; /* atomic: 1 after an unsupported submission or serialization failure */
static int g_asagiri_shutting_down; /* atomic: 1 from shutdown until the instance is destroyed */
static int g_asagiri_active_calls; /* atomic: calls between admission and return */
static AsagiriInFlight* g_asagiri_in_flight;
static AsagiriInFlight* g_asagiri_current_submission; /* the submission that runs submission_submit on this thread */
static PMutex g_asagiri_in_flight_lock = PMUTEX_INIT;
static uint64_t g_asagiri_sync_token; /* in-flight lock */
static uint64_t g_asagiri_frame_number; /* GPU thread only */
static uint64_t g_asagiri_last_present_frame; /* GPU thread only: frame_number of the last accepted frame */
static AsagiriPendingPresent* g_asagiri_pending_presents; /* in-flight lock */
static PCond g_asagiri_present_cv;
static int g_asagiri_present_cv_ready;

/* The shader cache: SPIR-V words and binding layout per (program, generation, stage), valid until removal. */
typedef struct AsagiriShaderEntry {
    struct AsagiriShaderEntry* next;
    uint64_t retire_after_token;
    uint64_t program_address;
    uint64_t generation;
    uint32_t stage;
    uint32_t* spirv_words;
    size_t spirv_word_count;
    void* binding_layout;
    size_t binding_layout_size;
} AsagiriShaderEntry;

#define ASAGIRI_SHADER_CACHE_MIN_CAP 64u
enum { ASAGIRI_SHADER_SLOT_EMPTY, ASAGIRI_SHADER_SLOT_OCCUPIED, ASAGIRI_SHADER_SLOT_TOMBSTONE };
typedef struct {
    uint8_t state;
    AsagiriShaderEntry* entry;
} AsagiriShaderSlot;

typedef struct {
    AsagiriShaderSlot* slots;
    size_t cap, count, tombstones;
} AsagiriShaderTable;
static AsagiriShaderTable g_asagiri_shader_tab;
static AsagiriShaderEntry* g_asagiri_retired_shaders; /* in-flight lock */
static PMutex g_asagiri_shader_lock = PMUTEX_INIT;

/* Gives an active submission a short time to finish. */
static void asagiri_shutdown_wait_step(void) {
#if defined(_WIN32)
    Sleep(NVN_ASAGIRI_SHUTDOWN_WAIT_MS);
#else
    const struct timespec pause = {.tv_sec = 0, .tv_nsec = NVN_ASAGIRI_SHUTDOWN_WAIT_NS};
    const int result = nanosleep(&pause, NULL);
    (void)result;
#endif
}

static uint64_t asagiri_in_flight_add(AsagiriInFlight* entry) {
    pm_lock(&g_asagiri_in_flight_lock);
    const uint64_t token = ++g_asagiri_sync_token;
    entry->sync_token = token;
    entry->next = g_asagiri_in_flight;
    g_asagiri_in_flight = entry;
    pm_unlock(&g_asagiri_in_flight_lock);
    return token;
}

/* Caller holds g_asagiri_in_flight_lock. */
static AsagiriInFlight* asagiri_in_flight_find_locked(uint64_t token) {
    for (AsagiriInFlight* e = g_asagiri_in_flight; e; e = e->next)
        if (e->sync_token == token) return e;
    return NULL;
}

#define ASAGIRI_SCRATCH_BUFFER_KEEP_MAX (4u * 1024u * 1024u)
#define ASAGIRI_SCRATCH_SLOTS_KEEP_MAX 64u
#define ASAGIRI_FENCE_POOL_MAX 16u

typedef struct {
    NvnAsagiriBuffer* buffers;
    asagiri_command_list* cmd_lists;
    uint32_t cap;
} AsagiriSubmitScratch;

/* The in-flight lock protects the idle scratch and fences. A submitter owns its scratch until submit returns. */
static AsagiriSubmitScratch g_asagiri_scratch;
static VkFence g_asagiri_fence_pool[ASAGIRI_FENCE_POOL_MAX];
static uint32_t g_asagiri_fence_pool_count;

static void asagiri_scratch_free(AsagiriSubmitScratch* s) {
    for (uint32_t i = 0; i < s->cap; i++) nvn_asagiri_buffer_free(&s->buffers[i]);
    free(s->buffers);
    free(s->cmd_lists);
    *s = (AsagiriSubmitScratch){0};
}

static void asagiri_scratch_put(AsagiriSubmitScratch* s) {
    if (s->cap <= ASAGIRI_SCRATCH_SLOTS_KEEP_MAX) {
        for (uint32_t i = 0; i < s->cap; i++)
            if (s->buffers[i].cap > ASAGIRI_SCRATCH_BUFFER_KEEP_MAX) nvn_asagiri_buffer_free(&s->buffers[i]);
        pm_lock(&g_asagiri_in_flight_lock);
        if (!g_asagiri_scratch.cap && !__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) {
            g_asagiri_scratch = *s;
            *s = (AsagiriSubmitScratch){0};
        }
        pm_unlock(&g_asagiri_in_flight_lock);
    }
    if (s->cap) asagiri_scratch_free(s);
}

static int asagiri_scratch_take(uint32_t count, AsagiriSubmitScratch* out) {
    pm_lock(&g_asagiri_in_flight_lock);
    *out = g_asagiri_scratch;
    g_asagiri_scratch = (AsagiriSubmitScratch){0};
    pm_unlock(&g_asagiri_in_flight_lock);
    if (count <= out->cap) return 1;

    /* Keep the old arrays intact until both allocations succeed. Only the buffer storage carries over. */
    NvnAsagiriBuffer* buffers = calloc(count, sizeof *buffers);
    asagiri_command_list* lists = calloc(count, sizeof *lists);
    if (!buffers || !lists) {
        free(buffers);
        free(lists);
        asagiri_scratch_put(out);
        return 0;
    }
    if (out->cap) memcpy(buffers, out->buffers, out->cap * sizeof *buffers);
    free(out->buffers);
    free(out->cmd_lists);
    *out = (AsagiriSubmitScratch){buffers, lists, count};
    return 1;
}

static VkResult asagiri_fence_acquire(VkFence* out) {
    pm_lock(&g_asagiri_in_flight_lock);
    VkFence fence = g_asagiri_fence_pool_count ? g_asagiri_fence_pool[--g_asagiri_fence_pool_count] : VK_NULL_HANDLE;
    pm_unlock(&g_asagiri_in_flight_lock);
    if (!fence) {
        const VkFenceCreateInfo info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        return vkCreateFence(g_vk.dev, &info, NULL, out);
    }
    const VkResult result = vkResetFences(g_vk.dev, 1, &fence);
    if (result == VK_SUCCESS) *out = fence;
    else vkDestroyFence(g_vk.dev, fence, NULL);
    return result;
}

/* Waits for a fence. Returns the wait result. */
static VkResult asagiri_fence_wait(VkFence fence) {
    if (!fence || !g_vk.dev) return VK_ERROR_UNKNOWN;
    return vkWaitForFences(g_vk.dev, 1, &fence, VK_TRUE, UINT64_MAX);
}

/* 1 when the wait result confirms that the GPU no longer uses the submission. */
static int asagiri_fence_complete(VkResult result) {
    return result == VK_SUCCESS || result == VK_ERROR_DEVICE_LOST;
}

static void asagiri_fence_release(VkFence fence, int reusable) {
    if (!fence || !g_vk.dev) return;
    if (reusable) {
        pm_lock(&g_asagiri_in_flight_lock);
        if (g_asagiri_fence_pool_count < ASAGIRI_FENCE_POOL_MAX &&
            !__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) {
            g_asagiri_fence_pool[g_asagiri_fence_pool_count++] = fence;
            pm_unlock(&g_asagiri_in_flight_lock);
            return;
        }
        pm_unlock(&g_asagiri_in_flight_lock);
    } else {
        /* A failed renderer call can still have queued commands. Wait before destroying their fence. */
        const VkResult result = asagiri_fence_wait(fence);
        if (!asagiri_fence_complete(result)) {
            WARN("asagiri: cannot confirm completion of failed submit, retaining fence (result %d)\n", (int)result);
            return;
        }
    }
    vkDestroyFence(g_vk.dev, fence, NULL);
}

/* Caller holds g_asagiri_in_flight_lock. Removes the entry and frees it, returning its fence. */
static VkFence asagiri_in_flight_take(uint64_t sync_token, int* queued) {
    AsagiriInFlight** link = &g_asagiri_in_flight;
    while (*link) {
        AsagiriInFlight* entry = *link;
        if (entry->sync_token == sync_token) {
            *link = entry->next;
            if (g_asagiri_current_submission == entry) g_asagiri_current_submission = NULL;
            const VkFence fence = entry->fence;
            if (queued) *queued = entry->submitted_to_queue;
            asagiri_arena_free(entry->arena);
            free(entry);
            return fence;
        }
        link = &entry->next;
    }
    return VK_NULL_HANDLE;
}

/* Caller holds g_asagiri_in_flight_lock. */
static AsagiriPendingPresent* asagiri_present_find_locked(uint64_t frame_number) {
    for (AsagiriPendingPresent* e = g_asagiri_pending_presents; e; e = e->next)
        if (e->frame_number == frame_number) return e;
    return NULL;
}

/* Caller holds g_asagiri_in_flight_lock. Removes and frees the entry, returning 1 when frame_done reported it. */
static int asagiri_present_take_locked(uint64_t frame_number) {
    AsagiriPendingPresent** link = &g_asagiri_pending_presents;
    while (*link) {
        AsagiriPendingPresent* e = *link;
        if (e->frame_number == frame_number) {
            *link = e->next;
            const int done = e->done != 0;
            free(e);
            return done;
        }
        link = &e->next;
    }
    return 0;
}

/* Waits until frame_done reported frame_number, or shutdown started. Returns 1 when it completed before shutdown. */
static int asagiri_present_wait(uint64_t frame_number) {
    pm_lock(&g_asagiri_in_flight_lock);
    AsagiriPendingPresent* entry = asagiri_present_find_locked(frame_number);
    while (entry) {
        if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) break;
        if (entry->done) break;
        pc_wait(&g_asagiri_present_cv, &g_asagiri_in_flight_lock, -1);
        entry = asagiri_present_find_locked(frame_number);
    }
    const int shutting_down = __atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST);
    const int done = entry && !shutting_down && entry->done;
    if (entry) asagiri_present_take_locked(frame_number);
    pm_unlock(&g_asagiri_in_flight_lock);
    return done;
}

/* Under vk_lock: drops the Asagiri-owned entries in [cpu, cpu + length); other owners stay.
   Returns bit 0 when a non-Asagiri entry overlaps and bit 1 when an Asagiri entry was dropped. */
static int asagiri_own_drop_asagiri_locked(uint64_t cpu, uint64_t length) {
    OwnRange own[64];
    uint64_t cursor = cpu, remaining = length;
    int seen = 0;
    while (remaining) {
        const uint32_t n = own_lookup(cursor, remaining, own, 64);
        if (!n) break;
        const uint32_t limit = n < 64 ? n : 64;
        uint64_t next = cursor;
        for (uint32_t i = 0; i < limit; i++) {
            if (own[i].res == &g_asagiri_own_res) {
                own_drop(own[i].addr, own[i].size);
                seen |= 2;
            } else {
                seen |= 1;
                if (own[i].addr + own[i].size > next) next = own[i].addr + own[i].size;
            }
        }
        if (next > cursor) {
            remaining -= next - cursor;
            cursor = next;
        }
    }
    return seen;
}

/* Under vk_lock: 1 when an Asagiri-owned entry overlaps [cpu, cpu + length). */
static int asagiri_own_has_asagiri_locked(uint64_t cpu, uint64_t length) {
    OwnRange own[64];
    uint64_t cursor = cpu, remaining = length;
    while (remaining) {
        const uint32_t n = own_lookup(cursor, remaining, own, 64);
        if (!n) return 0;
        const uint32_t limit = n < 64 ? n : 64;
        uint64_t next = cursor;
        for (uint32_t i = 0; i < limit; i++) {
            if (own[i].res == &g_asagiri_own_res) return 1;
            if (own[i].addr + own[i].size > next) next = own[i].addr + own[i].size;
        }
        if (next <= cursor) return 0;
        remaining -= next - cursor;
        cursor = next;
    }
    return 0;
}

static void* asagiri_cb_memory_find(void* user_data, uint64_t address, uint64_t length) {
    (void)user_data;
    if (address == 0 || length == 0 || address > UINT64_MAX - length) return NULL;
    u8* mirror = NULL;
    if (vk_own_asagiri_mirror(address, length, &mirror)) return mirror;
    return gmem_ptr_untracked(address, length);
}

/* Returns the first mapped run of [address, address + max_length) and its length, or NULL with length 0. */
static void* asagiri_cb_memory_find_run(void* user_data, uint64_t address, uint64_t max_length, uint64_t* out_length) {
    (void)user_data;
    if (!out_length) {
        WARN("asagiri: memory_find_run refused: out_length is NULL\n");
        return NULL;
    }
    if (address == 0 || max_length == 0 || address > UINT64_MAX - max_length) {
        *out_length = 0;
        WARN("asagiri: memory_find_run refused: address=%llx length=%llx\n", (unsigned long long)address,
             (unsigned long long)max_length);
        return NULL;
    }
    u8* mirror = NULL;
    if (vk_own_asagiri_mirror(address, max_length, &mirror)) {
        if (mirror) {
            *out_length = max_length;
            return mirror;
        }
        const uint64_t remain = vk_own_asagiri_mirror_remaining(address);
        if (remain) {
            if (!vk_own_asagiri_mirror(address, remain, &mirror)) mirror = NULL;
            *out_length = mirror ? remain : 0;
            return mirror;
        }
        *out_length = 0;
        return NULL;
    }
    uint64_t cpu = 0;
    const uint64_t run = gmmu_run(address, max_length, &cpu);
    if (run == 0) {
        *out_length = 0;
        return NULL;
    }
    if (__atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE)) {
        int seen = 0;
        if (!vk_own_land_active()) {
            vk_lock();
            seen = asagiri_own_drop_asagiri_locked(cpu, run);
            vk_unlock();
        }
        if (seen != 2) own_acquire(cpu, run);
    }
    *out_length = run;
    return GP(cpu);
}

/* Caller holds the object lock. */
static const char* asagiri_copy_texture(const NvnTexture* texture, asagiri_texture_desc* out) {
    if (!texture || !out) return "the texture record is missing";
    *out = (asagiri_texture_desc){0};
    out->size = (uint32_t)sizeof *out;
    out->version = ASAGIRI_INTERFACE_VERSION;
    out->address = texture->address;
    out->pool = texture->builder.pool;
    out->pool_offset = texture->builder.offset;
    out->storage_size = texture->layout.size;
    out->layer_stride = texture->layout.layer_stride;
    out->pool_generation = texture->pool_generation;
    out->flags = texture->builder.flags;
    out->target = texture->builder.target;
    out->format = texture->builder.format;
    out->width = texture->layout.width;
    out->height = texture->layout.height;
    out->depth = texture->layout.depth;
    out->levels = texture->layout.levels;
    out->samples = texture->layout.samples;
    out->linear_stride = texture->layout.linear_stride;
    for (uint32_t i = 0; i < ASAGIRI_SWIZZLE_COUNT; i++) out->swizzle[i] = texture->builder.swizzle[i];
    out->depth_stencil_mode = texture->builder.depth_stencil_mode;
    out->bytes_per_block = texture->layout.bytes_per_block;
    out->block_width = texture->layout.block_width;
    out->block_height = texture->layout.block_height;
    out->dim = texture->layout.dim;
    out->tile_x = texture->layout.tile_x;
    out->tile_y = texture->layout.tile_y;
    out->tile_z = texture->layout.tile_z;
    out->kind = texture->layout.kind;
    out->depth_stencil = texture->layout.depth_stencil;
    return NULL;
}

/* Caller holds the object lock. */
static const char* asagiri_copy_memory_pool(const MemoryPoolRec* pool, asagiri_pool_desc* out) {
    if (!pool || !out) return "the memory pool record is missing";
    *out = (asagiri_pool_desc){0};
    out->size = (uint32_t)sizeof *out;
    out->version = ASAGIRI_INTERFACE_VERSION;
    out->pool_kind = (uint32_t)ASAGIRI_POOL_MEMORY;
    out->flags = pool->flags;
    out->gpu_address = pool->gpu_address;
    out->block_linear_address = pool->block_linear_address;
    out->storage_address = pool->storage;
    out->byte_size = pool->size;
    out->entry_count = pool->page_count;
    return NULL;
}

/* Caller holds the object lock. */
static const char* asagiri_copy_descriptor_pool(const NvnObjTab* objs, const DescriptorPoolRec* pool,
                                                uint32_t pool_kind, asagiri_pool_desc* out) {
    if (!objs || !pool || !out) return "the descriptor pool record is missing";
    const NvnObj* memory_obj = nvn_objtab_find(objs, pool->memory_pool);
    const MemoryPoolRec* memory =
        memory_obj && memory_obj->kind == (uint32_t)NVN_OBJ_MEMORY_POOL ? memory_obj->data : NULL;
    if (!memory) return "the backing memory pool of the descriptor pool is missing";
    if (memory_obj->generation != pool->memory_pool_generation)
        return "the backing memory pool generation does not match";
    if (!memory->gpu_address || pool->offset > UINT64_MAX - memory->gpu_address)
        return "the backing memory pool has no valid GPU address";
    *out = (asagiri_pool_desc){0};
    out->size = (uint32_t)sizeof *out;
    out->version = ASAGIRI_INTERFACE_VERSION;
    out->pool_kind = pool_kind;
    out->gpu_address = memory->gpu_address + pool->offset;
    const uint32_t entry_bytes =
        pool_kind == (uint32_t)ASAGIRI_POOL_TEXTURE ? NVN_TEXTURE_DESCRIPTOR_BYTES : NVN_SAMPLER_DESCRIPTOR_BYTES;
    out->byte_size = (uint64_t)pool->count * entry_bytes;
    out->memory_pool = pool->memory_pool;
    out->memory_pool_generation = pool->memory_pool_generation;
    out->entry_count = pool->count;
    return NULL;
}

/* Caller holds the object lock. */
static const char* asagiri_copy_program(const ProgramRec* program, asagiri_program_desc* out) {
    if (!program || !out) return "the program record is missing";
    *out = (asagiri_program_desc){0};
    out->size = (uint32_t)sizeof *out;
    out->version = ASAGIRI_INTERFACE_VERSION;
    out->device = program->device;
    out->set_ns = program->set_ns;
    out->device_generation = program->device_generation;
    out->stage_mask = program->stage_mask;
    out->shader_base = NVN_SHADER_REGION_BASE;
    for (uint32_t stage = 0; stage < ASAGIRI_PROGRAM_STAGE_SLOTS; stage++) {
        if (!(program->stage_mask & (1u << stage))) continue;
        out->stage_code_offset[stage] = program->stage[stage].code_offset;
        out->stage_cb_offset[stage] = program->stage[stage].cb_offset;
    }
    for (uint32_t i = 0; i < ASAGIRI_COMPUTE_BLOCK_AXES; i++) out->compute_block[i] = program->compute_block[i];
    out->compute_shared_bytes = program->compute_shared_bytes;
    return NULL;
}

/* Caller holds the object lock. An invalid backing pool leaves the two addresses 0. */
static const char* asagiri_copy_event(const NvnObjTab* objs, const EventRec* event, asagiri_event_desc* out) {
    if (!objs || !event || !out) return "the event record is missing";
    *out = (asagiri_event_desc){0};
    out->size = (uint32_t)sizeof *out;
    out->version = ASAGIRI_INTERFACE_VERSION;
    out->pool = event->pool;
    out->offset = event->offset;
    const NvnObj* pool_obj = nvn_objtab_find(objs, event->pool);
    const MemoryPoolRec* pool =
        pool_obj && pool_obj->kind == (uint32_t)NVN_OBJ_MEMORY_POOL ? pool_obj->data : NULL;
    if (!pool || !nvn_pool_range_fits(pool->size, event->offset, sizeof(uint32_t))) return NULL;
    if (event->pool_generation && pool_obj->generation != event->pool_generation) return NULL;
    if (pool->gpu_address && event->offset <= UINT64_MAX - pool->gpu_address)
        out->gpu_address = pool->gpu_address + event->offset;
    const uint64_t cpu_base = nvn_memory_pool_map(pool->flags, pool->storage);
    if (cpu_base && event->offset <= UINT64_MAX - cpu_base) out->cpu_address = cpu_base + event->offset;
    return NULL;
}

/* Caller holds the object lock. */
static const char* asagiri_copy_sync(const SyncRec* sync, asagiri_sync_desc* out) {
    if (!sync || !out) return "the sync record is missing";
    *out = (asagiri_sync_desc){0};
    out->size = (uint32_t)sizeof *out;
    out->version = ASAGIRI_INTERFACE_VERSION;
    out->device = sync->device;
    out->state = (uint32_t)sync->state;
    out->syncpoint = sync->syncpoint;
    out->value = sync->value;
    out->serial = sync->serial;
    return NULL;
}

static int asagiri_object_type(uint32_t nvn_kind, asagiri_object_kind* out_kind, size_t* out_size) {
    if (!out_kind || !out_size) return 0;
    switch (nvn_kind) {
    case NVN_OBJ_TEXTURE:
        *out_kind = ASAGIRI_OBJECT_TEXTURE;
        *out_size = sizeof(asagiri_texture_desc);
        return 1;
    case NVN_OBJ_MEMORY_POOL:
    case NVN_OBJ_TEXTURE_POOL:
    case NVN_OBJ_SAMPLER_POOL:
        *out_kind = ASAGIRI_OBJECT_POOL;
        *out_size = sizeof(asagiri_pool_desc);
        return 1;
    case NVN_OBJ_PROGRAM:
        *out_kind = ASAGIRI_OBJECT_PROGRAM;
        *out_size = sizeof(asagiri_program_desc);
        return 1;
    case NVN_OBJ_EVENT:
        *out_kind = ASAGIRI_OBJECT_EVENT;
        *out_size = sizeof(asagiri_event_desc);
        return 1;
    case NVN_OBJ_SYNC:
        *out_kind = ASAGIRI_OBJECT_SYNC;
        *out_size = sizeof(asagiri_sync_desc);
        return 1;
    default:
        return 0;
    }
}

/* Caller holds the object lock. Returns NULL on success, else the refusal reason. */
static const char* asagiri_copy_object(const NvnObjTab* objs, const NvnObj* object, void* payload) {
    if (!objs || !object || !object->data || !payload) return "the object record has no data";
    switch (object->kind) {
    case NVN_OBJ_TEXTURE:
        return asagiri_copy_texture(object->data, payload);
    case NVN_OBJ_MEMORY_POOL:
        return asagiri_copy_memory_pool(object->data, payload);
    case NVN_OBJ_TEXTURE_POOL:
        return asagiri_copy_descriptor_pool(objs, object->data, (uint32_t)ASAGIRI_POOL_TEXTURE, payload);
    case NVN_OBJ_SAMPLER_POOL:
        return asagiri_copy_descriptor_pool(objs, object->data, (uint32_t)ASAGIRI_POOL_SAMPLER, payload);
    case NVN_OBJ_PROGRAM:
        return asagiri_copy_program(object->data, payload);
    case NVN_OBJ_EVENT:
        return asagiri_copy_event(objs, object->data, payload);
    case NVN_OBJ_SYNC:
        return asagiri_copy_sync(object->data, payload);
    default:
        return "the object kind is not an Asagiri object";
    }
}

static bool asagiri_cb_object_find(void* user_data, uint64_t address, uint64_t generation,
                                   asagiri_object_desc* out_desc) {
    (void)user_data;
    if (!out_desc) {
        WARN("asagiri: object_find refused: output descriptor is NULL\n");
        return false;
    }
    if (generation == 0 || generation > UINT32_MAX) {
        WARN("asagiri: object_find refused object=%llx: generation %llu is not valid\n", (unsigned long long)address,
             (unsigned long long)generation);
        return false;
    }
    if (!address) {
        WARN("asagiri: object_find refused: address is 0\n");
        return false;
    }
    pm_lock(&g_asagiri_in_flight_lock);
    AsagiriInFlight* submission = g_asagiri_current_submission;
    const uint64_t submission_token = submission ? submission->sync_token : 0;
    pm_unlock(&g_asagiri_in_flight_lock);
    if (!submission) {
        WARN("asagiri: object_find refused object=%llx: no active submission\n", (unsigned long long)address);
        return false;
    }
    NvnObjTab* objs = nvn_asagiri_objtab();
    PMutex* lock = nvn_asagiri_objs_lock();
    if (!objs || !lock) {
        WARN("asagiri: object_find refused object=%llx: object table is not available\n", (unsigned long long)address);
        return false;
    }
    asagiri_object_kind kind = ASAGIRI_OBJECT_TEXTURE;
    size_t payload_size = 0;
    union {
        asagiri_texture_desc texture;
        asagiri_pool_desc pool;
        asagiri_program_desc program;
        asagiri_event_desc event;
        asagiri_sync_desc sync;
    } snapshot = {0};
    const char* reason = NULL;
    pm_lock_shared(lock);
    if (!nvn_objtab_valid(objs, address, (uint32_t)generation)) {
        reason = "the address and generation do not name a live object";
    } else {
        const NvnObj* object = nvn_objtab_find(objs, address);
        if (!object || !object->data) {
            reason = "the object record has no data";
        } else if (!asagiri_object_type(object->kind, &kind, &payload_size)) {
            reason = "the object kind is not an Asagiri object";
        } else {
            reason = asagiri_copy_object(objs, object, &snapshot);
        }
    }
    pm_unlock_shared(lock);
    if (reason) {
        WARN("asagiri: object_find refused object=%llx generation=%llu: %s\n", (unsigned long long)address,
             (unsigned long long)generation, reason);
        return false;
    }
    const size_t aligned = (payload_size + 7u) & ~(size_t)7u;
    pm_lock(&g_asagiri_in_flight_lock);
    if (asagiri_in_flight_find_locked(submission_token) != submission) {
        pm_unlock(&g_asagiri_in_flight_lock);
        WARN("asagiri: submission retired during object_find\n");
        return false;
    }
    AsagiriArenaChunk* chunk = submission->arena;
    if (!chunk || chunk->cap - chunk->used < aligned) {
        pm_unlock(&g_asagiri_in_flight_lock);
        chunk = asagiri_arena_chunk_new(aligned);
        if (!chunk) {
            WARN("asagiri: out of memory for an object descriptor\n");
            return false;
        }
        pm_lock(&g_asagiri_in_flight_lock);
        if (asagiri_in_flight_find_locked(submission_token) != submission) {
            pm_unlock(&g_asagiri_in_flight_lock);
            free(chunk);
            WARN("asagiri: submission retired during descriptor allocation\n");
            return false;
        }
        chunk->next = submission->arena;
        submission->arena = chunk;
    }
    void* dst = chunk->data + chunk->used;
    chunk->used += aligned;
    memcpy(dst, &snapshot, payload_size);
    out_desc->size = (uint32_t)sizeof *out_desc;
    out_desc->version = ASAGIRI_INTERFACE_VERSION;
    out_desc->kind = kind;
    out_desc->data = dst;
    out_desc->data_size = payload_size;
    pm_unlock(&g_asagiri_in_flight_lock);
    return true;
}

static void asagiri_binding_push(asagiri_binding_entry* entries, uint32_t* count,
                                 const asagiri_binding_entry* entry) {
    if (*count < ASAGIRI_BINDING_ENTRY_MAX) entries[(*count)++] = *entry;
}

static void asagiri_binding_add_cbuf(const ShaderInfo* si, asagiri_binding_entry* entries,
                                     uint32_t* count) {
    for (uint32_t i = 0; i < ASAGIRI_SHADER_CBUF_SLOTS; i++) {
        if (!(si->cbuf_mask & (1u << i))) continue;
        const uint32_t binding = SNX_VKB_CB + i;
        const asagiri_binding_entry entry = {
            .binding = binding,
            /* The bridge has no dynamic offsets, regardless of the legacy renderer's UBO mode. */
            .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .descriptor_count = 1u,
            .kind = ASAGIRI_BINDING_CB,
            .source_bank = i,
            .source_offset = si->cbuf_max[i],
        };
        asagiri_binding_push(entries, count, &entry);
    }
}

static void asagiri_binding_add_ssbo(const ShaderInfo* si, int tr_stage, asagiri_binding_entry* entries,
                                     uint32_t* count) {
    if (si->ngbuf <= 0) return;
    uint32_t n = (uint32_t)si->ngbuf;
    if (n > ASAGIRI_SHADER_GBUF_SLOTS) n = ASAGIRI_SHADER_GBUF_SLOTS;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t desc = si->gbuf_cbuf_off[i];
        const uint32_t binding = SNX_VKB_SSBO + i;
        const asagiri_binding_entry entry = {
            .binding = binding,
            .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptor_count = 1u,
            .kind = ASAGIRI_BINDING_SSBO,
            .source_bank = SH_GBUF_BANK(desc),
            .source_offset = SH_GBUF_OFFSET(desc),
            .aux_bank = (uint32_t)shader_gbuf_sized(tr_stage, desc),
            .aux_flags = (si->gbuf_wmask >> i) & 1u,
        };
        asagiri_binding_push(entries, count, &entry);
    }
}

static void asagiri_binding_add_tex(const ShaderInfo* si, asagiri_binding_entry* entries, uint32_t* count) {
    if (si->ntex <= 0) return;
    uint32_t n = (uint32_t)si->ntex;
    if (n > SH_MAXTEX) n = SH_MAXTEX;
    for (uint32_t i = 0; i < n; i++) {
        const ShTex* t = &si->tex[i];
        const int indexed = (t->flags & SNX_TEX_INDEXED) != 0;
        const uint32_t binding = indexed ? SNX_VKB_TEXARRAY : SNX_VKB_TEX + i;
        const asagiri_binding_entry entry = {
            .binding = binding,
            .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptor_count = indexed ? SNX_TEX_ARRAY : 1u,
            .kind = ASAGIRI_BINDING_TEX,
            .source_bank = t->bl_cbuf,
            .source_offset = t->cbuf_off,
            .aux_bank = t->bl2_cbuf,
            .aux_flags = (t->bl2_off & 0xFFFFu) | ((uint32_t)t->type << 16) | ((uint32_t)t->array << 18) |
                         ((uint32_t)t->shadow << 19) | ((uint32_t)t->bindless << 20) | ((uint32_t)t->bl2 << 21) |
                         ((uint32_t)t->flags << 24),
        };
        asagiri_binding_push(entries, count, &entry);
    }
}

static void asagiri_binding_add_img(const ShaderInfo* si, asagiri_binding_entry* entries, uint32_t* count) {
    if (si->nimg <= 0) return;
    uint32_t n = (uint32_t)si->nimg;
    if (n > ASAGIRI_SHADER_IMAGE_SLOTS) n = ASAGIRI_SHADER_IMAGE_SLOTS;
    for (uint32_t i = 0; i < n; i++) {
        const u8 type = si->img[i].type;
        const uint32_t binding = (type == 1u ? SNX_VKB_IMGBUF : SNX_VKB_IMG) + i;
        const asagiri_binding_entry entry = {
            .binding = binding,
            .descriptor_type = (uint32_t)(type == 1u ? VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER
                                                      : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            .descriptor_count = 1u,
            .kind = ASAGIRI_BINDING_IMG,
            .source_bank = si->img[i].bl_cbuf,
            .source_offset = si->img[i].cbuf_off,
            .aux_flags = ((uint32_t)type & 3u) | (((uint32_t)si->img[i].bindless & 1u) << 2) |
                         (((uint32_t)si->img[i].kind & 3u) << 4),
        };
        asagiri_binding_push(entries, count, &entry);
    }
}

/* Only the annotation section can declare a binding. Stop at the first function. */
#define ASAGIRI_SPV_MAGIC           0x07230203u
#define ASAGIRI_SPV_OP_FUNCTION     54u
#define ASAGIRI_SPV_OP_DECORATE     71u
#define ASAGIRI_SPV_DEC_BINDING     33u

static int asagiri_spirv_has_binding(const uint32_t* words, size_t word_count, uint32_t binding) {
    if (!words || word_count < 5u || words[0] != ASAGIRI_SPV_MAGIC) return 0;
    for (size_t at = 5u; at < word_count;) {
        const uint32_t op = words[at] & 0xFFFFu;
        const uint32_t width = words[at] >> 16;
        if (!width || width > word_count - at || op == ASAGIRI_SPV_OP_FUNCTION) break;
        if (op == ASAGIRI_SPV_OP_DECORATE && width == 4u && words[at + 2] == ASAGIRI_SPV_DEC_BINDING &&
            words[at + 3] == binding)
            return 1;
        at += width;
    }
    return 0;
}

static void asagiri_binding_add_aux(const ShaderInfo* si, int tr_stage, int has_rs,
                                    asagiri_binding_entry* entries, uint32_t* count) {
    int has_indexed = 0, indexed_shadow = 0;
    if (si->ntex > 0) {
        const uint32_t n = si->ntex > SH_MAXTEX ? SH_MAXTEX : (uint32_t)si->ntex;
        for (uint32_t i = 0; i < n; i++)
            if ((si->tex[i].flags & SNX_TEX_INDEXED) != 0) {
                has_indexed = 1;
                indexed_shadow = si->tex[i].shadow != 0;
                break;
            }
    }
    if (has_indexed) {
        const asagiri_binding_entry map = {
            .binding = SNX_VKB_TEXMAP,
            .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .descriptor_count = 1u,
            .kind = ASAGIRI_BINDING_AUX,
        };
        asagiri_binding_push(entries, count, &map);
        if (indexed_shadow) {
            const asagiri_binding_entry funcs = {
                .binding = SNX_VKB_TEXFUNCS,
                .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptor_count = 1u,
                .kind = ASAGIRI_BINDING_AUX,
            };
            const asagiri_binding_entry depth = {
                .binding = SNX_VKB_TEXDEPTH,
                .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptor_count = SNX_TEX_ARRAY,
                .kind = ASAGIRI_BINDING_AUX,
            };
            asagiri_binding_push(entries, count, &funcs);
            asagiri_binding_push(entries, count, &depth);
        }
    }
    if (si->ngbuf > 0 && tr_stage != ST_CS) {
        const asagiri_binding_entry smap = {
            .binding = SNX_VKB_SMAP,
            .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptor_count = 1u,
            .kind = ASAGIRI_BINDING_AUX,
        };
        asagiri_binding_push(entries, count, &smap);
    }
    if (has_rs) {
        const asagiri_binding_entry rs = {
            .binding = SNX_VKB_RS,
            .descriptor_type = (uint32_t)VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .descriptor_count = 1u,
            .kind = ASAGIRI_BINDING_AUX,
        };
        asagiri_binding_push(entries, count, &rs);
    }
}

static void asagiri_binding_sort(asagiri_binding_entry* entries, uint32_t count) {
    for (uint32_t i = 1; i < count; i++) {
        const asagiri_binding_entry key = entries[i];
        uint32_t j = i;
        while (j > 0 && entries[j - 1].binding > key.binding) {
            entries[j] = entries[j - 1];
            j--;
        }
        entries[j] = key;
    }
}

static int asagiri_binding_layout_build(const ShaderInfo* si, uint32_t nvn_stage, int tr_stage, int has_rs,
                                        void** out_layout, size_t* out_size) {
    asagiri_binding_entry entries[ASAGIRI_BINDING_ENTRY_MAX];
    uint32_t count = 0;
    const int set_index = shader_vk_set(tr_stage);
    asagiri_binding_add_cbuf(si, entries, &count);
    asagiri_binding_add_ssbo(si, tr_stage, entries, &count);
    asagiri_binding_add_tex(si, entries, &count);
    asagiri_binding_add_img(si, entries, &count);
    asagiri_binding_add_aux(si, tr_stage, has_rs, entries, &count);
    asagiri_binding_sort(entries, count);
    const size_t layout_size = sizeof(asagiri_binding_layout) + (size_t)count * sizeof(asagiri_binding_entry);
    asagiri_binding_layout* layout = calloc(1, layout_size);
    if (!layout) return 0;
    layout->size = (uint32_t)sizeof *layout;
    layout->version = ASAGIRI_INTERFACE_VERSION;
    layout->stage = nvn_stage;
    layout->descriptor_set = (uint32_t)set_index;
    layout->entry_count = count;
    layout->entry_size = (uint32_t)sizeof(asagiri_binding_entry);
    layout->in_mask = si->in_mask;
    layout->out_mask = si->out_mask;
    if (count) memcpy((uint8_t*)layout + sizeof *layout, entries, (size_t)count * sizeof(asagiri_binding_entry));
    *out_layout = layout;
    *out_size = layout_size;
    return 1;
}

/* No draw keys are available in shader_get: a jump table cannot read the game's constant buffers. */
static int asagiri_shader_no_read(u32 index, u32 offset, u32* out) {
    (void)index;
    (void)offset;
    (void)out;
    return 0;
}

static asagiri_result asagiri_shader_translate(uint32_t code_offset, int tr_stage, const uint32_t compute_block[3],
                                               uint32_t compute_shared, ShaderInfo* si, u32** out_words,
                                               size_t* out_word_count, const char** out_reason) {
    u8* code = malloc(ASAGIRI_SHADER_CODE_BYTES);
    if (!code) {
        *out_reason = "out of memory for the shader code";
        return ASAGIRI_RESULT_OUT_OF_MEMORY;
    }
    const uint64_t code_address = NVN_SHADER_REGION_BASE + (uint64_t)code_offset;
    gmem_read_code_raw(code_address, code, ASAGIRI_SHADER_CODE_BYTES);
    memset(si, 0, sizeof *si);
    if (tr_stage == ST_CS) {
        for (uint32_t i = 0; i < ASAGIRI_COMPUTE_BLOCK_AXES; i++) si->cs_local[i] = compute_block[i];
        si->shared_size = (int)compute_shared;
    }
    VkCbReads reads = {0};
    size_t word_count = 0;
    u32* spv = vk_translate_spirv(code, ASAGIRI_SHADER_CODE_BYTES, tr_stage, si, &word_count, asagiri_shader_no_read,
                                  &reads);
    free(reads.r);
    free(code);
    if (!spv || si->unsupported) {
        *out_reason = si->first_unsupported[0] ? si->first_unsupported : "shader translation failed";
        free(spv);
        return ASAGIRI_RESULT_UNSUPPORTED;
    }
    if (word_count == 0) {
        *out_reason = "shader translation returned no words";
        free(spv);
        return ASAGIRI_RESULT_UNSUPPORTED;
    }
    *out_words = spv;
    *out_word_count = word_count;
    return ASAGIRI_RESULT_OK;
}

static size_t asagiri_shader_hash(uint64_t address, uint64_t generation, uint32_t stage) {
    uint64_t h = address ^ (generation * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)stage * 0xBF58476D1CE4E5B9ull);
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27;
    h *= 0x94D049BB133111EBull;
    return (size_t)(h ^ (h >> 31));
}

static AsagiriShaderEntry* asagiri_shader_cache_find_locked(uint64_t address, uint64_t generation, uint32_t stage) {
    const AsagiriShaderTable* t = &g_asagiri_shader_tab;
    if (!t->cap) return NULL;
    size_t i = asagiri_shader_hash(address, generation, stage) & (t->cap - 1);
    while (t->slots[i].state != ASAGIRI_SHADER_SLOT_EMPTY) {
        AsagiriShaderEntry* e = t->slots[i].entry;
        if (e && e->program_address == address && e->generation == generation && e->stage == stage) return e;
        i = (i + 1) & (t->cap - 1);
    }
    return NULL;
}

static int asagiri_shader_cache_full(const AsagiriShaderTable* t) {
    return (t->count + t->tombstones + 1) * 10 >= t->cap * 7;
}

/* The caller has checked for a duplicate and reserved space. Entries never move during a rehash. */
static void asagiri_shader_cache_insert_locked(AsagiriShaderTable* t, AsagiriShaderEntry* e) {
    size_t i = asagiri_shader_hash(e->program_address, e->generation, e->stage) & (t->cap - 1);
    while (t->slots[i].state == ASAGIRI_SHADER_SLOT_OCCUPIED) i = (i + 1) & (t->cap - 1);
    if (t->slots[i].state == ASAGIRI_SHADER_SLOT_TOMBSTONE) t->tombstones--;
    t->slots[i] = (AsagiriShaderSlot){ASAGIRI_SHADER_SLOT_OCCUPIED, e};
    t->count++;
}

/* Rebuild at the same capacity when deleted entries account for the load. */
static int asagiri_shader_cache_reserve_locked(void) {
    AsagiriShaderTable* t = &g_asagiri_shader_tab;
    if (!asagiri_shader_cache_full(t)) return 1;
    size_t cap = t->cap ? t->cap : ASAGIRI_SHADER_CACHE_MIN_CAP;
    if (t->count >= cap / 2) cap *= 2;
    AsagiriShaderTable next = {.cap = cap, .slots = calloc(cap, sizeof *next.slots)};
    if (!next.slots) return 0;
    for (size_t i = 0; i < t->cap; i++)
        if (t->slots[i].state == ASAGIRI_SHADER_SLOT_OCCUPIED) asagiri_shader_cache_insert_locked(&next, t->slots[i].entry);
    free(t->slots);
    *t = next;
    return 1;
}

static void asagiri_shader_fill(const AsagiriShaderEntry* entry, asagiri_shader* out_shader) {
    out_shader->size = (uint32_t)sizeof *out_shader;
    out_shader->version = ASAGIRI_INTERFACE_VERSION;
    out_shader->spirv_words = entry->spirv_words;
    out_shader->spirv_word_count = entry->spirv_word_count;
    out_shader->binding_layout = entry->binding_layout;
    out_shader->binding_layout_size = entry->binding_layout_size;
}

static int asagiri_shader_cache_get(uint64_t program_address, uint64_t generation, uint32_t stage,
                                    asagiri_shader* out_shader) {
    pm_lock(&g_asagiri_shader_lock);
    const AsagiriShaderEntry* entry = asagiri_shader_cache_find_locked(program_address, generation, stage);
    const int found = entry != NULL;
    if (found) asagiri_shader_fill(entry, out_shader);
    pm_unlock(&g_asagiri_shader_lock);
    return found;
}

static void asagiri_shader_entry_free(AsagiriShaderEntry* entry) {
    free(entry->spirv_words);
    free(entry->binding_layout);
    free(entry);
}

static void asagiri_shaders_free(AsagiriShaderEntry* list) {
    while (list) {
        AsagiriShaderEntry* next = list->next;
        asagiri_shader_entry_free(list);
        list = next;
    }
}

/* Entries are no longer discoverable. Only submissions already on the list can hold their pointers.
   The newest token is at the head because insertion assigns it under the same lock. */
static void asagiri_shaders_retire(AsagiriShaderEntry* removed) {
    if (!removed) return;
    pm_lock(&g_asagiri_in_flight_lock);
    if (g_asagiri_in_flight) {
        while (removed) {
            AsagiriShaderEntry* entry = removed;
            removed = entry->next;
            entry->retire_after_token = g_asagiri_in_flight->sync_token;
            entry->next = g_asagiri_retired_shaders;
            g_asagiri_retired_shaders = entry;
        }
    }
    pm_unlock(&g_asagiri_in_flight_lock);
    asagiri_shaders_free(removed);
}

/* Completions may arrive out of order. Newer submissions need not delay retirement. */
static AsagiriShaderEntry* asagiri_retired_shaders_take_ready_locked(void) {
    if (!g_asagiri_retired_shaders) return NULL;
    uint64_t oldest = UINT64_MAX;
    for (const AsagiriInFlight* e = g_asagiri_in_flight; e; e = e->next)
        if (e->sync_token < oldest) oldest = e->sync_token;
    AsagiriShaderEntry* ready = NULL;
    AsagiriShaderEntry** link = &g_asagiri_retired_shaders;
    while (*link) {
        AsagiriShaderEntry* e = *link;
        if (!g_asagiri_in_flight || e->retire_after_token < oldest) {
            *link = e->next;
            e->next = ready;
            ready = e;
        } else {
            link = &e->next;
        }
    }
    return ready;
}

void nvn_asagiri_shader_cache_remove(uint64_t program_address) {
    AsagiriShaderEntry* removed = NULL;
    pm_lock(&g_asagiri_shader_lock);
    AsagiriShaderTable* t = &g_asagiri_shader_tab;
    for (size_t i = 0; i < t->cap; i++) {
        AsagiriShaderEntry* entry = t->slots[i].entry;
        if (!entry || entry->program_address != program_address) continue;
        t->slots[i] = (AsagiriShaderSlot){ASAGIRI_SHADER_SLOT_TOMBSTONE, NULL};
        t->count--;
        t->tombstones++;
        entry->next = removed;
        removed = entry;
    }
    pm_unlock(&g_asagiri_shader_lock);
    asagiri_shaders_retire(removed);
}

static void asagiri_shader_cache_clear(void) {
    pm_lock(&g_asagiri_shader_lock);
    const AsagiriShaderTable old = g_asagiri_shader_tab;
    g_asagiri_shader_tab = (AsagiriShaderTable){0};
    pm_unlock(&g_asagiri_shader_lock);
    for (size_t i = 0; i < old.cap; i++)
        if (old.slots[i].state == ASAGIRI_SHADER_SLOT_OCCUPIED) asagiri_shader_entry_free(old.slots[i].entry);
    free(old.slots);
}

static int asagiri_stage_translate(uint32_t stage) {
    switch (stage) {
    case NVN_PROGRAM_STAGE_VERTEX: return ST_VS;
    case NVN_PROGRAM_STAGE_FRAGMENT: return ST_FS;
    case NVN_PROGRAM_STAGE_COMPUTE: return ST_CS;
    default: return ASAGIRI_STAGE_INVALID;
    }
}

static asagiri_result asagiri_cb_shader_get(void* user_data, uint64_t program_address, uint64_t program_generation,
                                            uint32_t stage, asagiri_shader* out_shader) {
    (void)user_data;
    if (!out_shader) {
        WARN("asagiri: shader_get refused: out_shader is NULL\n");
        return ASAGIRI_RESULT_INVALID_ARGUMENT;
    }
    if (stage >= NVN_PROGRAM_STAGES) {
        WARN("asagiri: shader_get refused program=%llx: stage %u is not valid\n",
             (unsigned long long)program_address, stage);
        return ASAGIRI_RESULT_INVALID_ARGUMENT;
    }
    if (program_generation == 0 || program_generation > UINT32_MAX) {
        WARN("asagiri: shader_get refused program=%llx: generation %llu is not valid\n",
             (unsigned long long)program_address, (unsigned long long)program_generation);
        return ASAGIRI_RESULT_INVALID_ARGUMENT;
    }
    const int tr_stage = asagiri_stage_translate(stage);
    if (tr_stage == ASAGIRI_STAGE_INVALID) {
        WARN("asagiri: shader_get refused program=%llx stage=%u: the stage is not supported\n",
             (unsigned long long)program_address, stage);
        return ASAGIRI_RESULT_UNSUPPORTED;
    }
    NvnObjTab* objs = nvn_asagiri_objtab();
    PMutex* lock = nvn_asagiri_objs_lock();
    if (!objs || !lock) {
        WARN("asagiri: shader_get refused program=%llx stage=%u: the object table is not available\n",
             (unsigned long long)program_address, stage);
        return ASAGIRI_RESULT_UNSUPPORTED;
    }
    asagiri_result refused = ASAGIRI_RESULT_UNSUPPORTED;
    const char* reason = NULL;
    uint32_t code_offset = 0;
    uint32_t compute_block[ASAGIRI_COMPUTE_BLOCK_AXES] = {0};
    uint32_t compute_shared = 0;
    uint32_t shader_revision = 0;
    pm_lock_shared(lock);
    const NvnObj* object = nvn_objtab_find(objs, program_address);
    if (!object || object->kind != (uint32_t)NVN_OBJ_PROGRAM || !object->data) {
        reason = "the address does not name a live program";
    } else if (!nvn_objtab_valid(objs, program_address, (uint32_t)program_generation)) {
        reason = "the generation does not match the program";
        refused = ASAGIRI_RESULT_INVALID_ARGUMENT;
    } else {
        const ProgramRec* program = object->data;
        if (!(program->stage_mask & (1u << stage))) {
            reason = "the program has no such stage";
        } else {
            code_offset = program->stage[stage].code_offset;
            for (uint32_t i = 0; i < ASAGIRI_COMPUTE_BLOCK_AXES; i++) compute_block[i] = program->compute_block[i];
            compute_shared = program->compute_shared_bytes;
            shader_revision = program->shader_revision;
        }
    }
    pm_unlock_shared(lock);
    if (reason) {
        WARN("asagiri: shader_get refused program=%llx generation=%llu stage=%u: %s\n",
             (unsigned long long)program_address, (unsigned long long)program_generation, stage, reason);
        return refused;
    }
    if (asagiri_shader_cache_get(program_address, program_generation, stage, out_shader)) return ASAGIRI_RESULT_OK;
    ShaderInfo si;
    u32* words = NULL;
    size_t word_count = 0;
    const char* xlate_reason = NULL;
    asagiri_result result = asagiri_shader_translate(code_offset, tr_stage, compute_block, compute_shared, &si, &words,
                                                     &word_count, &xlate_reason);
    if (result != ASAGIRI_RESULT_OK) {
        WARN("asagiri: shader_get refused program=%llx stage=%u: %s\n", (unsigned long long)program_address, stage,
             xlate_reason);
        return result;
    }
    void* layout = NULL;
    size_t layout_size = 0;
    const int has_rs = tr_stage == ST_FS && asagiri_spirv_has_binding(words, word_count, SNX_VKB_RS);
    if (!asagiri_binding_layout_build(&si, stage, tr_stage, has_rs, &layout, &layout_size)) {
        free(words);
        WARN("asagiri: shader_get refused program=%llx stage=%u: out of memory for the binding layout\n",
             (unsigned long long)program_address, stage);
        return ASAGIRI_RESULT_OUT_OF_MEMORY;
    }
    AsagiriShaderEntry* entry = calloc(1, sizeof *entry);
    if (!entry) {
        free(words);
        free(layout);
        WARN("asagiri: shader_get refused program=%llx stage=%u: out of memory for the shader cache\n",
             (unsigned long long)program_address, stage);
        return ASAGIRI_RESULT_OUT_OF_MEMORY;
    }
    entry->program_address = program_address;
    entry->generation = program_generation;
    entry->stage = stage;
    entry->spirv_words = words;
    entry->spirv_word_count = word_count;
    entry->binding_layout = layout;
    entry->binding_layout_size = layout_size;
retry_insert:
    /* Recheck liveness and shader revision atomically with cache insertion: hold objs_lock from the check
       through insertion under g_asagiri_shader_lock (object-lock-before-cache-lock order). */
    pm_lock_shared(lock);
    const NvnObj* check_obj = nvn_objtab_find(objs, program_address);
    const int still_live = check_obj && check_obj->kind == (uint32_t)NVN_OBJ_PROGRAM && check_obj->data &&
                           nvn_objtab_valid(objs, program_address, (uint32_t)program_generation);
    const uint32_t current_revision =
        still_live ? ((const ProgramRec*)check_obj->data)->shader_revision : 0;
    if (!still_live || current_revision != shader_revision) {
        pm_unlock_shared(lock);
        free(words);
        free(layout);
        free(entry);
        WARN("asagiri: shader_get refused program=%llx generation=%llu stage=%u: %s during translation\n",
             (unsigned long long)program_address, (unsigned long long)program_generation, stage,
             !still_live ? "the program was removed" : "the shader was updated");
        return ASAGIRI_RESULT_UNSUPPORTED;
    }
    pm_lock(&g_asagiri_shader_lock);
    AsagiriShaderEntry* existing = asagiri_shader_cache_find_locked(program_address, program_generation, stage);
    if (existing) {
        asagiri_shader_fill(existing, out_shader);
        pm_unlock(&g_asagiri_shader_lock);
        pm_unlock_shared(lock);
        free(words);
        free(layout);
        free(entry);
        return ASAGIRI_RESULT_OK;
    }
    if (asagiri_shader_cache_full(&g_asagiri_shader_tab)) {
        /* Allocate without the object lock. A writer may change the program while we grow. */
        pm_unlock(&g_asagiri_shader_lock);
        pm_unlock_shared(lock);
        pm_lock(&g_asagiri_shader_lock);
        const int reserved = asagiri_shader_cache_reserve_locked();
        pm_unlock(&g_asagiri_shader_lock);
        if (reserved) goto retry_insert;
        asagiri_shader_entry_free(entry);
        return ASAGIRI_RESULT_OUT_OF_MEMORY;
    }
    asagiri_shader_cache_insert_locked(&g_asagiri_shader_tab, entry);
    asagiri_shader_fill(entry, out_shader);
    pm_unlock(&g_asagiri_shader_lock);
    pm_unlock_shared(lock);
    return ASAGIRI_RESULT_OK;
}

static void asagiri_cb_submission_done(void* user_data, uint64_t sync_token) {
    (void)user_data;
    asagiri_effects_retire_submission(sync_token);
    pm_lock(&g_asagiri_in_flight_lock);
    const VkFence fence = asagiri_in_flight_take(sync_token, NULL);
    AsagiriShaderEntry* ready = asagiri_retired_shaders_take_ready_locked();
    pm_unlock(&g_asagiri_in_flight_lock);
    asagiri_shaders_free(ready);
    if (fence == VK_NULL_HANDLE) {
        WARN("asagiri: submission_done for unknown sync token %llu\n", (unsigned long long)sync_token);
        return;
    }
    asagiri_fence_release(fence, 1);
}

static void asagiri_cb_frame_done(void* user_data, uint64_t frame_number) {
    (void)user_data;
    pm_lock(&g_asagiri_in_flight_lock);
    AsagiriPendingPresent* entry = asagiri_present_find_locked(frame_number);
    if (entry && !entry->done) {
        entry->done = 1;
        pc_signal(&g_asagiri_present_cv);
    }
    pm_unlock(&g_asagiri_in_flight_lock);
}

#define ASAGIRI_EFFECT_TARGET_STACK_MAX 32u
static void asagiri_cb_effect_point(void* user_data, const char* point_name, asagiri_vulkan_handle command_buffer,
                                    const asagiri_target* targets, uint32_t target_count) {
    (void)user_data;
    if (!point_name || command_buffer == 0) return;
    if (target_count && !targets) {
        WARN("asagiri: effect_point %s refused: target array is NULL (count %u)\n", point_name, target_count);
        return;
    }
    AsagiriEffectTargetDesc stack[ASAGIRI_EFFECT_TARGET_STACK_MAX];
    if (target_count > ASAGIRI_EFFECT_TARGET_STACK_MAX) {
        LOG_LIMIT(1, "asagiri: effect_point %s has %u targets, only the first %u are visible\n", point_name,
                  target_count, ASAGIRI_EFFECT_TARGET_STACK_MAX);
        target_count = ASAGIRI_EFFECT_TARGET_STACK_MAX;
    }
    for (uint32_t i = 0; i < target_count; i++) {
        stack[i] = (AsagiriEffectTargetDesc){.name = targets[i].name,
                                             .image = targets[i].image,
                                             .semaphore = targets[i].semaphore,
                                             .layout = targets[i].layout,
                                             .width = targets[i].width,
                                             .height = targets[i].height};
    }
    asagiri_effects_on_effect_point(point_name, (VkCommandBuffer)(uintptr_t)command_buffer, stack, target_count);
}

static void asagiri_cb_log(void* user_data, asagiri_log_level level, const char* message) {
    (void)user_data;
    const char* name = "log";
    if (level == ASAGIRI_LOG_INFO) name = "info";
    else if (level == ASAGIRI_LOG_WARNING) name = "warning";
    else if (level == ASAGIRI_LOG_ERROR) name = "error";
    LOG("asagiri: %s: %s\n", name, message ? message : "(null)");
}

#define ASAGIRI_CB_STACK_MAX 16u
static void asagiri_cb_command_buffers_ready(void* user_data, uint64_t sync_token,
                                             const asagiri_vulkan_handle* command_buffers,
                                             uint32_t command_buffer_count) {
    (void)user_data;
    if (command_buffer_count && !command_buffers)
        fatal("vulkan: Asagiri's command_buffers_ready has a NULL array (count %u)", command_buffer_count);
    pm_lock(&g_asagiri_in_flight_lock);
    AsagiriInFlight* entry = asagiri_in_flight_find_locked(sync_token);
    const VkFence fence = entry ? entry->fence : VK_NULL_HANDLE;
    if (entry) entry->submitted_to_queue = 1;
    pm_unlock(&g_asagiri_in_flight_lock);
    if (fence == VK_NULL_HANDLE)
        fatal("vulkan: Asagiri's command_buffers_ready has no fence for sync token %llu",
              (unsigned long long)sync_token);
    asagiri_effects_mark_recorded(sync_token);
    VkCommandBuffer stack_cbs[ASAGIRI_CB_STACK_MAX];
    VkCommandBuffer* cbs = NULL;
    if (command_buffer_count) {
        cbs = command_buffer_count <= ASAGIRI_CB_STACK_MAX ? stack_cbs : calloc(command_buffer_count, sizeof *cbs);
        if (!cbs) fatal("vulkan: out of memory for Asagiri's %u command buffers", command_buffer_count);
        for (uint32_t i = 0; i < command_buffer_count; i++)
            cbs[i] = (VkCommandBuffer)(uintptr_t)command_buffers[i];
    }
    const VkResult result = vk_submit_external_cbs(cbs, command_buffer_count, fence);
    if (cbs != stack_cbs) free(cbs);
    if (result == VK_ERROR_DEVICE_LOST) fatal("vulkan: the GPU device was lost (driver reset or crash)");
    if (result != VK_SUCCESS) fatal("vulkan: Asagiri's command buffer submission failed (result %d)", (int)result);
}

static asagiri_result asagiri_cb_submit_readback(void* user_data, asagiri_vulkan_handle command_buffer,
                                                 asagiri_vulkan_handle fence) {
    (void)user_data;
    if (command_buffer == 0 || fence == 0) {
        WARN("asagiri: submit_readback refused: command buffer or fence is 0\n");
        return ASAGIRI_RESULT_INVALID_ARGUMENT;
    }
    if (!g_vk.dev || !g_vk.gfx) {
        WARN("asagiri: submit_readback refused: Vulkan device or graphics queue is missing\n");
        return ASAGIRI_RESULT_UNSUPPORTED;
    }
    const VkCommandBuffer cbs[1] = {(VkCommandBuffer)(uintptr_t)command_buffer};
    const VkResult result = vk_submit_external_cbs(cbs, 1u, (VkFence)(uintptr_t)fence);
    if (result == VK_SUCCESS) return ASAGIRI_RESULT_OK;
    if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        WARN("asagiri: submit_readback failed: out of memory (result %d)\n", (int)result);
        return ASAGIRI_RESULT_OUT_OF_MEMORY;
    }
    if (result == VK_ERROR_DEVICE_LOST) fatal("vulkan: the GPU device was lost (driver reset or crash)");
    WARN("asagiri: submit_readback failed (result %d)\n", (int)result);
    return ASAGIRI_RESULT_UNSUPPORTED;
}

/* Marks [address, address + length) GPU-written: legacy caches take it, then each mapped run is trapped so a CPU
   touch lands Asagiri's copy. An untrappable range logs once and leaves the explicit range reads as the fallback. */
static void asagiri_cb_range_gpu_written(void* user_data, uint64_t address, uint64_t length) {
    (void)user_data;
    if (address == 0 || length == 0 || address > UINT64_MAX - length) {
        WARN("asagiri: range_gpu_written refused: address=%llx length=%llx\n", (unsigned long long)address,
             (unsigned long long)length);
        return;
    }
    gpu_mem_written(address, length);
    if (!own_traps()) {
        LOG_LIMIT(1, "asagiri: range_gpu_written cannot trap guest memory, explicit range reads stay the fallback\n");
        return;
    }
    uint64_t offset = 0;
    while (offset < length) {
        uint64_t cpu = 0;
        const uint64_t run = gmmu_run(address + offset, length - offset, &cpu);
        if (!run) {
            LOG_LIMIT(1, "asagiri: range_gpu_written skipped unmapped address=%llx length=%llx\n",
                      (unsigned long long)(address + offset), (unsigned long long)(length - offset));
            const uint64_t skip = GMMU_PAGE_SIZE - ((address + offset) & GMMU_PAGE_MASK);
            const uint64_t remaining = length - offset;
            offset += skip < remaining ? skip : remaining;
            continue;
        }
        vk_lock();
        const int result = own_begin(cpu, run, &g_asagiri_own_res, address + offset);
        vk_unlock();
        if (result != 0) {
            LOG_LIMIT(1, "asagiri: range_gpu_written could not trap address=%llx length=%llx, explicit range reads "
                         "stay the fallback\n",
                      (unsigned long long)(address + offset), (unsigned long long)run);
        }
        offset += run;
    }
}

/* Chooses a host memory type in preference order: cached, coherent, any visible. Returns 0 when none is visible. */
static int asagiri_select_host_memory(const VkPhysicalDeviceMemoryProperties* mp, uint32_t* out_index,
                                      uint32_t* out_coherent) {
    if (!mp || !out_index || !out_coherent) return 0;
    enum { HOST_RANK_VISIBLE = 1, HOST_RANK_COHERENT = 2, HOST_RANK_CACHED = 3 };
    const VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    const VkMemoryPropertyFlags coherent = visible | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const VkMemoryPropertyFlags cached = visible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    int selected = -1;
    int selected_rank = 0;
    for (uint32_t t = 0; t < mp->memoryTypeCount; t++) {
        const VkMemoryPropertyFlags flags = mp->memoryTypes[t].propertyFlags;
        if ((flags & visible) == 0) continue;
        int rank = HOST_RANK_VISIBLE;
        if ((flags & coherent) == coherent) rank = HOST_RANK_COHERENT;
        if ((flags & cached) == cached) rank = HOST_RANK_CACHED;
        if (rank > selected_rank) {
            selected = (int)t;
            selected_rank = rank;
        }
    }
    if (selected < 0) return 0;
    const VkMemoryPropertyFlags flags = mp->memoryTypes[selected].propertyFlags;
    *out_index = (uint32_t)selected;
    *out_coherent = (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0 ? 1u : 0u;
    return 1;
}

int nvn_asagiri_start(void) {
    if (!g_nvn_asagiri_native) return 1;
    if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) {
        WARN("asagiri: start refused: shutdown has begun\n");
        return 1;
    }
    if (asagiri_instance_load()) return 1;
    if (!g_vk.dev || !g_vk.gfx) {
        WARN("asagiri: Vulkan device or graphics queue is missing, the renderer cannot start\n");
        return 0;
    }
    if (!g_asagiri_present_cv_ready) {
        pc_init(&g_asagiri_present_cv);
        g_asagiri_present_cv_ready = 1;
    }
    const VkPhysicalDeviceMemoryProperties* memory_properties = NULL;
    vmaGetMemoryProperties(g_vk.vma, &memory_properties);
    uint32_t host_memory_type_index = 0u;
    uint32_t host_memory_coherent = 0u;
    if (!memory_properties ||
        !asagiri_select_host_memory(memory_properties, &host_memory_type_index, &host_memory_coherent)) {
        WARN("asagiri: no HOST_VISIBLE Vulkan memory type, the legacy Vulkan path stays\n");
        return 1;
    }
    uint32_t device_memory_type_index = 0u;
    if (!asagiri_select_device_memory(memory_properties, &device_memory_type_index)) {
        WARN("asagiri: no DEVICE_LOCAL Vulkan memory type, the legacy Vulkan path stays\n");
        return 1;
    }
    const asagiri_create_info info = {
        .size = sizeof(asagiri_create_info),
        .version = ASAGIRI_INTERFACE_VERSION,
        .device = (asagiri_vulkan_handle)(uintptr_t)g_vk.dev,
        .queue = (asagiri_vulkan_handle)(uintptr_t)g_vk.gfx,
        .queue_family_index = g_vk.gfx_family,
        .host_memory_type_index = host_memory_type_index,
        .host_memory_coherent = host_memory_coherent,
        .settings = {.size = sizeof(asagiri_settings), .version = ASAGIRI_INTERFACE_VERSION, .flags = 0},
        .callbacks =
            {
                .size = sizeof(asagiri_callbacks),
                .version = ASAGIRI_INTERFACE_VERSION,
                .memory_find = asagiri_cb_memory_find,
                .memory_find_run = asagiri_cb_memory_find_run,
                .object_find = asagiri_cb_object_find,
                .shader_get = asagiri_cb_shader_get,
                .submission_done = asagiri_cb_submission_done,
                .frame_done = asagiri_cb_frame_done,
                .effect_point = asagiri_cb_effect_point,
                .log = asagiri_cb_log,
                .command_buffers_ready = asagiri_cb_command_buffers_ready,
                .submit_readback = asagiri_cb_submit_readback,
                .range_gpu_written = asagiri_cb_range_gpu_written,
            },
        .user_data = NULL,
        .device_memory_type_index = device_memory_type_index,
    };
    asagiri* instance = NULL;
    const asagiri_result result = asagiri_create(&info, &instance);
    if (result != ASAGIRI_RESULT_OK) {
        asagiri_active_store(0);
        WARN("asagiri: asagiri_create failed (result %d), the legacy Vulkan path stays\n", (int)result);
        return 1;
    }
    if (!instance) {
        asagiri_active_store(0);
        WARN("asagiri: asagiri_create returned OK with a NULL instance, the legacy Vulkan path stays\n");
        return 1;
    }
    LOG("asagiri: instance created\n");
    /* Publish the instance before the active flag: a reader that sees active holds the instance. */
    asagiri_instance_store(instance);
    asagiri_active_store(1);
    return 1;
}

/* Drains pending GPU writes to host memory before the bridge stops admitting range reads. A failure is logged once
   and does not stop the caller. */
static void asagiri_drain_pending_writes(asagiri* instance) {
    const asagiri_range range = {.size = (uint32_t)sizeof range,
                                 .version = ASAGIRI_INTERFACE_VERSION,
                                 .address = ASAGIRI_RANGE_ALL_ADDRESS,
                                 .length = ASAGIRI_RANGE_ALL_LENGTH};
    const asagiri_result result = asagiri_range_need_read(instance, &range);
    if (result != ASAGIRI_RESULT_OK)
        WARN("asagiri: pending write drain failed (result %d)\n", (int)result);
}

void nvn_asagiri_shutdown(void) {
    pm_lock(&g_asagiri_in_flight_lock);
    __atomic_store_n(&g_asagiri_shutting_down, 1, __ATOMIC_SEQ_CST);
    if (g_asagiri_present_cv_ready) pc_broadcast(&g_asagiri_present_cv);
    pm_unlock(&g_asagiri_in_flight_lock);
    asagiri_active_store(0);
    int wait = 0;
    while (__atomic_load_n(&g_asagiri_active_calls, __ATOMIC_SEQ_CST) != 0 &&
           wait < NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT) {
        asagiri_shutdown_wait_step();
        wait++;
    }
    const int active = __atomic_load_n(&g_asagiri_active_calls, __ATOMIC_SEQ_CST);
    if (active != 0) {
        WARN("asagiri: shutdown timed out with %d active calls, instance leaked\n", active);
        return;
    }
    asagiri* instance = __atomic_exchange_n(&g_asagiri_instance, NULL, __ATOMIC_ACQ_REL);
    if (instance) {
        asagiri_drain_pending_writes(instance);
        const asagiri_result result = asagiri_destroy(instance);
        if (result != ASAGIRI_RESULT_OK)
            WARN("asagiri: asagiri_destroy failed (result %d)\n", (int)result);
        else
            LOG("asagiri: instance destroyed\n");
    }
    /* Destroy has joined the renderer. Release any submissions it did not complete. */
    pm_lock(&g_asagiri_in_flight_lock);
    g_asagiri_current_submission = NULL;
    AsagiriInFlight* leftover = g_asagiri_in_flight;
    AsagiriSubmitScratch scratch = g_asagiri_scratch;
    g_asagiri_scratch = (AsagiriSubmitScratch){0};
    const uint32_t pooled = g_asagiri_fence_pool_count;
    g_asagiri_fence_pool_count = 0;
    g_asagiri_in_flight = NULL;
    AsagiriShaderEntry* retired = g_asagiri_retired_shaders;
    g_asagiri_retired_shaders = NULL;
    AsagiriPendingPresent* pending = g_asagiri_pending_presents;
    g_asagiri_pending_presents = NULL;
    g_asagiri_last_present_frame = 0;
    pm_unlock(&g_asagiri_in_flight_lock);
    while (pending) {
        AsagiriPendingPresent* next = pending->next;
        free(pending);
        pending = next;
    }
    asagiri_scratch_free(&scratch);
    for (uint32_t i = 0; i < pooled; i++) {
        VkFence f = g_asagiri_fence_pool[i];
        if (f && g_vk.dev) vkDestroyFence(g_vk.dev, f, NULL);
    }
    while (leftover) {
        AsagiriInFlight* next = leftover->next;
        asagiri_fence_release(leftover->fence, !leftover->submitted_to_queue);
        asagiri_arena_free(leftover->arena);
        free(leftover);
        leftover = next;
    }
    asagiri_shaders_free(retired);
    asagiri_shader_cache_clear();
    asagiri_effects_shutdown();
    __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);
}

int nvn_asagiri_active(void) { return asagiri_active_load(); }

static void asagiri_call_leave(void) {
    __atomic_sub_fetch(&g_asagiri_active_calls, 1, __ATOMIC_SEQ_CST);
}

static int asagiri_call_enter(void) {
    if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) return 0;
    __atomic_add_fetch(&g_asagiri_active_calls, 1, __ATOMIC_SEQ_CST);
    /* Shutdown can close admission between the first load and the increment. */
    if (!__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) return 1;
    asagiri_call_leave();
    return 0;
}

/* Fills the event of one NVN object kind. Returns 0 for an internal NVN kind. */
static int asagiri_object_event_init(NvnObjKind nvn_kind, uint64_t address, uint32_t generation,
                                     asagiri_object_event* out_event) {
    if (!out_event) return 0;
    asagiri_object_kind kind;
    size_t payload_size = 0;
    if (!asagiri_object_type((uint32_t)nvn_kind, &kind, &payload_size)) return 0;
    *out_event = (asagiri_object_event){.size = (uint32_t)sizeof *out_event,
                                        .version = ASAGIRI_INTERFACE_VERSION,
                                        .kind = kind,
                                        .address = address,
                                        .generation = generation};
    return 1;
}

static asagiri* asagiri_range_admit(void);
static void asagiri_range_leave(void);

void nvn_asagiri_object_changed(NvnObjKind nvn_kind, uint64_t address, uint32_t generation) {
    asagiri_object_event event;
    if (!asagiri_object_event_init(nvn_kind, address, generation, &event)) return;
    asagiri* instance = asagiri_range_admit();
    if (!instance) return;
    const asagiri_result result = asagiri_object_changed(instance, &event);
    asagiri_range_leave();
    if (result != ASAGIRI_RESULT_OK)
        WARN("asagiri: object_changed failed kind=%u address=%llx generation=%u (result %d)\n", (unsigned)nvn_kind,
             (unsigned long long)address, (unsigned)generation, (int)result);
}

void nvn_asagiri_object_removed(NvnObjKind nvn_kind, uint64_t address, uint32_t generation) {
    asagiri_object_event event;
    if (!asagiri_object_event_init(nvn_kind, address, generation, &event)) return;
    asagiri* instance = asagiri_range_admit();
    if (!instance) return;
    const asagiri_result result = asagiri_object_removed(instance, &event);
    if (nvn_kind == NVN_OBJ_PROGRAM) nvn_asagiri_shader_cache_remove(address);
    asagiri_range_leave();
    if (result != ASAGIRI_RESULT_OK)
        WARN("asagiri: object_removed failed kind=%u address=%llx generation=%u (result %d)\n", (unsigned)nvn_kind,
             (unsigned long long)address, (unsigned)generation, (int)result);
}

int nvn_asagiri_fallen_back(void) {
    return __atomic_load_n(&g_asagiri_fallen_back, __ATOMIC_ACQUIRE) != 0;
}

static const asagiri_submission_target g_asagiri_present_target = {
    .size = (uint32_t)sizeof(asagiri_submission_target),
    .version = ASAGIRI_INTERFACE_VERSION,
    .name = NVN_ASAGIRI_PRESENT_TARGET_NAME,
    .entry_layout = (uint32_t)VK_IMAGE_LAYOUT_UNDEFINED,
    .exit_layout = (uint32_t)VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
};

#ifdef SNX_ASAGIRI_TEST_NO_EFFECTS
int asagiri_effects_prepare_submission(NvnAsagiriBuffer* buffers, uint32_t count, AsagiriEffectFrameState* out_state) {
    (void)buffers;
    (void)count;
    if (out_state) memset(out_state, 0, sizeof *out_state);
    return 1;
}
int asagiri_effects_store_frame(uint64_t sync_token, uint64_t frame_number, const AsagiriEffectFrameState* state) {
    (void)sync_token;
    (void)frame_number;
    (void)state;
    return 0;
}
void asagiri_effects_clear_vfog_on(uint64_t sync_token) { (void)sync_token; }
int vk_vfog_direct_disabled(void) { return 0; }
int asagiri_effects_build_vfog_mute(const AsagiriEffectFrameState* state, uint8_t** out_bytes, uint32_t* out_size) {
    (void)state;
    if (out_bytes) *out_bytes = NULL;
    if (out_size) *out_size = 0;
    return 0;
}
void asagiri_effects_mark_recorded(uint64_t sync_token) { (void)sync_token; }
void asagiri_effects_retire_submission(uint64_t sync_token) { (void)sync_token; }
void asagiri_effects_on_effect_point(const char* point_name, VkCommandBuffer cb,
                                     const AsagiriEffectTargetDesc* targets, uint32_t target_count) {
    (void)point_name;
    (void)cb;
    (void)targets;
    (void)target_count;
}
void asagiri_effects_shutdown(void) {}
#endif
#ifdef SNX_ASAGIRI_TEST_NO_INSERT_AT
int asagiri_insert_at(NvnAsagiriBuffer* dst, size_t offset, const NvnAsagiriBuffer* insert) {
    if (!dst || !insert || !insert->data || insert->used == 0 || offset > dst->used) return 0;
    if (insert->used > (size_t)-1 - dst->used) return 0;
    const size_t total = dst->used + insert->used;
    if (total > dst->cap) {
        size_t cap = dst->cap ? dst->cap : 256u;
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
#endif

/* Moves lead in front of dst inside dst's buffer. 1 on success; 0 on bad arguments or out of memory (dst is
   unchanged). */
static int asagiri_prepend(NvnAsagiriBuffer* dst, const NvnAsagiriBuffer* lead) {
    return asagiri_insert_at(dst, 0, lead);
}
static int asagiri_submit_frame(const uint64_t* handles, uint32_t count, int is_frame_last,
                                uint64_t present_texture, uint32_t present_generation) {
    asagiri* instance = asagiri_instance_load();
    if (!instance || !nvn_asagiri_active() || nvn_asagiri_fallen_back()) return 0;
    if (count == 0) return 0;
    if (!handles) {
        WARN("asagiri: submit frame refused: no handles\n");
        return 0;
    }
    AsagiriSubmitScratch scratch;
    AsagiriInFlight* entry = calloc(1, sizeof *entry);
    if (!entry || !asagiri_scratch_take(count, &scratch)) {
        WARN("asagiri: out of memory for %u frame handles\n", count);
        free(entry);
        return 0;
    }
    NvnAsagiriBuffer* buffers = scratch.buffers;
    asagiri_command_list* cmd_lists = scratch.cmd_lists;
    VkFence fence = VK_NULL_HANDLE;
    const VkResult fence_result = asagiri_fence_acquire(&fence);
    if (fence_result != VK_SUCCESS || fence == VK_NULL_HANDLE) {
        WARN("asagiri: cannot acquire submission fence (result %d)\n", (int)fence_result);
        free(entry);
        asagiri_scratch_put(&scratch);
        return 0;
    }
    NvnListStore* store = nvn_asagiri_lists_store();
    PMutex* lists_lock = nvn_asagiri_lists_lock();
    NvnAsagiriStats stats = {0};
    const NvnAsagiriSerializer serializer = {.store = store, .stats = &stats};
    int serialized = 1;
    for (uint32_t i = 0; i < count; i++) {
        pm_lock(lists_lock);
        const NvnOpList* list = nvn_list_find(store, handles[i]);
        const int ok = list && nvn_asagiri_serialize_list(&buffers[i], list, list->side, &serializer);
        pm_unlock(lists_lock);
        if (!list) {
            WARN("asagiri: serialize failed: frame handle %llx is not a live list\n", (unsigned long long)handles[i]);
            serialized = 0;
            break;
        }
        if (!ok || stats.budget_exhausted) {
            if (stats.budget_exhausted)
                WARN("asagiri: serialize failed for frame handle %llx: op budget exhausted\n",
                     (unsigned long long)handles[i]);
            else
                WARN("asagiri: serialize failed for frame handle %llx\n", (unsigned long long)handles[i]);
            serialized = 0;
            break;
        }
    }
    AsagiriEffectFrameState effect_state = {0};
    if (serialized) (void)asagiri_effects_prepare_submission(buffers, count, &effect_state);
    if (serialized) {
        NvnAsagiriBuffer lead = {0};
        const int emitted = nvn_asagiri_emit_bind_target_name(&lead, present_texture, present_generation,
                                                              NVN_ASAGIRI_PRESENT_TARGET_NAME);
        if (!emitted || !asagiri_prepend(&buffers[0], &lead)) {
            WARN("asagiri: cannot emit the present target bind\n");
            serialized = 0;
        }
        free(lead.data);
    }
    if (!serialized) {
        asagiri_scratch_put(&scratch);
        asagiri_fence_release(fence, 1);
        free(entry);
        asagiri_drain_pending_writes(instance);
        __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
        return 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        cmd_lists[i].size = sizeof(asagiri_command_list);
        cmd_lists[i].version = ASAGIRI_INTERFACE_VERSION;
        cmd_lists[i].data = buffers[i].data;
        cmd_lists[i].length = buffers[i].used;
    }
    const uint64_t frame_number = ++g_asagiri_frame_number;
    AsagiriPendingPresent* present = NULL;
    if (is_frame_last) {
        present = calloc(1, sizeof *present);
        if (!present) {
            WARN("asagiri: out of memory for the pending present of frame %llu\n",
                 (unsigned long long)frame_number);
            asagiri_scratch_put(&scratch);
            asagiri_fence_release(fence, 1);
            free(entry);
            return 0;
        }
        present->frame_number = frame_number;
    }
    entry->fence = fence;
    const uint64_t sync_token = asagiri_in_flight_add(entry);
    if (present) {
        pm_lock(&g_asagiri_in_flight_lock);
        present->next = g_asagiri_pending_presents;
        g_asagiri_pending_presents = present;
        pm_unlock(&g_asagiri_in_flight_lock);
    }
    const int stored = asagiri_effects_store_frame(sync_token, frame_number, &effect_state);
    uint8_t* mute_bytes = NULL;
    uint32_t mute_size = 0;
    asagiri_host_buffer_bind mute_bind = {0};
    /* The mute needs a stored state and an enabled direct path; vk_vfog_direct_disabled takes no lock. A mute build
       failure clears the stored vfog_on through asagiri_effects_clear_vfog_on, which takes only
       g_asagiri_effect_lock. Lock order: never hold g_asagiri_effect_lock while taking vk_lock, and never the reverse.
       The engine owns mute_bytes and frees it after asagiri_submission_submit returns; the lib copies it during the
       call. */
    const int mute_wanted = stored && !vk_vfog_direct_disabled();
    if (mute_wanted && asagiri_effects_build_vfog_mute(&effect_state, &mute_bytes, &mute_size) && mute_bytes &&
        mute_size >= VFOG_BANK3_MUTE_MIN) {
        mute_bind = (asagiri_host_buffer_bind){.stage = ASAGIRI_EFFECT_BIND_STAGE_FRAGMENT,
                                               .slot = 0u,
                                               .size = mute_size,
                                               .data = mute_bytes};
    } else {
        free(mute_bytes);
        mute_bytes = NULL;
        mute_size = 0;
        if (mute_wanted) asagiri_effects_clear_vfog_on(sync_token);
    }
    const int have_mute = mute_bind.data != NULL;
    const asagiri_submission submission = {
        .size = sizeof(asagiri_submission),
        .version = ASAGIRI_INTERFACE_VERSION,
        .command_lists = cmd_lists,
        .command_list_count = count,
        .sync_token = sync_token,
        .wait_semaphores = NULL,
        .wait_semaphore_count = 0,
        .signal_semaphores = NULL,
        .signal_semaphore_count = 0,
        .targets = &g_asagiri_present_target,
        .target_count = 1,
        .frame_number = frame_number,
        .completion_fence = (asagiri_vulkan_handle)(uintptr_t)fence,
        .is_frame_last = is_frame_last ? 1u : 0u,
        .host_buffer_count = have_mute ? 1u : 0u,
        .host_buffers = have_mute ? &mute_bind : NULL,
    };
    const char* reason = NULL;
    pm_lock(&g_asagiri_in_flight_lock);
    g_asagiri_current_submission = entry;
    pm_unlock(&g_asagiri_in_flight_lock);
    vk_rec_sync();
    const asagiri_result result = asagiri_submission_submit(instance, &submission, &reason);
    free(mute_bytes);
    pm_lock(&g_asagiri_in_flight_lock);
    g_asagiri_current_submission = NULL;
    pm_unlock(&g_asagiri_in_flight_lock);
    asagiri_scratch_put(&scratch);
    if (result == ASAGIRI_RESULT_OK) {
        if (is_frame_last) g_asagiri_last_present_frame = frame_number;
        return 1;
    }
    if (result == ASAGIRI_RESULT_UNSUPPORTED) {
        WARN("asagiri: submission unsupported: %s\n", reason ? reason : "(no reason)");
        asagiri_drain_pending_writes(instance);
        __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
    } else {
        WARN("asagiri: submission failed (result %d): %s\n", (int)result, reason ? reason : "(no reason)");
    }
    pm_lock(&g_asagiri_in_flight_lock);
    int queued = 0;
    const VkFence failed_fence = asagiri_in_flight_take(sync_token, &queued);
    if (present) asagiri_present_take_locked(frame_number);
    AsagiriShaderEntry* ready = asagiri_retired_shaders_take_ready_locked();
    pm_unlock(&g_asagiri_in_flight_lock);
    asagiri_shaders_free(ready);
    if (!queued) {
        asagiri_effects_retire_submission(sync_token);
        asagiri_fence_release(failed_fence, 1);
        return 0;
    }
    /* Queued work can still use the slot resources: wait outside the lock, then retire only after confirmation. */
    const VkResult wait_result = asagiri_fence_wait(failed_fence);
    if (!asagiri_fence_complete(wait_result)) {
        WARN("asagiri: cannot confirm completion of failed submit, retaining fence and effect slot (result %d)\n",
             (int)wait_result);
        return 0;
    }
    asagiri_effects_retire_submission(sync_token);
    if (failed_fence && g_vk.dev) vkDestroyFence(g_vk.dev, failed_fence, NULL);
    return 0;
}

int nvn_asagiri_submit_frame(const uint64_t* handles, uint32_t count, int is_frame_last, uint64_t present_texture,
                             uint32_t present_generation) {
    if (!asagiri_call_enter()) return 0;
    const int submitted =
        asagiri_submit_frame(handles, count, is_frame_last, present_texture, present_generation);
    asagiri_call_leave();
    return submitted;
}

/* The range helpers: Asagiri is told about guest CPU reads and writes of memory ranges. No caller may hold objs_lock,
   the alias lock or g_wchg_lock at these calls, so the CPU variants collect the aliases first. Reads may run under
   vk_lock; writes deferred under it are flushed in vk_let_go. */
#define ASAGIRI_ALIAS_STACK_MAX 16u /* GPU alias spans held on the stack before a heap list */

typedef struct {
    uint64_t gva, length;
} AsagiriAliasSpan;

typedef struct {
    AsagiriAliasSpan stack[ASAGIRI_ALIAS_STACK_MAX];
    AsagiriAliasSpan* spans;
    size_t count;
    size_t capacity;
    int failed;
} AsagiriAliasCollector;

/* The gmmu_aliases callback: runs under the alias lock and only appends to the list. */
static void asagiri_alias_collect(void* ctx, uint64_t gva, uint64_t n) {
    AsagiriAliasCollector* collector = ctx;
    if (!collector || collector->failed || !n) return;
    if (collector->count == collector->capacity) {
        if (collector->capacity > SIZE_MAX / 2u / sizeof *collector->spans) {
            collector->failed = 1;
            return;
        }
        const size_t capacity = collector->capacity * 2u;
        AsagiriAliasSpan* grown;
        if (collector->spans == collector->stack) {
            grown = malloc(capacity * sizeof *grown);
            if (grown) memcpy(grown, collector->stack, collector->count * sizeof *grown);
        } else {
            grown = realloc(collector->spans, capacity * sizeof *grown);
        }
        if (!grown) {
            collector->failed = 1;
            return;
        }
        collector->spans = grown;
        collector->capacity = capacity;
    }
    collector->spans[collector->count].gva = gva;
    collector->spans[collector->count].length = n;
    collector->count++;
}

#define ASAGIRI_DEFERRED_MAX 32u
typedef enum {
    ASAGIRI_DEFERRED_WRITE = 0,
    ASAGIRI_DEFERRED_WRITE_ALL = 1
} AsagiriDeferredKind;
typedef struct {
    uint64_t gva;
    uint64_t len;
    AsagiriDeferredKind kind;
} AsagiriDeferredCall;
typedef struct {
    AsagiriDeferredCall calls[ASAGIRI_DEFERRED_MAX];
    uint32_t count;
    int write_all; /* an overflowed write call collapsed to the all-range report */
} AsagiriDeferredQueue;
static _Thread_local AsagiriDeferredQueue t_asagiri_deferred;

/* Takes a range admission on the shutdown gate: NULL when the bridge is inactive, fallen back or shutting down. */
static asagiri* asagiri_range_admit(void) {
    if (!nvn_asagiri_active() || nvn_asagiri_fallen_back()) return NULL;
    if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) return NULL;
    __atomic_add_fetch(&g_asagiri_active_calls, 1, __ATOMIC_SEQ_CST);
    /* The second load closes the race with shutdown's store: seq_cst orders the flag and the counter. */
    if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST) || nvn_asagiri_fallen_back()) {
        __atomic_sub_fetch(&g_asagiri_active_calls, 1, __ATOMIC_SEQ_CST);
        return NULL;
    }
    asagiri* instance = asagiri_instance_load();
    if (!instance || !nvn_asagiri_active()) {
        __atomic_sub_fetch(&g_asagiri_active_calls, 1, __ATOMIC_SEQ_CST);
        return NULL;
    }
    return instance;
}

static void asagiri_range_leave(void) {
    __atomic_sub_fetch(&g_asagiri_active_calls, 1, __ATOMIC_SEQ_CST);
}

int nvn_asagiri_target_acquire(const char* name, NvnAsagiriTarget* out) {
    if (!out) {
        WARN("asagiri: target_acquire refused: output target is NULL\n");
        return 0;
    }
    *out = (NvnAsagiriTarget){0};
    if (!name || !*name) {
        WARN("asagiri: target_acquire refused: target name is empty\n");
        return 0;
    }
    asagiri* instance = asagiri_range_admit();
    if (!instance) return 0;
    asagiri_target target = {
        .size = (uint32_t)sizeof target,
        .version = ASAGIRI_INTERFACE_VERSION,
        .name = name,
    };
    const asagiri_result result = asagiri_target_acquire(instance, &target);
    asagiri_range_leave();
    if (result == ASAGIRI_RESULT_OK) {
        out->name = name;
        out->image = target.image;
        out->semaphore = target.semaphore;
        out->layout = target.layout;
        out->width = target.width;
        out->height = target.height;
        return 1;
    }
    if (result == ASAGIRI_RESULT_UNSUPPORTED)
        LOG_LIMIT(1, "asagiri: target_acquire is unsupported, the legacy path stays\n");
    else
        WARN("asagiri: target_acquire failed for target %s (result %d)\n", name, (int)result);
    return 0;
}

void nvn_asagiri_target_release(NvnAsagiriTarget* target) {
    if (!target) {
        WARN("asagiri: target_release refused: target is NULL\n");
        return;
    }
    if (!target->name || !*target->name) {
        WARN("asagiri: target_release refused: target name is empty\n");
        return;
    }
    asagiri* instance = asagiri_range_admit();
    if (!instance) return;
    const asagiri_target wire = {
        .size = (uint32_t)sizeof wire,
        .version = ASAGIRI_INTERFACE_VERSION,
        .name = target->name,
        .image = target->image,
        .semaphore = target->semaphore,
        .layout = target->layout,
        .width = target->width,
        .height = target->height,
    };
    const asagiri_result result = asagiri_target_release(instance, &wire);
    asagiri_range_leave();
    if (result != ASAGIRI_RESULT_OK)
        WARN("asagiri: target_release failed for target %s (result %d)\n", target->name, (int)result);
}

int nvn_asagiri_present_frame(const int32_t crop[4]) {
    if (!asagiri_call_enter()) return 0;
    int presented = 0;
    const uint64_t frame_number = g_asagiri_last_present_frame;
    if (frame_number && asagiri_present_wait(frame_number)) {
        NvnAsagiriTarget target;
        if (nvn_asagiri_target_acquire(NVN_ASAGIRI_PRESENT_TARGET_NAME, &target)) {
            presented = target.image && target.width && target.height
                            ? vk_present_external_image((VkImage)(uintptr_t)target.image,
                                                        (VkSemaphore)(uintptr_t)target.semaphore, &target.layout,
                                                        target.width, target.height, 0, 1, crop)
                            : 0;
            if (presented) {
                vk_lock();
                vk_finish();
                vk_unlock();
            }
            nvn_asagiri_target_release(&target);
        }
    }
    asagiri_call_leave();
    return presented;
}

/* Sends one range to Asagiri on an admitted instance. A refusal logs once for UNSUPPORTED and warns for every
   other error result; neither latches the fallback. */
static void asagiri_range_send_admitted(asagiri* instance, uint64_t address, uint64_t length, int is_write) {
    const asagiri_range range = {.size = (uint32_t)sizeof range,
                                 .version = ASAGIRI_INTERFACE_VERSION,
                                 .address = address,
                                 .length = length};
    const asagiri_result result =
        is_write ? asagiri_range_need_write(instance, &range) : asagiri_range_need_read(instance, &range);
    if (result == ASAGIRI_RESULT_OK) return;
    if (result == ASAGIRI_RESULT_UNSUPPORTED) {
        if (is_write)
            LOG_LIMIT(1, "asagiri: range_need_write is unsupported, the legacy path stays\n");
        else
            LOG_LIMIT(1, "asagiri: range_need_read is unsupported, the legacy path stays\n");
        return;
    }
    WARN("asagiri: range_need_%s failed address=%llx length=%llx (result %d)\n", is_write ? "write" : "read",
         (unsigned long long)address, (unsigned long long)length, (int)result);
}

static void asagiri_range_send(uint64_t address, uint64_t length, int is_write) {
    asagiri* instance = asagiri_range_admit();
    if (!instance) return;
    asagiri_range_send_admitted(instance, address, length, is_write);
    asagiri_range_leave();
}

void nvn_asagiri_range_need_read(uint64_t address, uint64_t length) {
    if (!address || !length) return;
    asagiri* instance = asagiri_range_admit();
    if (!instance) return;
    uint64_t offset = 0;
    while (offset < length) {
        uint64_t cpu = 0;
        const uint64_t run = gmmu_run(address + offset, length - offset, &cpu);
        if (!run) {
            LOG_LIMIT(1, "asagiri: range_need_read skipped unmapped address=%llx length=%llx\n",
                      (unsigned long long)(address + offset), (unsigned long long)(length - offset));
            const uint64_t skip = GMMU_PAGE_SIZE - ((address + offset) & GMMU_PAGE_MASK);
            const uint64_t remaining = length - offset;
            offset += skip < remaining ? skip : remaining;
            continue;
        }
        if (!vk_own_land_active() && __atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE)) {
            vk_lock();
            const int owned = asagiri_own_has_asagiri_locked(cpu, run);
            vk_unlock();
            if (owned) own_acquire(cpu, run);
        }
        asagiri_range_send_admitted(instance, address + offset, run, 0);
        offset += run;
    }
    asagiri_range_leave();
}

/* Drops ownership of the bytes an overwrite replaces, under vk_lock: stale traps go without landing. */
static void asagiri_own_drop_range(uint64_t address, uint64_t length) {
    if (!__atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE) || vk_own_land_active()) return;
    vk_lock();
    if (address == ASAGIRI_RANGE_ALL_ADDRESS && length == ASAGIRI_RANGE_ALL_LENGTH) {
        if (AS_END > AS_BASE) asagiri_own_drop_asagiri_locked(AS_BASE, AS_END - AS_BASE);
    } else {
        uint64_t offset = 0;
        while (offset < length) {
            uint64_t cpu = 0;
            const uint64_t run = gmmu_run(address + offset, length - offset, &cpu);
            if (!run) {
                const uint64_t skip = GMMU_PAGE_SIZE - ((address + offset) & GMMU_PAGE_MASK);
                const uint64_t remaining = length - offset;
                offset += skip < remaining ? skip : remaining;
                continue;
            }
            asagiri_own_drop_asagiri_locked(cpu, run);
            offset += run;
        }
    }
    vk_unlock();
}

/* Drops ownership of a CPU span, under vk_lock: stale traps go without landing. */
static void asagiri_own_drop_cpu(uint64_t cpu_address, uint64_t length) {
    if (!cpu_address || !length) return;
    if (!__atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE) || vk_own_land_active()) return;
    vk_lock();
    asagiri_own_drop_asagiri_locked(cpu_address, length);
    vk_unlock();
}

void nvn_asagiri_range_need_write(uint64_t address, uint64_t length) {
    if (!address || !length) return;
    asagiri_own_drop_range(address, length);
    asagiri_range_send(address, length, 1);
}

void nvn_asagiri_range_need_read_all(void) {
    asagiri_range_send(ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH, 0);
}

void nvn_asagiri_range_need_write_all(void) {
    asagiri_own_drop_range(ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH);
    asagiri_range_send(ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH, 1);
}

static void asagiri_range_send_cpu(uint64_t cpu_address, uint64_t length, int is_write) {
    if (!cpu_address || !length) return;
    asagiri* instance = asagiri_range_admit();
    if (!instance) return;
    AsagiriAliasCollector collector = {0};
    collector.spans = collector.stack;
    collector.capacity = ASAGIRI_ALIAS_STACK_MAX;
    gmmu_aliases(cpu_address, length, asagiri_alias_collect, &collector);
    if (collector.failed) {
        WARN("asagiri: out of memory to collect the GPU aliases of cpu=%llx length=%llx\n",
             (unsigned long long)cpu_address, (unsigned long long)length);
    } else {
        for (size_t i = 0; i < collector.count; i++) {
            if (!collector.spans[i].gva || !collector.spans[i].length) continue;
            asagiri_range_send_admitted(instance, collector.spans[i].gva, collector.spans[i].length, is_write);
        }
    }
    if (collector.spans != collector.stack) free(collector.spans);
    asagiri_range_leave();
}

void nvn_asagiri_range_need_read_cpu(uint64_t cpu_address, uint64_t length) {
    asagiri_range_send_cpu(cpu_address, length, 0);
}

void nvn_asagiri_range_need_write_cpu(uint64_t cpu_address, uint64_t length) {
    asagiri_own_drop_cpu(cpu_address, length);
    asagiri_range_send_cpu(cpu_address, length, 1);
}

static int asagiri_range_defer_open(void) {
    return nvn_asagiri_active() && !nvn_asagiri_fallen_back() &&
           !__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST);
}

static void asagiri_range_defer_enqueue(AsagiriDeferredKind kind, uint64_t gva, uint64_t len) {
    if (!asagiri_range_defer_open()) return;
    if (t_asagiri_deferred.count < ASAGIRI_DEFERRED_MAX) {
        AsagiriDeferredCall* call = &t_asagiri_deferred.calls[t_asagiri_deferred.count++];
        call->kind = kind;
        call->gva = gva;
        call->len = len;
        return;
    }
    t_asagiri_deferred.write_all = 1;
}

static void asagiri_range_defer_cpu(uint64_t cpu_address, uint64_t length) {
    if (!cpu_address || !length || !asagiri_range_defer_open()) return;
    AsagiriAliasCollector collector = {0};
    collector.spans = collector.stack;
    collector.capacity = ASAGIRI_ALIAS_STACK_MAX;
    gmmu_aliases(cpu_address, length, asagiri_alias_collect, &collector);
    if (collector.failed) {
        t_asagiri_deferred.write_all = 1;
    } else {
        for (size_t i = 0; i < collector.count; i++) {
            if (!collector.spans[i].gva || !collector.spans[i].length) continue;
            asagiri_range_defer_enqueue(ASAGIRI_DEFERRED_WRITE, collector.spans[i].gva, collector.spans[i].length);
        }
    }
    if (collector.spans != collector.stack) free(collector.spans);
}

void nvn_asagiri_range_defer_write(uint64_t address, uint64_t length) {
    if (!address || !length) return;
    asagiri_own_drop_range(address, length);
    asagiri_range_defer_enqueue(ASAGIRI_DEFERRED_WRITE, address, length);
}

void nvn_asagiri_range_defer_write_cpu(uint64_t cpu_address, uint64_t length) {
    asagiri_own_drop_cpu(cpu_address, length);
    asagiri_range_defer_cpu(cpu_address, length);
}

void nvn_asagiri_range_defer_write_all(void) {
    asagiri_own_drop_range(ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH);
    asagiri_range_defer_enqueue(ASAGIRI_DEFERRED_WRITE_ALL, ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH);
}

void nvn_asagiri_range_flush_deferred(void) {
    const AsagiriDeferredQueue pending = t_asagiri_deferred;
    t_asagiri_deferred = (AsagiriDeferredQueue){0};
    if (!pending.count && !pending.write_all) return;
    if (!nvn_asagiri_active() || nvn_asagiri_fallen_back() ||
        __atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST))
        return;
    for (uint32_t i = 0; i < pending.count; i++) {
        const AsagiriDeferredCall* call = &pending.calls[i];
        if (call->kind == ASAGIRI_DEFERRED_WRITE)
            asagiri_range_send(call->gva, call->len, 1);
        else
            asagiri_range_send(ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH, 1);
    }
    if (pending.write_all) asagiri_range_send(ASAGIRI_RANGE_ALL_ADDRESS, ASAGIRI_RANGE_ALL_LENGTH, 1);
}
#else
int nvn_asagiri_start(void) { return 1; }
void nvn_asagiri_shutdown(void) {}
int nvn_asagiri_active(void) { return 0; }
int nvn_asagiri_submit_frame(const uint64_t* handles, uint32_t count, int is_frame_last, uint64_t present_texture,
                             uint32_t present_generation) {
    (void)handles;
    (void)count;
    (void)is_frame_last;
    (void)present_texture;
    (void)present_generation;
    return 0;
}
int nvn_asagiri_fallen_back(void) { return 0; }
int nvn_asagiri_target_acquire(const char* name, NvnAsagiriTarget* target) {
    (void)name;
    if (target) *target = (NvnAsagiriTarget){0};
    return 0;
}
void nvn_asagiri_target_release(NvnAsagiriTarget* target) { (void)target; }
int nvn_asagiri_present_frame(const int32_t crop[4]) {
    (void)crop;
    return 0;
}
void nvn_asagiri_shader_cache_remove(uint64_t program_address) { (void)program_address; }
void nvn_asagiri_range_need_read(uint64_t address, uint64_t length) {
    (void)address;
    (void)length;
}
void nvn_asagiri_range_need_write(uint64_t address, uint64_t length) {
    (void)address;
    (void)length;
}
void nvn_asagiri_range_need_read_cpu(uint64_t cpu_address, uint64_t length) {
    (void)cpu_address;
    (void)length;
}
void nvn_asagiri_range_need_write_cpu(uint64_t cpu_address, uint64_t length) {
    (void)cpu_address;
    (void)length;
}
void nvn_asagiri_range_need_read_all(void) {}
void nvn_asagiri_range_need_write_all(void) {}
void nvn_asagiri_range_defer_write(uint64_t address, uint64_t length) {
    (void)address;
    (void)length;
}
void nvn_asagiri_range_defer_write_cpu(uint64_t cpu_address, uint64_t length) {
    (void)cpu_address;
    (void)length;
}
void nvn_asagiri_range_defer_write_all(void) {}
void nvn_asagiri_range_flush_deferred(void) {}
void nvn_asagiri_object_changed(NvnObjKind nvn_kind, uint64_t address, uint32_t generation) {
    (void)nvn_kind;
    (void)address;
    (void)generation;
}
void nvn_asagiri_object_removed(NvnObjKind nvn_kind, uint64_t address, uint32_t generation) {
    (void)nvn_kind;
    (void)address;
    (void)generation;
}
#endif
