/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Guest memory the GPU holds: the renderer's side of memory/own.c (docs/GPU_OWNERSHIP.md). A resource is a
   device-local buffer holding guest bytes in their own layout; an engine that wrote it publishes it over those bytes,
   and the trap lands it when the CPU touches them: copied by the GPU into host-cached memory, waited for (that
   submission only), and copied into the pool's mirror. On a host without traps a publish lands at once. Landing runs
   on whatever thread faulted or acquired, under vk_lock, which own.c takes before it marks what lands (OwnHooks'
   lock) and own_land again for itself (it is reentrant, and a publish without traps lands with no landing of own.c's) */
#include <stdlib.h>
#include <string.h>
#include "nx/gpu/gpu.h"
#include "nx/gpu/vk/vk.h"
#include "nx/gpu/renderer.h"
#include "nx/gpu/nvn/nvn_asagiri.h"
#include "nx/gpu/vk/pending_pages.h"
#include "nx/gpu/vk/sample_peek.h"
#include "nx/gpu/vk/own_publish_batch.h"
#include "nx/gpu/vk/readwatch.h"
#include "nx/gpu/perf_times.h"
#include "nx/gpu/vk/guest_read_gpu.h"
#include "nx/memory/mem.h"
#include "nx/memory/own.h"
#include "nx/hle/services/nvdrv.h"
#include "nx/runtime/platform/log.h"

int g_perf_own_publish_batch;

#define CPU_READ_SLOTS 4096
static struct {
    int traps; /* own_init found traps: publishing owns, else it lands */
    struct {
        u64 granule;
        u32 present;
    } cpu_read[CPU_READ_SLOTS];
    /* Separate from frame pools and rings: frame result callbacks may acquire
       the owner being read back. Reused after its fence completes, under vk_lock. */
    VkCommandPool pool;
    VkCommandBuffer cb;
    VkFence fence;
    VkBuffer back;
    VmaAllocation mem;
    u8* ptr;
    u64 cap;
} g_owned;

/* Asagiri-owned ranges carry this sentinel (nvn_asagiri.c); res_off is the GVA, never a buffer offset */
VkOwnRes g_asagiri_own_res;
typedef struct {
    u64 gva, size;
    u8* dst;
    int active;
} AsagiriMirror;
static _Thread_local AsagiriMirror t_asagiri_mirror;
static _Thread_local int t_own_land;
int vk_own_asagiri_mirror(u64 addr, u64 length, u8** out) {
    if (!out) return 0;
    *out = NULL;
    if (!t_asagiri_mirror.active) return 0;
    if (addr >= t_asagiri_mirror.gva && length <= t_asagiri_mirror.size &&
        addr - t_asagiri_mirror.gva <= t_asagiri_mirror.size - length)
        *out = t_asagiri_mirror.dst + (addr - t_asagiri_mirror.gva);
    return 1;
}
u64 vk_own_asagiri_mirror_remaining(u64 addr) {
    if (!t_asagiri_mirror.active) return 0;
    if (addr < t_asagiri_mirror.gva || addr - t_asagiri_mirror.gva >= t_asagiri_mirror.size) return 0;
    return t_asagiri_mirror.size - (addr - t_asagiri_mirror.gva);
}
int vk_own_land_active(void) { return t_own_land != 0; }
static AsagiriMirror asagiri_mirror_enter(u64 gva, u64 size, u8* dst) {
    const AsagiriMirror prev = t_asagiri_mirror;
    t_asagiri_mirror = (AsagiriMirror){.gva = gva, .size = size, .dst = dst, .active = 1};
    return prev;
}
static void asagiri_mirror_leave(AsagiriMirror prev) { t_asagiri_mirror = prev; }

VkOwnRes* vk_own_res_new(u64 size) {
    VkOwnRes* r = (VkOwnRes*)calloc(1, sizeof *r);
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .size = size ? size : 16,
                             /* VIC binds the job's first words as a uniform buffer (vk/vic.c) */
                             .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                      VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (!r) return NULL;
    if (size > g_vk.alloc_cap || !VK_OK(vmaCreateBuffer(g_vk.vma, &bi, &ai, &r->buf, &r->mem, NULL))) {
        free(r);
        return NULL;
    }
    vk_mem_track(r->mem);
    r->size = size;
    r->refs = 1;
    return r;
}
static int res_is_asagiri(const void* res) { return res == &g_asagiri_own_res; }
static void res_retain(void* res) {
    if (res_is_asagiri(res)) return;
    __atomic_add_fetch(&((VkOwnRes*)res)->refs, 1, __ATOMIC_RELAXED);
}
static void res_release(void* res) {
    if (res_is_asagiri(res)) return;
    VkOwnRes* r = (VkOwnRes*)res;
    if (__atomic_sub_fetch(&r->refs, 1, __ATOMIC_ACQ_REL)) return;
    vk_lock();
    vk_defer_buffer(r->buf, r->mem); /* the frame recording may still copy from it */
    vk_unlock();
    free(r);
}
void vk_own_res_unref(VkOwnRes* r) { res_release(r); }

/* every write the GPU did so far visible to copies (before), the copies' writes to the host (after) */
static void land_barrier(VkCommandBuffer cb, int before) {
    VkMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    if (before) {
        b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    } else {
        b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        b.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    }
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cb, &d);
}

