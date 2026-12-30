/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Included by buffer.c under vk_lock. All consumers of written guest pages use the same clock and leaves.
   Lookups bind device buffers. At submit, one companion command buffer refreshes all dirty ranges. */
#define VC_PAGE 4096ull
#define VC_TAB_CAP 16384u
#define VC_CAP (VC_TAB_CAP / 2)
#define VC_MAX_CHUNKS 64u
#define VC_CHUNK_SIZE (16ull << 20)
#define VC_SCAN_GAP (64 * VC_PAGE)
#define VC_COPY_REGIONS_MAX 64u

typedef struct {
    u64 cpu_lo;
    u32 pages, idx;
} VcSlot;

typedef struct {
    u64 cpu_lo, cpu_hi, used_sub, gw;
    u32 wseen, used_present;
    VkBuffer buf;
    VmaAllocation mem;
    u32 prev, next;
} VcEnt;

typedef struct VcHostChunk {
    u64 cpu_lo, cpu_hi, used_sub;
    VkBuffer buf;
    VkDeviceMemory mem;
    struct VcHostChunk* next;
} VcHostChunk;

typedef struct {
    VcSlot tab[VC_TAB_CAP];
    VcEnt entries[VC_CAP + 1];
    u32 head, tail, free_head, count;
    u64 bytes, budget, last_dma, waited;
    u32 pending[VC_CAP], npend;
    u64 min, max, bloom[4];
    VcHostChunk* chunks[VC_MAX_CHUNKS];
    VcHostChunk* retired;
    u32 nchunks;
    int disabled, host_disabled, staging_only;
    VkVcacheStats stats;
} VcCache;

static VcCache* g_vc;

static u64 vc_budget(void) {
    const VkPhysicalDeviceMemoryProperties* mp;
    vmaGetMemoryProperties(g_vk.vma, &mp);
    u64 bytes = 0;
    for (u32 i = 0; i < mp->memoryHeapCount; i++)
        if (mp->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) bytes += mp->memoryHeaps[i].size / 4;
    if (bytes < (256ull << 20)) return 256ull << 20;
    return bytes > (1ull << 30) ? 1ull << 30 : bytes;
}

static u32 vc_home(u64 lo, u32 pages) {
    return (u32)(((lo ^ ((u64)pages << 40)) * 0x9E3779B97F4A7C15ull) >> 32) & (VC_TAB_CAP - 1);
}

static u32 vc_slot(u64 lo, u32 pages) {
    u32 i = vc_home(lo, pages);
    const VcSlot* t = g_vc->tab;
    while (t[i].idx && (t[i].cpu_lo != lo || t[i].pages != pages)) i = (i + 1) & (VC_TAB_CAP - 1);
    return i;
}

/* Fill each hole with the next key whose probe chain crosses it. */
static void vc_remove(u32 hole) {
    VcSlot* t = g_vc->tab;
    const u32 mask = VC_TAB_CAP - 1;
    for (u32 i = (hole + 1) & mask; t[i].idx; i = (i + 1) & mask) {
        const u32 home = vc_home(t[i].cpu_lo, t[i].pages);
        if (((hole - home) & mask) < ((i - home) & mask)) {
            t[hole] = t[i];
            hole = i;
        }
    }
    t[hole] = (VcSlot){0};
}

static void vc_unlink(VcEnt* e) {
    if (e->prev) g_vc->entries[e->prev].next = e->next;
    else g_vc->head = e->next;
    if (e->next) g_vc->entries[e->next].prev = e->prev;
    else g_vc->tail = e->prev;
}

static u64 vc_evict(void) {
    const u32 idx = g_vc->head;
    if (!idx) return 0;
    VcEnt* e = &g_vc->entries[idx];
    /* Current readers are always a suffix of the LRU. */
    if (e->used_sub == vk_submit_number()) return 0;
    const u64 size = e->cpu_hi - e->cpu_lo;
    vc_remove(vc_slot(e->cpu_lo, (u32)(size >> 12)));
    vc_unlink(e);
    vk_defer_buffer(e->buf, e->mem);
    vk_defer_bytes(size);
    g_vc->count--;
    g_vc->bytes -= size;
    e->next = g_vc->free_head;
    g_vc->free_head = idx;
    return size;
}

static u64 vk_vcache_reclaim(u32 before, u64 want) {
    u64 freed = 0;
    while (g_vc && g_vc->head && freed < want && (i32)(g_vc->entries[g_vc->head].used_present - before) < 0) {
        u64 n = vc_evict();
        if (!n) break;
        freed += n;
    }
    return freed;
}

