/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Exercise the renderer's actual cache with a deterministic page tracker, recorder and Vulkan allocator. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include "nx/gpu/vk/vcache.h"

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint64_t u64;
typedef struct { u64 addr, size; } GuestSpan;
typedef struct { u64 addr, size, state, pool; } MemBlock;
enum { MS_FREE, MS_INACCESSIBLE, MS_NORMAL, VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE };
typedef void* VmaAllocation;
typedef struct { int usage; u32 requiredFlags; } VmaAllocationCreateInfo;
#define LOG(...) printf(__VA_ARGS__)
#define WARN(...) fprintf(stderr, __VA_ARGS__)
#define fatal(msg) abort()
#define AS_SIZE (48ull << 20)
#define GP(a) (g_mem + (a))
#define UCB ((VkCommandBuffer)(uintptr_t)7)
#define WW_LEAF_SHIFT 22
#define WW_LEAF_PAGES 1024u
#define WW_SUB_SHIFT 4
typedef struct { u32 sub[64], page[WW_LEAF_PAGES]; } WwLeaf;
static WwLeaf leaves[12], *g_wleaf[12];
static u32 g_wleaf_max[12], clock_now = 1, scans;
static u8 dirty[AS_SIZE >> 12];
static _Alignas(4096) u8 g_mem[AS_SIZE], staging[1 << 20];
static int g_perf_vcache = 3, g_ww = 1, g_readwatch_on, g_gpu_releases, g_gfx_any, g_held_count, g_cs_any;
static int g_gfx_img_any, g_own_any, g_out_pages, g_held_pages, release_write, unmapped, failed_scan;
static u32 g_vk_present = 1, handles, deferred, calls, begins, submits, finishes, waits, destroys, frees, allocs;
static u32 queries, stage_calls, barriers, selected, buffers, type_bits = 6, host_bits = 7, events, finished, destroyed;
static u64 sub = 1, gen = 1, alias_offset, released_bytes;
static VkResult alloc_result;
static VkBufferCopy copies[1024];
static VkPhysicalDeviceMemoryProperties mp;
static MemBlock block = {0, AS_SIZE, MS_NORMAL, 0};
static struct { int has_host_import, dev, vma; u64 host_import_align, alloc_cap; } g_vk = {1, 0, 0, 4096, 1 << 20};
static void (*dead)(void*);
static void* dead_arg;