/* a piece of a landing: res's bytes from src land at dst, staged at `at` in the batch's host-cached copy */
typedef struct {
    const VkOwnRes* res;
    u64 src, at, size;
    u8* dst;
} Piece;

/* The guest memory the CPU made land, by 64 KB granule, with the present it landed at: a compute dispatch keeps a
   written storage buffer on the GPU only where the CPU hasn't read it lately (vk_own_cpu_read). Direct-mapped by
   granule, each slot holding its granule's number, under vk_lock (own_land, vk_dispatch) */
static void cpu_read_note(u64 cpu, u64 size) {
    for (u64 g = cpu >> 16, e = (cpu + size - 1) >> 16, k = 0; g <= e && k < 256; g++, k++) {
        u32 slot = (u32)(g * 0x9E3779B97F4A7C15ull >> 52);
        g_owned.cpu_read[slot].granule = g + 1;
        g_owned.cpu_read[slot].present = g_vk_present;
    }
}
int vk_own_cpu_read(u64 cpu, u64 size, u32 presents) {
    for (u64 g = cpu >> 16, e = (cpu + size - 1) >> 16, k = 0; g <= e && k < 256; g++, k++) {
        u32 slot = (u32)(g * 0x9E3779B97F4A7C15ull >> 52);
        if (g_owned.cpu_read[slot].granule == g + 1 && g_vk_present - g_owned.cpu_read[slot].present < presents) return 1;
    }
    return 0;
}
static void land_prepare(u64 size) {
    if (!g_owned.pool) {
        VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                      .queueFamilyIndex = g_vk.gfx_family};
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (!VK_OK(vkCreateCommandPool(g_vk.dev, &pi, NULL, &g_owned.pool)) ||
            !VK_OK(vkCreateFence(g_vk.dev, &fi, NULL, &g_owned.fence)))
            fatal("vulkan: could not create the ownership readback queue resources");
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                          .commandPool = g_owned.pool,
                                          .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        if (!VK_OK(vkAllocateCommandBuffers(g_vk.dev, &ai, &g_owned.cb)))
            fatal("vulkan: could not allocate the ownership readback commands");
    }
    if (size <= g_owned.cap) return;
    u64 cap = 4096, limit = g_vk.alloc_cap / 4;
    while (cap < size && cap < limit) cap = cap > limit / 2 ? limit : cap * 2;
    if (cap > limit) cap = limit;
    if (size > cap) fatal("vulkan: ownership readback exceeds its allocation limit");
    if (g_owned.back) {
        vk_mem_untrack(g_owned.mem);
        vmaDestroyBuffer(g_vk.vma, g_owned.back, g_owned.mem);
    }
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = cap,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VmaAllocationCreateInfo ai = {.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT |
                                           VMA_ALLOCATION_CREATE_MAPPED_BIT,
                                  .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST};
    VmaAllocationInfo info;
    if (!VK_OK(vmaCreateBuffer(g_vk.vma, &bi, &ai, &g_owned.back, &g_owned.mem, &info)))
        fatal("vulkan: no host memory for ownership readback");
    vk_mem_track(g_owned.mem);
    g_owned.ptr = info.pMappedData;
    g_owned.cap = cap;
}