static u32 vc_create(u64 lo, u64 hi, u32 pages) {
    const u64 size = hi - lo;
    while (g_vc->count == VC_CAP || g_vc->bytes + size > g_vc->budget)
        if (!vc_evict()) return 0;
    VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                                      VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
                                  .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    VcEnt e = {.cpu_lo = lo, .cpu_hi = hi};
    if (vmaCreateBuffer(g_vk.vma, &ci, &ai, &e.buf, &e.mem, NULL) != VK_SUCCESS) return 0;
    vk_mem_track(e.mem);
    u32 idx = g_vc->free_head;
    if (idx) g_vc->free_head = g_vc->entries[idx].next;
    else idx = g_vc->count + 1;
    g_vc->count++;
    g_vc->bytes += size;
    g_vc->entries[idx] = e;
    g_vc->tab[vc_slot(lo, pages)] = (VcSlot){lo, pages, idx};
    return idx;
}

static void vc_pend(u32 idx) {
    VcEnt* e = &g_vc->entries[idx];
    if (e->used_sub) vc_unlink(e);
    e->used_sub = vk_submit_number(); /* already the open submission, last submitted + 1 */
    e->used_present = g_vk_present;
    e->prev = g_vc->tail;
    e->next = 0;
    if (e->prev) g_vc->entries[e->prev].next = idx;
    else g_vc->head = idx;
    g_vc->tail = idx;
    g_vc->pending[g_vc->npend++] = idx;
    if (e->cpu_lo < g_vc->min) g_vc->min = e->cpu_lo;
    if (e->cpu_hi > g_vc->max) g_vc->max = e->cpu_hi;
    const u64 first = e->cpu_lo >> 16, last = (e->cpu_hi - 1) >> 16;
    if (last - first >= 255) memset(g_vc->bloom, 0xff, sizeof g_vc->bloom);
    else for (u64 i = first; i <= last; i++) g_vc->bloom[(i >> 6) & 3] |= 1ull << (i & 63);
}

int vk_vcache_lookup(u64 gva, u64 len, VkBuffer* buf, u64* off) {
    if (!(g_perf_vcache & VK_VCACHE_ON) || !len || len > VC_MAX_RANGE || g_readwatch_on ||
        vk_rec_unknown() || vk_rec_submit_failed()) return 0;
    if (g_ww < 0) (void)vk_written_since(g_mem, VC_PAGE, 0);
    if (g_ww <= 0 || (g_vc && g_vc->disabled)) return 0;
    if (__atomic_load_n(&g_gpu_releases, __ATOMIC_ACQUIRE) &&
        (vk_release_writing() || vk_release_pages_hit(gva, len))) return 0;
    if (g_gfx_any && pend_hit(&g_out_pages, gva, len)) return 0;
    if (g_held_count && pend_hit(&g_held_pages, gva, len)) return 0;
    if (g_cs_any && vk_compute_pages_hit(gva, len)) return 0;
    if (g_gfx_img_any && vk_gfx_image_pending(gva, len)) return 0;
    if (__atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE) && range_owned(gva, len)) return 0;
    const u8* p = gmem_host(gva, len);
    if (!p) return 0;
    const u64 cpu = (u64)(p - g_mem), lo = cpu & ~(VC_PAGE - 1), hi = (cpu + len + VC_PAGE - 1) & ~(VC_PAGE - 1);
    if (hi <= lo || hi > AS_SIZE || hi - lo > VC_MAX_RANGE) return 0;

    if (!g_vc) {
        g_vc = calloc(1, sizeof *g_vc);
        if (!g_vc) return 0;
        g_vc->budget = vc_budget();
        g_vc->min = UINT64_MAX;
    }
    /* Even an abandoned draw must have an open command buffer for a pre-unmap submit. */
    if (!g_vc->npend) vk_cmd();
    const u32 pages = (u32)((hi - lo) >> 12);
    u32 idx = g_vc->tab[vc_slot(lo, pages)].idx;
    if (!idx) {
        g_vc->stats.misses++;
        idx = vc_create(lo, hi, pages);
        if (!idx) return 0;
    } else g_vc->stats.hits++;
    VcEnt* e = &g_vc->entries[idx];
    const u64 gw = gpu_mem_generation();
    if (e->gw != gw) {
        if (e->wseen && gpu_mem_dirty_since(e->gw, gva - (cpu - lo), hi - lo)) e->wseen = 0;
        e->gw = gw;
    }
    if (e->used_sub != vk_submit_number()) vc_pend(idx);
    *buf = e->buf;
    *off = cpu - lo;
    return 1;
}