static u32 vk_ww_now(void) { return clock_now; }
static int vk_written_since(const u8* p, u64 n, u32 since) {
    scans++;
    if (failed_scan || clock_now == UINT32_MAX) return -1;
    g_ww = 1;
    const u64 a = (u64)(p - g_mem);
    assert(a + n <= AS_SIZE && !unmapped);
    int hit = 0;
    for (u64 i = a >> 12; i < (a + n) >> 12; i++) {
        u32 l = (u32)(i / WW_LEAF_PAGES), j = (u32)i % WW_LEAF_PAGES;
        if (dirty[i]) {
            dirty[i] = 0; /* a reset scan consumes this event only once */
            g_wleaf[l] = &leaves[l];
            g_wleaf_max[l] = leaves[l].sub[j >> WW_SUB_SHIFT] = leaves[l].page[j] = ++clock_now;
        }
        if (leaves[l].page[j] > since) hit = 1;
    }
    return hit;
}
static u64 gpu_mem_generation(void) { return gen; }
static int gpu_mem_dirty_since(u64 old, u64 a, u64 n) { return old != gen && a + n <= AS_SIZE; }
static const u8* gmem_host(u64 a, u64 n) { return !unmapped && a + n <= AS_SIZE ? GP(a + alias_offset) : NULL; }
static u64 gmmu_run(u64 a, u64 n, u64* cpu) { *cpu = a + alias_offset; return unmapped ? 0 : n; }
static void mem_query(u64 a, MemBlock* b) {
    queries++;
    *b = block;
    if (b->size == 4096) b->addr = a;
}
static int vk_release_writing(void) { return release_write; }
static int vk_release_pages_hit(u64 a, u64 n) { return a && n; }
static int pend_hit(int* p, u64 a, u64 n) { return *p && a && n; }
static int vk_compute_pages_hit(u64 a, u64 n) { return a && n; }
static int vk_gfx_image_pending(u64 a, u64 n) { return a && n; }
static int range_owned(u64 a, u64 n) { return a && n; }
static int vk_rec_unknown(void) { return 0; }
static int vk_rec_submit_failed(void) { return 0; }
static u64 vk_submit_number(void) { return sub; }
static u64 vk_last_submit(void) { return sub - 1; }
static void vk_wait_submit(u64 seq) { assert(seq < sub); waits++; }
static void vk_cmd(void) {}
static void vk_submit_for_readback(void);
static void vk_finish(void);
static void vk_defer_call(void (*fn)(void*), void* arg) { assert(!dead); dead = fn; dead_arg = arg; }
static void vk_defer_buffer(VkBuffer b, VmaAllocation m) { assert(b && m); deferred++; }
static void vk_defer_bytes(u64 n) { released_bytes += n; }
static u32 tracked;
static void vk_mem_track(VmaAllocation m) { assert(m); tracked++; }
static void vk_mem_untrack(VmaAllocation m) { assert(m && tracked); tracked--; }
static void vmaGetMemoryProperties(int v, const VkPhysicalDeviceMemoryProperties** out) { (void)v; *out = &mp; }
static VkResult vmaCreateBuffer(int v, VkBufferCreateInfo* ci, VmaAllocationCreateInfo* ai,
                                VkBuffer* buf, VmaAllocation* mem, void* info) {
    assert(!v && !info && ci->size && ai->requiredFlags == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    assert(ci->usage == (VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                         VK_BUFFER_USAGE_INDEX_BUFFER_BIT));
    *buf = (VkBuffer)(uintptr_t)++handles;
    *mem = (void*)(uintptr_t)handles;
    return VK_SUCCESS;
}
static void vmaDestroyBuffer(int v, VkBuffer b, VmaAllocation m) { assert(!v && b && m); }
static VkResult vkCreateBuffer(int d, VkBufferCreateInfo* ci, void* a, VkBuffer* b) {
    const VkExternalMemoryBufferCreateInfo* ext = ci->pNext;
    assert(!d && !a && ci->usage == VK_BUFFER_USAGE_TRANSFER_SRC_BIT && ci->size);
    assert(ext && ext->handleTypes == VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT);
    *b = (VkBuffer)(uintptr_t)++handles;
    buffers++;
    return VK_SUCCESS;
}
static void vkGetBufferMemoryRequirements(int d, VkBuffer b, VkMemoryRequirements* r) {
    assert(!d && b);
    *r = (VkMemoryRequirements){4096, 4096, type_bits};
}
static VkResult vkGetMemoryHostPointerPropertiesEXT(int d, VkExternalMemoryHandleTypeFlagBits t, void* p,
                                                   VkMemoryHostPointerPropertiesEXT* hp) {
    assert(!d && t == VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT && !((uintptr_t)p & 4095));
    hp->memoryTypeBits = host_bits;
    return VK_SUCCESS;
}
static VkResult vkAllocateMemory(int d, VkMemoryAllocateInfo* ai, void* a, VkDeviceMemory* m) {
    const VkImportMemoryHostPointerInfoEXT* imp = ai->pNext;
    assert(!d && !a && imp->pHostPointer && imp->handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT);
    selected = ai->memoryTypeIndex;
    allocs++;
    if (alloc_result) return alloc_result;
    *m = (VkDeviceMemory)(uintptr_t)++handles;
    return VK_SUCCESS;
}
static VkResult vkBindBufferMemory(int d, VkBuffer b, VkDeviceMemory m, u64 off) {
    assert(!d && b && m && !off);
    return VK_SUCCESS;
}
static void vkDestroyBuffer(int d, VkBuffer b, void* a) {
    assert(!d && b && !a);
    destroyed = ++events;
    destroys++;
}
static void vkFreeMemory(int d, VkDeviceMemory m, void* a) {
    assert(!d && m && !a && destroyed == events);
    frees++;
}

static u8* vk_stage_upload(u64 n, u64 align, VkBuffer* b, u64* off) {
    assert(n <= g_vk.alloc_cap && n <= sizeof staging && align == 16 && !unmapped);
    *b = (VkBuffer)(uintptr_t)1;
    *off = 0;
    stage_calls++;
    return staging;
}
static void vk_rec_upload_begin(VkCommandBuffer cb) { assert(cb == UCB && !barriers); begins++; }
static void rec_CmdPipelineBarrier2(VkCommandBuffer cb, const VkDependencyInfo* d) {
    assert(cb == UCB && d->memoryBarrierCount == 1);
    const VkMemoryBarrier2* b = d->pMemoryBarriers;
    if (!barriers) {
        assert(b->srcStageMask & VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT);
        assert(b->dstStageMask == VK_PIPELINE_STAGE_2_COPY_BIT);
        assert(b->dstAccessMask & VK_ACCESS_2_TRANSFER_WRITE_BIT);
        if (g_vk.has_host_import) {
            assert(b->srcStageMask & VK_PIPELINE_STAGE_2_HOST_BIT);
            assert(b->srcAccessMask & VK_ACCESS_2_HOST_WRITE_BIT);
            assert(b->dstAccessMask & VK_ACCESS_2_TRANSFER_READ_BIT);
        }
    } else {
        assert(barriers == 1 && b->srcStageMask == VK_PIPELINE_STAGE_2_COPY_BIT);
        assert(b->srcAccessMask == VK_ACCESS_2_TRANSFER_WRITE_BIT && b->dstStageMask == VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT);
        assert(b->dstAccessMask == (VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT));
    }
    barriers++;
}
static void rec_CmdCopyBuffer(VkCommandBuffer cb, VkBuffer src, VkBuffer dst, u32 n, const VkBufferCopy* r) {
    assert(cb == UCB && src && dst && barriers == 1 && n == 1 && calls < 1024);
    copies[calls++] = *r;
}

#include "nx/gpu/vk/vcache.inc"

static void flush(void) {
    u32 old = calls, b = begins;
    VkCommandBuffer cb = vk_vcache_flush(UCB);
    if (old == calls) assert(!cb && !barriers && b == begins);
    else assert(cb == UCB && barriers == 2 && begins == b + 1);
    barriers = 0;
    sub++;
}
static void vk_submit_for_readback(void) { submits++; flush(); }
static void vk_finish(void) { flush(); finishes++; finished = ++events; }
static int lookup(u64 a, u64 n) {
    VkBuffer b;
    u64 off;
    if (!vk_vcache_lookup(a, n, &b, &off)) return 0;
    assert(b && off == (a & 4095));
    return 1;
}
static VcEnt* find(u64 a, u32 pages) {
    u32 idx = g_vc->tab[vc_slot(a, pages)].idx;
    return idx ? &g_vc->entries[idx] : NULL;
}

static void parser_and_guards(void) {
    int bad;
    assert(!vk_vcache_parse(NULL, &bad) && !bad);
    assert(!vk_vcache_parse("", &bad) && !bad);
    for (int i = 0; i <= 3; i++) {
        char text[] = {(char)('0' + i), 0};
        assert(vk_vcache_parse(text, &bad) == i && !bad);
    }
    const char* invalid[] = {"-1", "4", "on", "01", "1 ", " 1"};
    for (u32 i = 0; i < sizeof invalid / sizeof *invalid; i++) assert(!vk_vcache_parse(invalid[i], &bad) && bad);
    for (int i = 0; i <= 2; i += 2) {
        g_perf_vcache = i;
        assert(!lookup(4096, 8));
    }
    g_perf_vcache = 3;
    assert(!lookup(4096, 0) && !lookup(4096, VC_MAX_RANGE + 1));
    g_ww = 0;
    assert(!lookup(4096, 8));
    g_ww = 1;
    g_out_pages = g_held_pages = 1;
    int* flags[] = {&g_gpu_releases, &g_readwatch_on, &g_gfx_any, &g_held_count, &g_cs_any, &g_gfx_img_any,
                    &g_own_any, &unmapped};
    for (u32 i = 0; i < sizeof flags / sizeof *flags; i++) {
        *flags[i] = 1;
        assert(!lookup(4096, 8));
        *flags[i] = 0;
    }
    g_gpu_releases = release_write = 1;
    assert(!lookup(0, 8));
    g_gpu_releases = release_write = 0;
    assert(!g_vc && !scans);
    g_ww = -1;
    assert(lookup(4100, 8) && scans == 1);
    alias_offset = 4096;
    assert(lookup(4, 8) && g_vc->npend == 1);
    assert(lookup(4100, 8) && g_vc->npend == 2 && scans == 1);
    alias_offset = 0;
    flush();
    vk_vcache_shutdown();
}

static void table(void) {
    g_vc = calloc(1, sizeof *g_vc);
    assert(g_vc && sizeof(VcSlot) == 16);
    u64 key = 0;
    while (vc_home(key, 1) < VC_TAB_CAP - 8) key += 4096;
    for (u32 i = 0; i < 4096; i++) {
        u64 a = key + ((u64)i << 46);
        assert(vc_home(a, 1) == vc_home(key, 1));
        g_vc->tab[vc_slot(a, 1)] = (VcSlot){a, 1, i + 1};
    }
    for (u32 i = 0; i < 4096; i += 2) vc_remove(vc_slot(key + ((u64)i << 46), 1));
    u32 live = 0;
    for (u32 i = 0; i < VC_TAB_CAP; i++) live += !!g_vc->tab[i].idx;
    assert(live == 2048);
    for (u32 i = 0; i < 4096; i++)
        assert(g_vc->tab[vc_slot(key + ((u64)i << 46), 1)].idx == (i & 1 ? i + 1 : 0));
    vk_vcache_shutdown();

    assert(vc_budget() == 256ull << 20);
    mp.memoryHeapCount = 1;
    mp.memoryHeaps[0] = (VkMemoryHeap){8ull << 30, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    assert(vc_budget() == 1ull << 30);
    assert(lookup(0, 1));
    g_vc->budget = 8192;
    assert(lookup(4096, 1) && !lookup(8192, 1) && !deferred);
    flush();
    assert(lookup(0, 1) && lookup(8192, 1) && !find(4096, 1) && find(0, 1));
    assert(deferred == 1 && released_bytes == 4096 && !vk_vcache_reclaim(2, 8192));
    flush();
    assert(vk_vcache_reclaim(2, 8192) == 8192 && g_vc->count == 0);
    vk_vcache_shutdown();
}

static void pages(void) {
    const u64 a = 4 * VC_PAGE;
    u32 s = scans;
    assert(lookup(a + VC_PAGE, 8192) && lookup(a, 8192));
    flush();
    assert(scans == s + 1);
    const u32 saved = clock_now;
    dirty[5] = 1;
    u32 c = calls;
    assert(lookup(a, 8192));
    flush();
    assert(calls == c + 1 && copies[c].dstOffset == VC_PAGE && copies[c].size == VC_PAGE);
    assert(vk_written_since(GP(a + VC_PAGE), VC_PAGE, saved) == 1);
    assert(lookup(a + VC_PAGE, 8192));
    flush();
    assert(calls == c + 2 && !copies[c + 1].dstOffset && copies[c + 1].size == VC_PAGE);
    assert(lookup(a, 8192) && lookup(a + VC_PAGE, 8192));
    flush();
    assert(calls == c + 2);
    ++gen;
    assert(lookup(a, 8192));
    flush();
    assert(calls == c + 3 && copies[c + 2].size == 8192);

    const u64 base = 1020 * VC_PAGE, len = 132 * VC_PAGE;
    assert(lookup(base, len));
    flush();
    dirty[1023] = dirty[1024] = dirty[1025] = 1;
    c = calls;
    assert(lookup(base, len));
    flush();
    assert(calls == c + 1 && copies[c].dstOffset == 3 * VC_PAGE && copies[c].size == 3 * VC_PAGE);
    for (u32 i = 0; i < 65; i++) dirty[1020 + 2 * i] = 1;
    assert(lookup(base, len));
    flush();
    assert(calls == c + 2 && !copies[c + 1].dstOffset && copies[c + 1].size == len);
    g_wleaf[1] = NULL;
    g_wleaf_max[1] = ++clock_now;
    assert(lookup(base, len));
    flush();
    assert(calls == c + 3 && copies[c + 2].size == len - 4 * VC_PAGE);
    vk_vcache_shutdown();
}

static void writes(void) {
    const u64 a = VC_CHUNK_SIZE, b = a + 0x40000;
    g_perf_vcache = 1;
    u32 before = submits;
    assert(lookup(a, 16) && lookup(b, 32));
    vk_vcache_before_write(a - 4096, 4096);
    vk_vcache_before_write(a + 4096, 16);
    vk_vcache_before_write(a + 0x20000, 16);
    assert(submits == before);
    alias_offset = a;
    vk_vcache_before_write(0, 4);
    alias_offset = 0;
    assert(submits == before + 1 && !g_vc->npend && g_vc->stats.war_flushes == 1);
    assert(!find(a, 1)->wseen && find(b, 1)->wseen && !g_vc->nchunks);
    assert(g_vc->stats.stage_dma_bytes == 8192 && !g_vc->stats.host_dma_bytes);
    assert(lookup(a, 16));
    flush();
    assert(g_vc->nchunks == 1 && selected == 2);
    vk_vcache_before_write_cpu(a, 4);
    assert(waits == 1 && submits == before + 1);
    assert(lookup(a, 16));
    vk_vcache_before_write(0, 0);
    assert(!find(a, 1)->wseen && submits == before + 2);
    /* Even a previously imported page must be snapshotted before its source is overwritten. */
    g_mem[a] = 23;
    assert(lookup(a, 16));
    vk_vcache_before_write(a, 4);
    g_mem[a] = 42;
    assert(staging[0] == 23 && g_vc->stats.stage_dma_bytes == 12288 && submits == before + 3);
    const GuestSpan hit = {a + 16, 16}, miss = {0, VC_PAGE};
    vk_vcache_on_cpu_unmap(&miss, 1);
    assert(!finishes && !destroys && g_vc->nchunks == 1);
    assert(lookup(a, 16));
    vk_vcache_on_cpu_unmap(&hit, 1);
    assert(finishes == 1 && finished < destroyed && destroys == 1 && frees == 1);
    assert(!find(a, 1)->wseen && !g_vc->nchunks && !g_vc->npend);
    vk_vcache_shutdown();

    for (int mode = 1; mode <= 3; mode += 2) {
        g_perf_vcache = mode;
        before = submits;
        u32 q = queries;
        assert(lookup(a, 4096));
        vk_vcache_on_cpu_unmap(&miss, 1);
        assert(g_vc->npend && submits == before);
        vk_vcache_on_cpu_unmap(&hit, 1);
        assert(submits == before + 1 && !g_vc->npend && !find(a, 1)->wseen);
        assert(queries == q && !g_vc->nchunks && finishes == 1 && g_vc->stats.stage_dma_bytes == 4096);
        unmapped = 1;
        flush();
        unmapped = 0;
        assert(lookup(a, 4096));
        vk_vcache_on_cpu_unmap(NULL, 0);
        assert(submits == before + 2 && !g_vc->npend && !find(a, 1)->wseen && queries == q);
        vk_vcache_shutdown();
    }
    g_vk.alloc_cap = 8192;
    const u32 first = calls, stages = stage_calls;
    assert(lookup(a, 16384));
    flush();
    assert(calls == first + 2 && stage_calls == stages + 2);
    assert(copies[first].size == 8192 && copies[first + 1].size == 8192 && copies[first + 1].dstOffset == 8192);
    g_vk.alloc_cap = sizeof staging;
    vk_vcache_shutdown();
}

static void imports(void) {
    const u64 a = VC_CHUNK_SIZE;
    g_perf_vcache = 1;
    u32 old = allocs;
    host_bits = 2; /* only the noncoherent type is shared */
    assert(lookup(a, 16));
    flush();
    assert(allocs == old && g_vc->host_disabled && g_vc->stats.stage_dma_bytes == 4096);
    vk_vcache_shutdown();
    host_bits = 1; /* coherent pointer type forbidden for this buffer */
    assert(lookup(a, 16));
    flush();
    assert(allocs == old && g_vc->host_disabled);
    vk_vcache_shutdown();
    host_bits = 7;
    alloc_result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    assert(lookup(a, 16));
    flush();
    assert(!g_vc->host_disabled && !g_vc->nchunks);
    alloc_result = VK_ERROR_INVALID_EXTERNAL_HANDLE;
    assert(lookup(a + 4096, 16));
    flush();
    assert(g_vc->host_disabled && !g_vc->nchunks);
    vk_vcache_shutdown();
    alloc_result = VK_SUCCESS;
    block.pool = 1;
    assert(lookup(a, 16));
    flush();
    block.pool = 0;
    assert(lookup(a - VC_PAGE, 8192));
    flush();
    assert(!g_vc->nchunks && g_vc->stats.stage_dma_bytes == 3 * VC_PAGE);
    g_vk.has_host_import = 0;
    assert(lookup(0, 16));
    flush();
    assert(!g_vc->nchunks);
    g_vk.has_host_import = 1;

    /* Each tiny committed block limits its own import. Retire one, then unmap before the frame callback. */
    block.size = VC_PAGE;
    for (u32 i = 0; i <= VC_MAX_CHUNKS; i++) {
        block.addr = (i + 1) * VC_PAGE;
        assert(lookup(block.addr, 16));
    }
    flush();
    assert(g_vc->nchunks == VC_MAX_CHUNKS && !dead);
    block.addr += VC_PAGE;
    assert(lookup(block.addr, 16));
    flush();
    assert(dead && g_vc->retired);
    const GuestSpan first = {VC_PAGE, 16};
    vk_vcache_on_cpu_unmap(&first, 1);
    assert(!g_vc->retired && g_vc->nchunks == VC_MAX_CHUNKS && finishes == 2);
    vk_vcache_shutdown();
    old = frees;
    dead(dead_arg);
    assert(frees == old && buffers == destroys);
    block = (MemBlock){0, AS_SIZE, MS_NORMAL, 0};
}

static void tracking_loss(void) {
    assert(lookup(0, 1) && lookup(2 << 20, 1));
    flush();
    const u32 old = calls;
    assert(lookup(0, 1) && lookup(2 << 20, 1));
    failed_scan = 1;
    flush();
    assert(g_vc->disabled && calls == old + 2 && g_vc->stats.stage_dma_bytes == 8192 && !lookup(0, 1));
    vk_vcache_shutdown();
    failed_scan = 0;
    assert(lookup(0, 1));
    clock_now = UINT32_MAX;
    flush();
    assert(g_vc->disabled && !g_vc->nchunks && !lookup(0, 1));
    vk_vcache_shutdown();
}

int main(void) {
    mp.memoryTypeCount = 3;
    mp.memoryTypes[0].propertyFlags = mp.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    parser_and_guards();
    table();
    pages();
    writes();
    imports();
    tracking_loss();
    assert(tracked == deferred); /* only the frame still owns allocations */
    puts("PASS vcache lookup, dirty pages, LRU, writer and unmap ordering, import and staging");
    return 0;
}