/* own.c's land uses a private reusable command pool and host-cached buffer.
   Frame result callbacks run only once own.c has removed the landing marks. */
static void own_land(const OwnRange* r, u8* const* dst, u32 n) {
    u64 cap = g_vk.alloc_cap / 4, done = 0;
    u32 i = 0;
    SNX_ZONE_V(z, "vk own land", n);
    vk_lock();
    t_own_land++;
    for (u32 k = 0; k < n; k++) cpu_read_note(r[k].addr, r[k].size);
    perf_submit_why(SW_READBACK);
    vk_submit_for_readback();
    for (u32 k = 0; k < n; k++) {
        if (r[k].res != &g_asagiri_own_res) continue;
        const AsagiriMirror prev = asagiri_mirror_enter(r[k].res_off, r[k].size, dst[k]);
        nvn_asagiri_range_need_read(r[k].res_off, r[k].size);
        asagiri_mirror_leave(prev);
    }
    while (i < n) {
        Piece pc[64];
        u32 np = 0, j;
        u64 total = 0;
        while (i < n && np < sizeof pc / sizeof *pc && total < cap) {
            if (r[i].res == &g_asagiri_own_res) {
                i++;
                done = 0;
                continue;
            }
            u64 len = r[i].size - done < cap - total ? r[i].size - done : cap - total;
            pc[np].res = (const VkOwnRes*)r[i].res;
            pc[np].src = r[i].res_off + done;
            pc[np].at = total;
            pc[np].size = len;
            pc[np].dst = dst[i] + done;
            np++;
            total += len;
            done += len;
            if (done == r[i].size) {
                i++;
                done = 0;
            }
        }
        if (!np) break;
        land_prepare(total);
        VkCommandBuffer cb = g_owned.cb;
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                       .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (!VK_OK(vkResetCommandPool(g_vk.dev, g_owned.pool, 0)) ||
            !VK_OK(vkBeginCommandBuffer(cb, &bi))) fatal("vulkan: could not begin ownership readback");
        land_barrier(cb, 1);
        for (j = 0; j < np; j++) {
            VkBufferCopy c = {pc[j].src, pc[j].at, pc[j].size};
            vkCmdCopyBuffer(cb, pc[j].res->buf, g_owned.back, 1, &c);
        }
        land_barrier(cb, 0);
        VkCommandBufferSubmitInfo ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cb};
        VkSubmitInfo2 si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                            .commandBufferInfoCount = 1, .pCommandBufferInfos = &ci};
        if (!VK_OK(vkEndCommandBuffer(cb)) || !VK_OK(vkResetFences(g_vk.dev, 1, &g_owned.fence)))
            fatal("vulkan: could not submit ownership readback");
        vk_queue_lock();
        const int submitted = VK_OK(vkQueueSubmit2(g_vk.gfx, 1, &si, g_owned.fence));
        vk_queue_unlock();
        if (!submitted) fatal("vulkan: could not submit ownership readback");
        gpu_wait_note("GPU-owned memory readback", 0);
        int ok = VK_OK(vkWaitForFences(g_vk.dev, 1, &g_owned.fence, VK_TRUE, UINT64_MAX));
        gpu_wait_note(NULL, 0);
        if (!ok || !VK_OK(vmaInvalidateAllocation(g_vk.vma, g_owned.mem, 0, total)))
            fatal("vulkan: could not complete ownership readback");
        for (j = 0; j < np; j++) memcpy(pc[j].dst, g_owned.ptr + pc[j].at, pc[j].size);
    }
    t_own_land--;
    vk_unlock();
}

static u32 lock_owner(void) { return vk_lock_owner(); }