static void vc_chunk_destroy(VcHostChunk* c) {
    vkDestroyBuffer(g_vk.dev, c->buf, NULL);
    vkFreeMemory(g_vk.dev, c->mem, NULL);
    c->buf = VK_NULL_HANDLE;
    c->mem = VK_NULL_HANDLE;
}

/* A full mapping change can precede frame recycling. Keep retired imports reachable until then.
   If an unmap already released the handles the frame owns only the empty record. */
static void vc_chunk_destroy_cb(void* arg) {
    VcHostChunk* c = arg;
    if (c->buf) {
        VcHostChunk** link = &g_vc->retired;
        while (*link != c) link = &(*link)->next;
        *link = c->next;
        vc_chunk_destroy(c);
    }
    free(c);
}

static void vc_disable_host(void) {
    g_vc->host_disabled = 1;
    WARN("vulkan: guest pages cannot be imported as coherent memory, staging vertex and index uploads\n");
}

static int vc_chunk_import(VcHostChunk* c) {
    const u64 size = c->cpu_hi - c->cpu_lo;
    void* host = GP(c->cpu_lo);
    const VkExternalMemoryHandleTypeFlagBits type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    VkExternalMemoryBufferCreateInfo ext = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
                                            .handleTypes = type};
    VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &ext,
                             .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VkResult r = vkCreateBuffer(g_vk.dev, &ci, NULL, &c->buf);
    if (r != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_vk.dev, c->buf, &req);
    VkMemoryHostPointerPropertiesEXT hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    r = vkGetMemoryHostPointerPropertiesEXT(g_vk.dev, type, host, &hp);
    if (r != VK_SUCCESS || size < req.size || ((uintptr_t)host & (req.alignment - 1))) goto fail;
    const VkPhysicalDeviceMemoryProperties* mp;
    vmaGetMemoryProperties(g_vk.vma, &mp);
    const u32 valid = req.memoryTypeBits & hp.memoryTypeBits;
    u32 mt = 0;
    for (; mt < mp->memoryTypeCount; mt++)
        if ((valid & (1u << mt)) && (mp->memoryTypes[mt].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) break;
    if (mt == mp->memoryTypeCount) {
        vc_disable_host();
        goto fail;
    }
    VkImportMemoryHostPointerInfoEXT imp = {.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
                                            .handleType = type, .pHostPointer = host};
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &imp,
                               .allocationSize = size, .memoryTypeIndex = mt};
    r = vkAllocateMemory(g_vk.dev, &ai, NULL, &c->mem);
    if (r != VK_SUCCESS) goto fail;
    r = vkBindBufferMemory(g_vk.dev, c->buf, c->mem, 0);
    if (r == VK_SUCCESS) return 1;
    vkFreeMemory(g_vk.dev, c->mem, NULL);
fail:
    if (r == VK_ERROR_INVALID_EXTERNAL_HANDLE) vc_disable_host();
    vkDestroyBuffer(g_vk.dev, c->buf, NULL);
    return 0;
}

static VcHostChunk* vc_chunk_get(u64 lo, u64 hi) {
    if (!g_vk.has_host_import || g_vc->host_disabled || g_vc->staging_only || g_vc->disabled ||
        (g_perf_vcache & VK_VCACHE_NO_HOST_IMPORT)) return NULL;
    u32 oldest = 0;
    const u64 sub = vk_submit_number();
    for (u32 i = 0; i < g_vc->nchunks; i++) {
        VcHostChunk* c = g_vc->chunks[i];
        if (c->cpu_lo <= lo && hi <= c->cpu_hi) {
            c->used_sub = sub;
            return c;
        }
        if (c->used_sub < g_vc->chunks[oldest]->used_sub) oldest = i;
    }
    if (g_vc->nchunks == VC_MAX_CHUNKS && g_vc->chunks[oldest]->used_sub >= sub) return NULL;
    MemBlock blk;
    mem_query(lo, &blk);
    if (blk.state == MS_FREE || blk.state == MS_INACCESSIBLE || blk.pool || hi > blk.addr + blk.size) return NULL;
    const u64 mask = g_vk.host_import_align - 1;
    const u64 start = (blk.addr + mask) & ~mask, end = (blk.addr + blk.size) & ~mask;
    const u64 win = lo & ~(VC_CHUNK_SIZE - 1);
    const u64 a = start > win ? start : win, b = end < win + VC_CHUNK_SIZE ? end : win + VC_CHUNK_SIZE;
    if (lo < a || hi > b || ((uintptr_t)GP(a) & mask) || ((b - a) & mask)) return NULL;
    VcHostChunk* c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->cpu_lo = a;
    c->cpu_hi = b;
    c->used_sub = sub;
    if (!vc_chunk_import(c)) {
        free(c);
        return NULL;
    }
    if (g_vc->nchunks < VC_MAX_CHUNKS) g_vc->chunks[g_vc->nchunks++] = c;
    else {
        VcHostChunk* old = g_vc->chunks[oldest];
        g_vc->chunks[oldest] = c;
        old->next = g_vc->retired;
        g_vc->retired = old;
        vk_defer_call(vc_chunk_destroy_cb, old);
    }
    return c;
}

