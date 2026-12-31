# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the Vulkan buffer cache allocation, copy, retirement and reset paths against a mock VMA."""
from pathlib import Path
import subprocess
import sys
import tempfile

from vulkan_sample import between, function

src = Path(__file__).resolve().parents[1] / "src"
text = (src / "nx/gpu/vk/buffer.c").read_text()
head = r"""
#include <assert.h>
#include <stdlib.h>
#include "nx/gpu/vk/uma_own.h"
#include "nx/gpu/vk/out_pool.h"
static OutPool g_out_pool;
#include "nx/gpu/vk/own_arena.h"
typedef uint64_t u64, VkBuffer, VmaAllocation;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint8_t u8;
typedef struct { u64 adds, gain_gen; u8 disjoint; } VkBufPending;
typedef struct { u64 srcOffset, dstOffset, size; } VkBufferCopy;
typedef struct { u64 sType, size, usage, sharingMode; } VkBufferCreateInfo;
typedef struct { int usage, flags, requiredFlags; } VmaAllocationCreateInfo;
typedef struct { void* pMappedData; } VmaAllocationInfo;
static u8 mapped_bytes[512];
static int g_perf_uma_own, map_fail, ends, copies, barriers;
#define vk_is_uma() 1
enum {
    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT = 1, VMA_ALLOCATION_CREATE_MAPPED_BIT = 2,
    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT = 1, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT = 2,
    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT = 4,

    VK_SUCCESS = 0, VK_NULL_HANDLE = 0, VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
    VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
    VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT,
    VK_BUFFER_USAGE_TRANSFER_SRC_BIT = 1u << 12, VK_BUFFER_USAGE_TRANSFER_DST_BIT = 1u << 13,
    VK_SHARING_MODE_EXCLUSIVE, VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE
};
static struct { int vma; } g_vk;
#include "nx/gpu/vk/perf_small.h"
#include "nx/gpu/vk/vcache.h"
int g_perf_small;
static int g_perf_vcache;
static u64 vk_vcache_reclaim(u32 before, u64 want) { (void)before; (void)want; return 0; }
static void vk_vcache_shutdown(void) {}
static void* g_held_exact[2048];
static int g_perf_own_arena, g_perf_times, g_perf_probes, g_patch_hash, fail;
static u32 g_vk_present = 2, g_nvb = 9;
static u64 done, allocated, destroyed, deferred, g_copy_owned, tracked, bytes;
static VkBufferCopy copy;
static u8 stage[16];
static u64 vk_stage_align(void) { return 16; }
static u64 vk_submit_number(void) { return 14; }
static u64 vk_submit_done(void) { return done; }
static u8* vk_stage_upload(u64 n, u64 al, VkBuffer* b, u64* o) {
    assert(n <= sizeof stage && al == 16);
    *b = 99;
    *o = 64;
    return stage;
}
static int create(const VkBufferCreateInfo* info, VkBuffer* buf, VmaAllocation* mem, const VmaAllocationCreateInfo* aci,
                  VmaAllocationInfo* mapping) {
    assert(info->usage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    assert(info->usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    if (mapping) {
        assert(aci->requiredFlags == 7 && aci->flags == 3);
        if (map_fail) return -1;
        mapping->pMappedData = mapped_bytes;
    }
    if (fail && info->size == OWN_BYTES) return -1;
    *buf = *mem = ++allocated;
    return 0;
}
#define vmaCreateBuffer(v,b,a,h,m,p) ((void)(v), (void)(a), create(b,h,m,a,p))
#define vmaDestroyBuffer(v,b,m) do { assert((b) == (m) && (b)); ++destroyed; } while (0)
#define vk_mem_track(m) do { assert(m); ++tracked; } while (0)
#define vk_mem_untrack(m) do { assert(m); --tracked; } while (0)
#define vk_defer_buffer(b,m) do { assert((b) == (m) && (b) != 3); ++deferred; } while (0)
#define vk_defer_bytes(n) (bytes += (n))
#define vk_buf_writable_abort() ((void)0)
#define vk_buf_mapping_changed() ((void)0)
static int g_perf_stage_memo;
static u64 g_buf_retire_gen;
#define vb_free(i) (g_vb[i].len = 0)
#define own_uses(i) NULL
#define vk_perf_own_drop(n) ((void)(n))
#define perf_mem_alloc(...) ((void)0)
#define copy_stats_on() 0
enum { PK_PATCH, PK_OWN };
static int own_copies;
#define vk_perf_copy(kind) (own_copies += (kind) == PK_OWN)
#define vk_perf_copy_bytes(...) ((void)0)
#define vk_render_end() (++ends)
#define copy_barrier(...) (++barriers)
#define readwatch_gpu_bracket(...) ((void)0)
#define rec_CmdCopyBuffer(c,s,b,n,r) do { assert((s) == 99 && (b) && (n) == 1); copies++; copy = *(r); } while (0)
"""
cases = r"""
static Vb* make(u32 i, u64 len) {
    Vb* e = &g_vb[i];
    e->len = len;
    assert(make_own_(i, 99, 512, NULL, 0));
    assert(e->own && copy.dstOffset == e->off && copy.srcOffset == 512 && copy.size == len);
    return e;
}
int main(void) {
    assert(make(1, 64)->mem == 1 && !g_own_arena.slots);
    g_perf_own_arena = fail = 1;
    assert(make(2, 64)->mem == 2 && !g_own_arena.slots);
    fail = 0;
    Vb* a = make(3, 64);
    Vb* b = make(4, 64);
    assert(a->own_arena && b->own_arena && !a->mem && !b->mem && a->buf == b->buf && a->buf == 3);
    assert(!a->off && b->off == 256 && b->arena_cap == 256);
    const u8 src[] = {1, 2, 3, 4, 5, 6};
    Patch patch = {.n = 1, .bytes = 4, .src = src, .r = {{0, 2, 4}}};
    assert(patch_apply(b, &patch) && !memcmp(stage, src + 2, 4));
    assert(copy.dstOffset == 258 && copy.srcOffset == 64 && patch.r[0].dstOffset == 2);
    assert(make(5, 65537)->mem == 4);
    assert(vk_buf_reclaim(3, UINT64_MAX) == 65665 && bytes == 65665 && deferred == 3);
    assert(g_own.n == 2 && g_own.head == 3 && g_own.tail == 4);
    b->shash_ok = 1;
    drop_own(4);
    assert(!b->shash_ok);
    g_own_arena.slots->bump = OWN_BYTES;
    done = 13;
    assert(make(6, 64)->mem == 5);
    done = 14;
    assert(make(7, 64)->off == 256 && allocated == 5);
    g_perf_small = PSM_HELD_EXACT;
    g_held_exact[3] = g_held_exact;
    vk_buf_forget_all();
    assert(!g_held_exact[3]);
    assert(!g_own.n && deferred == 4 && !destroyed);
    assert(make(8, 65536)->buf == 3 && !g_vb[8].off && allocated == 5);
    vk_buf_forget_all();
    vk_buf_arena_destroy();
    vk_buf_arena_destroy();
    assert(!g_own_arena.slots && destroyed == 1 && tracked == deferred);
    assert(own_copies == 8); /* make() calls only, excluding the patch */
    own_copies = 0;
    g_perf_uma_own = 1;
    copy.size = 0;
    for (u32 i = 1; i <= 2; ++i) {
        u8 payload[64];
        memset(payload, i, sizeof payload);
        g_vb[i].len = sizeof payload;
        assert(make_own_(i, 99, 512, payload, 0));
        assert(g_vb[i].own_arena && g_vb[i].off == (i - 1) * 256);
        assert(!memcmp(mapped_bytes + g_vb[i].off, payload, sizeof payload) && !copy.size);
    }
    assert(mapped_bytes[0] == 1 && !own_copies);
    vk_buf_forget_all();
    vk_buf_arena_destroy();
    map_fail = 1;
    g_vb[1].len = sizeof src;
    assert(make_own_(1, 99, 512, src, 0) && copy.size == sizeof src);
    vk_buf_forget_all();
    vk_buf_arena_destroy();

    assert(own_copies == 1);
    g_perf_uma_own = 2;
    ends = copies = barriers = own_copies = 0;
    g_vb[1].len = sizeof src;
    const u64 before = allocated;
    assert(!make_own_(1, 99, 512, NULL, 1));
    assert(!g_own_arena.slots && allocated == before && !g_vb[1].own);
    g_perf_own_arena = 0;
    assert(!make_own_(1, 99, 512, src, 1)); /* standalone mapping failure */
    assert(allocated == before && !g_own.n);
    g_perf_own_arena = 1;
    done = 13;
    assert(!make_own_(1, 99, 512, src, 1)); /* first arena allocation is unmapped */
    OwnArena* slots = g_own_arena.slots;
    assert(slots && !g_own_arena.mapped && slots->bump == OWN_MIN && slots->head == 1);
    assert(!make_own_(1, 99, 512, src, 1)); /* retry must not take another slot */
    assert(slots->bump == OWN_MIN && slots->tail == 1 && allocated == before + 1);
    assert(!g_vb[1].own && !g_own.n && !ends && !copies && !barriers && !own_copies);
    done = 14;
    arena_collect();
    assert(!slots->head && slots->free_head[0] == 1);
    assert(make_own_(1, 99, 512, src, 0) && g_vb[1].off == 0);
    assert(ends == 1 && copies == 1 && own_copies == 1 && barriers == 1 && slots->bump == OWN_MIN);
    vk_buf_forget_all();
    vk_buf_arena_destroy();

    map_fail = 0;
    ends = copies = barriers = own_copies = 0;
    for (int arena = 0; arena <= 1; arena++) {
        g_perf_own_arena = arena;
        g_vb[1].len = sizeof src;
        memset(mapped_bytes, 0, sizeof mapped_bytes);
        assert(make_own_(1, 99, 512, src, 1));
        assert(g_vb[1].own && g_vb[1].own_arena == arena && !memcmp(mapped_bytes, src, sizeof src));
        assert(!ends && !copies && !barriers && !own_copies);
        vk_buf_forget_all();
        vk_buf_arena_destroy();
    }
    assert(tracked == deferred);
    return 0;
}
"""
parts = [
    head, between(text, "typedef struct {\n    u64 start, len, hash, shash;", "} Vb;"),
    "static Vb g_vb[9];", between(text, "static struct {\n    u32 head, tail;\n    u32 n;", "} g_own;"),
    function(text, "static void own_link("), function(text, "static void own_unlink("),
    between(text, "static struct {\n    VkBuffer buf;\n    VmaAllocation mem;\n    OwnArena*", "} g_own_arena;"),
    function(text, "static int own_mapped("),
    function(text, "static void arena_collect("), function(text, "static int arena_take("),
    function(text, "void vk_buf_arena_destroy("), function(text, "static void own_pagehash_free("),
    function(text, "static void drop_own("),
    between(text, "#define PATCH_RUNS", "} Patch;"),
    function(text, "static int patch_apply(Vb* e, Patch* pt0) {"),
    function(text, "static int make_own_(u32 i, VkBuffer sb, u64 so, const u8* staged, int no_pass_split) {"),
    function(text, "u64 vk_buf_reclaim("), function(text, "void vk_buf_forget_all("), cases,
]
with tempfile.TemporaryDirectory() as directory:
    source = Path(directory) / "cache.c"
    exe = Path(directory) / "cache.exe"
    source.write_text("\n".join(parts))
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    print("own_arena_cache passed")