int vk_own_init(void) {
    /* vk_lock and vk_unlock themselves, not g_vklock: the outermost unlock also signals what the hold's releases
       reached (vk_release_events) */
    OwnHooks h = {.land = own_land,
                  .retain = res_retain,
                  .release = res_release,
                  .busy_tid = lock_owner,
                  .lock = vk_lock,
                  .unlock = vk_unlock,
                  .landed = vk_ww_landed};
    g_owned.traps = !own_init(&h);
    return g_owned.traps ? 0 : -1;
}

void vk_own_publish(u64 cpu, u64 size, VkOwnRes* r, u64 off) {
    OwnRange o;
    u8* d;
    if (!size) return;
    vk_rt_before_write_cpu(cpu, size);
    if (g_perf_vcache & VK_VCACHE_ON) {
        /* own_begin can replace these pages with pool mappings in mem_own_prepare.
           Retire overlapping imports after any submit from flushing the targets. */
        if (g_owned.traps && g_vk.has_host_import) {
            const u64 lo = cpu & ~4095ull, hi = (cpu + size + 4095) & ~4095ull;
            const GuestSpan span = {.addr = lo, .size = hi - lo};
            vk_vcache_on_cpu_unmap(&span, 1);
        } else
            vk_vcache_before_write_cpu(cpu, size);
    }
    gpu_mem_written_cpu(cpu, size); /* what is built from the bytes (textures, buffers) takes the new ones */
    if (g_perf_probes && g_owned.traps) __atomic_fetch_add(&g_perf_vkx.own_begin, 1, __ATOMIC_RELAXED); /* PERF-36G */
    if (g_owned.traps && !own_begin(cpu, size, r, off)) return;
    /* not trapped here: older owners of the bytes let go of them, and the result lands now */
    own_drop(cpu, size);
    /* Other owned bytes can still trap the edge pages after this range is
       dropped. Land those neighbors before the fallback writes through GP. */
    own_acquire(cpu, size);
    o.addr = cpu;
    o.size = size;
    o.res = r;
    o.res_off = off;
    d = GP(cpu);
    own_land(&o, &d, 1);
}

void vk_own_publish_gva(u64 gva, u64 size, VkOwnRes* r) {
    u64 off = 0;
    if (!vk_own_publish_should_batch(g_perf_own_publish_batch, g_owned.traps)) {
        while (off < size) {
            u64 cpu = 0, n = gmmu_run(gva + off, size - off, &cpu);
            if (!n)
                n = vk_own_publish_gap(gva + off, size - off);
            else
                vk_own_publish(cpu, n, r, off);
            off += n;
        }
        return;
    }
    OwnRange s_r[VK_OWN_PUB_STACK_CAP];
    u8* s_d[VK_OWN_PUB_STACK_CAP];
    OwnRange* ranges = s_r;
    u8** dsts = s_d;
    u32 n = 0, cap = VK_OWN_PUB_STACK_CAP;
    while (off < size) {
        u64 cpu = 0, k = gmmu_run(gva + off, size - off, &cpu);
        if (!k) {
            off += vk_own_publish_gap(gva + off, size - off);
            continue;
        }
        vk_rt_before_write_cpu(cpu, k);
        if (g_perf_vcache & VK_VCACHE_ON) vk_vcache_before_write_cpu(cpu, k);
        gpu_mem_written_cpu(cpu, k);
        own_drop(cpu, k);
        own_acquire(cpu, k);
        if (n == cap) {
            u32 ncap = cap <= UINT32_MAX / 2u ? cap * 2u : 0;
            OwnRange* nr = ncap ? (OwnRange*)malloc(sizeof *nr * (size_t)ncap) : NULL;
            u8** nd = nr ? (u8**)malloc(sizeof *nd * (size_t)ncap) : NULL;
            if (nr && nd) {
                memcpy(nr, ranges, sizeof *nr * (size_t)n);
                memcpy(nd, dsts, sizeof *nd * (size_t)n);
                if (ranges != s_r) {
                    free(ranges);
                    free(dsts);
                }
                ranges = nr;
                dsts = nd;
                cap = ncap;
            } else {
                free(nr);
                free(nd);
                own_land(ranges, dsts, n);
                n = 0;
            }
        }
        ranges[n] = (OwnRange){.addr = cpu, .size = k, .res = r, .res_off = off};
        dsts[n] = GP(cpu);
        n++;
        off += k;
    }
    if (n) own_land(ranges, dsts, n);
    if (ranges != s_r) {
        free(ranges);
        free(dsts);
    }
}