typedef struct { u64 lo, hi; } VcSpan;

static int vc_sort(const void* a, const void* b) {
    const u64 x = g_vc->entries[*(const u32*)a].cpu_lo, y = g_vc->entries[*(const u32*)b].cpu_lo;
    return (x > y) - (x < y);
}

static int vc_scan(void) {
    qsort(g_vc->pending, g_vc->npend, sizeof *g_vc->pending, vc_sort);
    for (u32 i = 0; i < g_vc->npend;) {
        const VcEnt* e = &g_vc->entries[g_vc->pending[i++]];
        u64 lo = e->cpu_lo, hi = e->cpu_hi;
        while (i < g_vc->npend) {
            e = &g_vc->entries[g_vc->pending[i]];
            if (e->cpu_lo > hi + VC_SCAN_GAP) break;
            if (e->cpu_hi > hi) hi = e->cpu_hi;
            i++;
        }
        if (vk_written_since(GP(lo), hi - lo, 0) < 0) return 0;
    }
    return vk_ww_now() != UINT32_MAX;
}

/* Merge adjacent dirty pages, including across sub-block and leaf boundaries. A missing leaf with
   a recent maximum conservatively covers all of its pages. */
static u32 vc_dirty(const VcEnt* e, VcSpan* out) {
    u32 n = 0;
    const u32 since = e->wseen;
    if (!since || g_vc->disabled) goto whole;
    for (u64 lo = e->cpu_lo; lo < e->cpu_hi;) {
        const u64 l = lo >> WW_LEAF_SHIFT;
        u64 hi = (l + 1) << WW_LEAF_SHIFT;
        if (hi > e->cpu_hi) hi = e->cpu_hi;
        if (g_wleaf_max[l] <= since) {
            lo = hi;
            continue;
        }
        const WwLeaf* leaf = g_wleaf[l];
        if (leaf) {
            const u32 p = (u32)(lo >> 12) & (WW_LEAF_PAGES - 1);
            if (leaf->sub[p >> WW_SUB_SHIFT] <= since) {
                lo = ((lo >> (12 + WW_SUB_SHIFT)) + 1) << (12 + WW_SUB_SHIFT);
                continue;
            }
            hi = lo + VC_PAGE;
            if (leaf->page[p] <= since) {
                lo = hi;
                continue;
            }
        }
        if (n && out[n - 1].hi == lo) out[n - 1].hi = hi;
        else if (n == VC_COPY_REGIONS_MAX) goto whole;
        else out[n++] = (VcSpan){lo, hi};
        lo = hi;
    }
    return n;
whole:
    out[0] = (VcSpan){e->cpu_lo, e->cpu_hi};
    return 1;
}

static void vc_barrier(VkCommandBuffer cb, int before) {
    VkMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    if (before) {
        /* Previous submissions can still be fetching from the destination. */
        b.srcStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        if (g_vk.has_host_import) {
            b.srcStageMask |= VK_PIPELINE_STAGE_2_HOST_BIT;
            b.srcAccessMask = VK_ACCESS_2_HOST_WRITE_BIT;
            b.dstAccessMask |= VK_ACCESS_2_TRANSFER_READ_BIT;
        }
    } else {
        b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
        b.dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT;
    }
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &b};
    rec_CmdPipelineBarrier2(cb, &d);
}