/* ---------------------------------------------------------------- reading guest memory without landing it */
/* GPU writes before reading what they wrote (before), the reads' copies before what consumes them (after) */
static void read_barrier(VkCommandBuffer cb, int before) {
    VkMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                          .srcStageMask = before ? VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_2_COPY_BIT,
                          .srcAccessMask = before ? VK_ACCESS_2_MEMORY_WRITE_BIT : VK_ACCESS_2_TRANSFER_WRITE_BIT,
                          .dstStageMask = before ? VK_PIPELINE_STAGE_2_COPY_BIT : VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          .dstAccessMask = before ? VK_ACCESS_2_TRANSFER_READ_BIT
                                                  : VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &b};
    rec_CmdPipelineBarrier2(cb, &d);
}

/* guest CPU bytes [cpu, cpu + size) into host, and the owned parts copied by the GPU into buf at at (host's place
   there) over them: the copies recorded so far, their barriers left to the caller (*any set when there were some) */
static void cpu_read(u64 cpu, u64 size, u8* host, VkBuffer buf, u64 at, int* any) {
    OwnRange o[16];
    u32 n, i;
    if (!__atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE)) {
        memcpy(host, GP(cpu), (size_t)size);
        return;
    }
    n = own_stage(cpu, size, host, o, sizeof o / sizeof *o);
    int asagiri = 0;
    if (n <= sizeof o / sizeof *o)
        for (i = 0; i < n; i++)
            if (o[i].res == &g_asagiri_own_res) asagiri = 1;
    if (n > sizeof o / sizeof *o || asagiri) { /* more owners than noted, or an Asagiri range: they land first */
        own_acquire(cpu, size);
        memcpy(host, GP(cpu), (size_t)size);
        return;
    }
    for (i = 0; i < n; i++) {
        VkBufferCopy c = {o[i].res_off, at + (o[i].addr - cpu), o[i].size};
        if (!*any) read_barrier(vk_cmd(), 1);
        *any = 1;
        rec_CmdCopyBuffer(vk_cmd(), ((const VkOwnRes*)o[i].res)->buf, buf, 1, &c);
    }
}
void vk_cpu_read(u64 cpu, u64 size, u8* host, VkBuffer buf, u64 at) {
    int any = 0;
    cpu_read(cpu, size, host, buf, at, &any);
    if (any) read_barrier(vk_cmd(), 0);
}
void vk_guest_read(u64 gva, u64 size, u8* host, VkBuffer buf, u64 at) {
    u64 o = 0;
    int any = 0;
    if (!size) return;
    int source = 0;
    if (vk_guest_read_gpu_copy(g_perf_guest_read_gpu)) {
        VkBuffer src;
        u64 off;
        source = vk_buf_guest_read_prep(gva, size, &src, &off);
        if (source == 1) {
            vk_render_end();
            VkCommandBuffer cb = vk_cmd();
            read_barrier(cb, 1);
            VkBufferCopy copy = {off, at, size};
            rec_CmdCopyBuffer(cb, src, buf, 1, &copy);
            read_barrier(cb, 0);
            return;
        }
    } else
        gmem_need(gva, size);
    while (o < size) {
        u64 cpu = 0, n = gmmu_run(gva + o, size - o, &cpu);
        if (!n) { /* an unmapped page reads as zero */
            n = 0x1000 - ((gva + o) & 0xFFF);
            if (n > size - o) n = size - o;
            memset(host + o, 0, (size_t)n);
        } else
            cpu_read(cpu, n, host + o, buf, at + o, &any);
        o += n;
    }
    /* Overlay barriers cover shaders. The next consumer can also be a transfer. */
    if (source == 2 && vk_buf_guest_overlay(gva, size, buf, at)) any = 1;
    if (any) read_barrier(vk_cmd(), 0);
}

/* Keep the mapping and ownership stable through the last copy. A pending result anywhere in the
   range requires the slice walk so we do not land bytes between samples. */