static void vc_copy(VkCommandBuffer cb, const VcEnt* e, VcSpan span) {
    VcHostChunk* c = vc_chunk_get(span.lo, span.hi);
    for (u64 lo = span.lo; lo < span.hi;) {
        VkBuffer src;
        u64 size = span.hi - lo, off;
        if (c) {
            src = c->buf;
            off = lo - c->cpu_lo;
            g_vc->last_dma = c->used_sub;
            g_vc->stats.host_dma_bytes += size;
        } else {
            if (size > g_vk.alloc_cap) size = g_vk.alloc_cap & ~3ull;
            u8* dst = vk_stage_upload(size, 16, &src, &off);
            if (!dst || !size) fatal("vulkan: could not stage an already bound vertex or index buffer");
            memcpy(dst, GP(lo), size);
            g_vc->stats.stage_dma_bytes += size;
        }
        VkBufferCopy region = {.srcOffset = off, .dstOffset = lo - e->cpu_lo, .size = size};
        rec_CmdCopyBuffer(cb, src, e->buf, 1, &region);
        g_vc->stats.dirty_copies++;
        lo += size;
    }
}

VkCommandBuffer vk_vcache_flush(VkCommandBuffer ucb) {
    if (!g_vc || !g_vc->npend) return VK_NULL_HANDLE;
    /* Complete every scan before taking any baseline. On failure even previously clean entries
       need snapshots for the draws that already reference them. */
    if (!vc_scan()) g_vc->disabled = 1;
    const u32 clock = vk_ww_now();
    int started = 0;
    for (u32 i = 0; i < g_vc->npend; i++) {
        VcEnt* e = &g_vc->entries[g_vc->pending[i]];
        VcSpan runs[VC_COPY_REGIONS_MAX];
        const u32 n = vc_dirty(e, runs);
        if (n && !started) {
            vk_rec_upload_begin(ucb);
            vc_barrier(ucb, 1);
            g_vc->stats.uploads++;
            started = 1;
        }
        for (u32 j = 0; j < n; j++) vc_copy(ucb, e, runs[j]);
        e->wseen = clock;
    }
    if (started) vc_barrier(ucb, 0);
    g_vc->npend = 0;
    g_vc->min = UINT64_MAX;
    g_vc->max = 0;
    memset(g_vc->bloom, 0, sizeof g_vc->bloom);
    return started ? ucb : VK_NULL_HANDLE;
}

static int vc_pending(u64 lo, u64 hi) {
    if (hi <= g_vc->min || lo >= g_vc->max) return 0;
    const u64 first = lo >> 16, last = (hi - 1) >> 16;
    if (last - first < 255) {
        u64 i = first;
        while (i <= last && !(g_vc->bloom[(i >> 6) & 3] & (1ull << (i & 63)))) i++;
        if (i > last) return 0;
    }
    for (u32 i = 0; i < g_vc->npend; i++) {
        const VcEnt* e = &g_vc->entries[g_vc->pending[i]];
        if (lo < e->cpu_hi && e->cpu_lo < hi) return 1;
    }
    return 0;
}

/* Front-end writes and result landings can overwrite the source immediately. Snapshot pending reads
   in staging and wait only for previous submissions that used an overlapping import. */
void vk_vcache_before_write_cpu(u64 cpu, u64 size) {
    if (!g_vc) return;
    const u64 lo = size ? cpu : 0, hi = size ? cpu + size : AS_SIZE;
    if (g_vc->npend && vc_pending(lo, hi)) {
        g_vc->staging_only++;
        vk_submit_for_readback();
        g_vc->staging_only--;
        g_vc->stats.war_flushes++;
        for (u32 i = g_vc->tail; i; i = g_vc->entries[i].prev) {
            VcEnt* e = &g_vc->entries[i];
            if (e->used_sub != vk_last_submit()) break;
            if (lo < e->cpu_hi && e->cpu_lo < hi) e->wseen = 0;
        }
    }
    if (g_vc->last_dma <= g_vc->waited) return;
    u64 wait = 0;
    for (u32 i = 0; i < g_vc->nchunks; i++) {
        const VcHostChunk* c = g_vc->chunks[i];
        if (lo < c->cpu_hi && c->cpu_lo < hi && wait < c->used_sub) wait = c->used_sub;
    }
    for (const VcHostChunk* c = g_vc->retired; c; c = c->next)
        if (lo < c->cpu_hi && c->cpu_lo < hi && wait < c->used_sub) wait = c->used_sub;
    if (wait && wait <= vk_last_submit() && wait > g_vc->waited) {
        vk_wait_submit(wait);
        g_vc->waited = wait;
    }
}