int vk_guest_peek_sample(u64 gva, u64 len, u8 tmp[VK_SAMPLE_TMP_SIZE], u32* out_n) {
    if (!len) {
        *out_n = 0;
        return 1;
    }
    if (gva + len < gva || g_readwatch_on) return 0;
    vk_lock();
    const int pending =
        (__atomic_load_n(&g_gpu_releases, __ATOMIC_ACQUIRE) || g_cs_any || g_gfx_any || g_gfx_held_any ||
         g_gfx_img_any) &&
        (pend_hit(&g_pend_any, gva, len) ||
         (g_gfx_img_any && vk_gfx_image_has_unmapped() && vk_gfx_image_pending(gva, len)));
    if (pending) {
        vk_unlock();
        return 0;
    }
    u64 cpu = 0;
    if (gmmu_run(gva, len, &cpu) != len || own_pages_trapped(cpu, len)) {
        vk_unlock();
        return 0;
    }
    *out_n = vk_sample_peek_copy(GP(cpu), len, tmp);
    vk_unlock();
    return 1;
}

void vk_guest_peek(u64 gva, void* dst, u64 size) {
    u8* d = (u8*)dst;
    u64 o = 0;
    if (!size) return;
    gmem_need(gva, size);
    while (o < size) {
        u64 cpu = 0, n = gmmu_run(gva + o, size - o, &cpu);
        if (!n) {
            n = 0x1000 - ((gva + o) & 0xFFF);
            if (n > size - o) n = size - o;
            memset(d + o, 0, (size_t)n);
        } else if (!__atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE)) {
            readwatch_runtime_begin(cpu, n);
            memcpy(d + o, GP(cpu), (size_t)n);
            readwatch_runtime_end(cpu, n);
        } else {
            OwnRange r[16];
            u32 k = own_stage(cpu, n, d + o, r, sizeof r / sizeof *r), i;
            if (k > sizeof r / sizeof *r) {
                own_acquire(cpu, n);
                readwatch_runtime_begin(cpu, n);
                memcpy(d + o, GP(cpu), (size_t)n);
                readwatch_runtime_end(cpu, n);
            } else
                for (i = 0; i < k; i++) { /* the owner's identity in place of its stale bytes */
                    u64 tag = ((u64)(uintptr_t)r[i].res * 0x9E3779B97F4A7C15ull) ^ (r[i].res_off - (r[i].addr - cpu));
                    u8* t = d + o + (r[i].addr - cpu);
                    u8 word[8];
                    u64 b = 0;
                    /* the byte at an address is the tag's byte of the address modulo 8: whole words of guest memory
                       take the tag's 8 bytes in order, written as such. Byte by byte took a third of the GPU
                       thread hashing textures over GPU-owned memory (mem_hash) */
                    for (u32 j = 0; j < 8; j++) word[j] = (u8)(tag >> (8 * j));
                    for (; b < r[i].size && ((r[i].addr + b) & 7); b++) t[b] = word[(r[i].addr + b) & 7];
                    for (; b + 8 <= r[i].size; b += 8) memcpy(t + b, word, 8);
                    for (; b < r[i].size; b++) t[b] = word[(r[i].addr + b) & 7];
                }
        }
        o += n;
    }
}

void vk_all_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                          .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                          .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &b};
    rec_CmdPipelineBarrier2(cb, &d);
}
void vk_copy_rows(VkCommandBuffer cb, VkBuffer src, u64 src_at, u32 src_pitch, VkBuffer dst, u64 dst_at,
                  u32 dst_pitch, u32 row_bytes, u32 rows) {
    VkBufferCopy c[64];
    u32 y = 0;
    if (!row_bytes) return;
    while (y < rows) {
        u32 n = 0;
        for (; y < rows && n < sizeof c / sizeof *c; y++, n++) {
            c[n].srcOffset = src_at + (u64)y * src_pitch;
            c[n].dstOffset = dst_at + (u64)y * dst_pitch;
            c[n].size = row_bytes;
        }
        rec_CmdCopyBuffer(cb, src, dst, n, c);
    }
}