void vk_vcache_before_write(u64 gva, u64 size) {
    if (!g_vc || (!g_vc->npend && g_vc->last_dma <= g_vc->waited)) return;
    if (!size) {
        vk_vcache_before_write_cpu(0, 0);
        return;
    }
    while (size) {
        u64 cpu = 0, n = gmmu_run(gva, size, &cpu);
        if (n) vk_vcache_before_write_cpu(cpu, n);
        else {
            n = VC_PAGE - (gva & (VC_PAGE - 1));
            if (n >= size) break;
        }
        gva += n;
        size -= n;
    }
}

static int vc_overlap(const GuestSpan* cpu, int ncpu, u64 lo, u64 hi) {
    if (!ncpu) return 1;
    for (int i = 0; i < ncpu; i++)
        if (cpu[i].size && cpu[i].addr < hi && lo < cpu[i].addr + cpu[i].size) return 1;
    return 0;
}

static int vc_imported(const GuestSpan* cpu, int ncpu) {
    for (u32 i = 0; i < g_vc->nchunks; i++) {
        const VcHostChunk* c = g_vc->chunks[i];
        if (vc_overlap(cpu, ncpu, c->cpu_lo, c->cpu_hi)) return 1;
    }
    for (const VcHostChunk* c = g_vc->retired; c; c = c->next)
        if (vc_overlap(cpu, ncpu, c->cpu_lo, c->cpu_hi)) return 1;
    return 0;
}

static void vc_drop_chunks(const GuestSpan* cpu, int ncpu) {
    for (u32 i = g_vc->nchunks; i;) {
        VcHostChunk* c = g_vc->chunks[--i];
        if (vc_overlap(cpu, ncpu, c->cpu_lo, c->cpu_hi)) {
            vc_chunk_destroy(c);
            free(c);
            g_vc->chunks[i] = g_vc->chunks[--g_vc->nchunks];
        }
    }
    VcHostChunk** link = &g_vc->retired;
    while (*link) {
        VcHostChunk* c = *link;
        if (vc_overlap(cpu, ncpu, c->cpu_lo, c->cpu_hi)) {
            *link = c->next;
            vc_chunk_destroy(c); /* record freed by the frame's callback */
        } else link = &c->next;
    }
}

void vk_vcache_on_cpu_unmap(const GuestSpan* cpu, int ncpu) {
    if (!g_vc) return;
    g_vc->staging_only++;
    if (vc_imported(cpu, ncpu)) {
        vk_finish();
        g_vc->waited = g_vc->last_dma;
        vc_drop_chunks(cpu, ncpu);
    } else if (g_vc->npend) {
        int hit = !ncpu;
        for (int i = 0; !hit && i < ncpu; i++)
            if (cpu[i].size) hit = vc_pending(cpu[i].addr, cpu[i].addr + cpu[i].size);
        if (hit) vk_submit_for_readback();
    }
    g_vc->staging_only--;
    for (u32 i = g_vc->head; i; i = g_vc->entries[i].next) {
        VcEnt* e = &g_vc->entries[i];
        if (vc_overlap(cpu, ncpu, e->cpu_lo, e->cpu_hi)) e->wseen = 0;
    }
}

/* Both a save-state load and renderer shutdown have waited for the device here. */
void vk_vcache_shutdown(void) {
    if (!g_vc) return;
    vc_drop_chunks(NULL, 0);
    for (u32 i = g_vc->head; i; i = g_vc->entries[i].next) {
        const VcEnt* e = &g_vc->entries[i];
        vk_mem_untrack(e->mem);
        vmaDestroyBuffer(g_vk.vma, e->buf, e->mem);
    }
    free(g_vc);
    g_vc = NULL;
}

void vk_vcache_get_stats(VkVcacheStats* out) {
    *out = g_vc ? g_vc->stats : (VkVcacheStats){0};
}

void vk_vcache_stats(void) {
    VkVcacheStats s;
    vk_vcache_get_stats(&s);
    LOG("perf-vcache hits=%llu misses=%llu dirty_copies=%llu host_dma_bytes=%llu stage_dma_bytes=%llu "
        "entries=%u vram_mb=%llu chunks=%u war_flushes=%llu\n",
        (unsigned long long)s.hits, (unsigned long long)s.misses, (unsigned long long)s.dirty_copies,
        (unsigned long long)s.host_dma_bytes, (unsigned long long)s.stage_dma_bytes, g_vc ? g_vc->count : 0,
        (unsigned long long)(g_vc ? g_vc->bytes >> 20 : 0), g_vc ? g_vc->nchunks : 0, (unsigned long long)s.war_flushes);
}
