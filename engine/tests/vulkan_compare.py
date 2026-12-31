# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""SNX_ARCEUS_PERF_COMPARE=2 (PERF-28) through buffer.c's and writeback.c's own code: the landing (vk_buf_frame_done
with out_changed_runs, the rebase walk and vk_write_changed), the page index and gfx_gpu_src's candidate list are
copied out of the source as they are, and run against small stand-ins for the rest (no Vulkan, guest memory one
array, GPU addresses mapped to it one to one).

Random batches of results over shared pages, some composed (rebased by earlier ones), some with a GPU-owned
baseline, land in order at level 0 and at level 2 from the same start, with SNX_ARCEUS_PERF_LANDING at 0 and at 3,
and with guest memory reached through a pointer and without one. landing.c is built portable: the runs from the
write's own masked pass and the walk through the page index give the same bytes and the same rebases, also with a
landing nested in a write and without memory. vk_write_changed_found's answer by path, and the index emptied by
landings and by vk_buf_writable_abort. And gfx_gpu_src's walks: the results its two tests take, in order, through
the index and through g_out, with unmapped pages and results not in g_out.

Run: python3 tests/vulkan_compare.py [compiler and flags], for example
    python3 tests/vulkan_compare.py clang -std=gnu11 -O2 -fsanitize=address,undefined
"""
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
SRC = HERE.parent / "src"


def function(text, signature):
    """The definition starting at signature, through its closing brace"""
    start = text.index(signature)
    at = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += (text[at] == "{") - (text[at] == "}")
        at += 1
    return text[start:at] + "\n"


def between(text, first, last):
    start = text.index(first)
    return text[start:text.index(last, start)]


HEAD = r'''
#include "nx/gpu/perf_times.h"
#include "nx/gpu/vk/hold_walk.h"
#include "nx/gpu/vk/copyable_fast.h"
int g_perf_copyable_fast;
static uint32_t g_vk_present;
static uint32_t vk_buf_map_gen(void) { return 1; }
static uint32_t vk_ww_epoch(void) { return 1; }
#include "nx/gpu/vk/perf_small.h"
static uint32_t g_perf_hold_walk;
#include "nx/gpu/vk/landing.h"
#include "nx/gpu/vk/readwatch.h"
#include "nx/gpu/vk/vcache.h"
#include "nx/gpu/vk/out_pool.h"
static int g_perf_out_pool;
static OutPool g_out_pool;
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
typedef struct {
    u64 addr, size;
} GuestSpan;
typedef int VkBuffer;
typedef int VkCommandBuffer;
typedef void* VmaAllocation;
typedef uint64_t VkPipelineStageFlags2;
typedef uint64_t VkAccessFlags2;
typedef struct {
    u64 srcOffset, dstOffset, size;
} VkBufferCopy;
typedef struct {
    u32 sType;
    VkPipelineStageFlags2 srcStageMask;
    VkAccessFlags2 srcAccessMask;
    VkPipelineStageFlags2 dstStageMask;
    VkAccessFlags2 dstAccessMask;
} VkMemoryBarrier2;
typedef struct {
    u32 sType, memoryBarrierCount;
    const VkMemoryBarrier2* pMemoryBarriers;
} VkDependencyInfo;
typedef struct {
    u32 from, to;
} ChgRun;
typedef struct {
    u64 key, gva;
    int writable, bind;
} DrawPage;
#define VK_NULL_HANDLE 0
#define VK_WHOLE_SIZE 0
static u32 g_vk_frames = 2;
#define HOST_BARRIER_REGIONS 64u
#define VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 1
#define VK_STRUCTURE_TYPE_DEPENDENCY_INFO 2
#define VK_PIPELINE_STAGE_2_COPY_BIT 0x10u
#define VK_ACCESS_2_TRANSFER_WRITE_BIT 0x20u
#define VK_ACCESS_2_TRANSFER_READ_BIT 0x100u
#define VK_PIPELINE_STAGE_2_HOST_BIT 0x40u
#define VK_ACCESS_2_HOST_READ_BIT 0x80u
#define VK_OK(x) ((x) == 0)
#define VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT 0x00000001u
#define VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT 0x00000002u
#define VK_MEMORY_PROPERTY_HOST_COHERENT_BIT 0x00000004u
#define VK_MEMORY_PROPERTY_HOST_CACHED_BIT 0x00000008u
static u32 vk_mem_flags(VmaAllocation mem) { (void)mem; return 0; }
#define LOG(...) ((void)0)
typedef pthread_mutex_t PMutex;
#define PMUTEX_INIT PTHREAD_MUTEX_INITIALIZER
static void pm_lock(PMutex* m) { pthread_mutex_lock(m); }
static void pm_unlock(PMutex* m) { pthread_mutex_unlock(m); }
static u64 plat_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}
static unsigned said; /* LOG_LIMIT's lines, counted */
#define LOG_LIMIT(n, ...) ((void)(n), said++)
static void fatal(const char* why) {
    fprintf(stderr, "fatal: %s\n", why);
    abort();
}
static __thread int t_depth; /* reentrant on the thread that holds it, as device.c's */
static pthread_mutex_t g_vkl = PTHREAD_MUTEX_INITIALIZER;
static void vk_lock(void) {
    if (!t_depth++) pthread_mutex_lock(&g_vkl);
}
static void vk_unlock(void) {
    if (!--t_depth) pthread_mutex_unlock(&g_vkl);
}

#define GUEST (1u << 19)
#define TEST_FRAMES 32u
#define HELD_LOOKUP_PAGES 64u
static u8 guest[GUEST];
static u8* const g_mem = guest;
#define AS_SIZE GUEST
static int direct = 1; /* guest memory through gmem_ptr, else gmem_read and gmem_write */
static u8* gmem_ptr(u64 a, u64 n) { return direct && a + n <= GUEST ? guest + a : NULL; }
static void gmem_read(u64 a, void* p, u64 n) { memcpy(p, guest + a, n); }
static void gmem_write(u64 a, const void* p, u64 n) { memcpy(guest + a, p, n); }
enum { GPU_WRITER_LANDING = 6 };
static void gmem_write_by(u64 a, const void* p, u64 n, int who) { (void)who; gmem_write(a, p, n); }
static const u8* gmem_host(u64 a, u64 n) { return a + n <= GUEST ? guest + a : NULL; }
static const u8* gmem_ptr_untracked(u64 a, u64 n) { return a + n <= GUEST ? guest + a : NULL; }
static int g_guest_written;
static int vk_written_since(const u8* host, u64 len, u32 since) {
    (void)host, (void)len, (void)since;
    return g_guest_written;
}
/* the write record and render-target calls, in order */
static u64 calls[1 << 16][3];
static u32 ncalls;
static void note(u64 kind, u64 a, u64 n) {
    assert(ncalls < sizeof calls / sizeof *calls);
    calls[ncalls][0] = kind, calls[ncalls][1] = a, calls[ncalls][2] = n, ncalls++;
}
/* a landing nested in a write's render target flush, as out_changed_runs for another result (level 2's guard) */
static void (*nested)(void);
static void (*landing_before_write)(u64 a, u64 n);
static void vk_rt_before_write(u64 a, u64 n) {
    note(1, a, n);
    if (landing_before_write) landing_before_write(a, n);
    if (nested) nested();
}
static void gpu_mem_written_shader(u64 a, u64 n) { note(2, a, n); }
static void gpu_mem_landed(u64 a, u64 n) { (void)a, (void)n; }
/* the longest compare the copied code makes, to see a landing that compares a whole result again (reviewer N1) */
static size_t memcmp_max;
static int counted_memcmp(const void* a, const void* b, size_t n) {
    if (n > memcmp_max) memcmp_max = n;
    return memcmp(a, b, n);
}
#define memcmp counted_memcmp
/* allocations that fail on request after the first n, for the paths without memory */
static int alloc_fails;
static void* test_malloc(size_t n) { return alloc_fails ? NULL : malloc(n); }
static void* test_realloc(void* p, size_t n) { return alloc_fails ? NULL : realloc(p, n); }
static unsigned result_depth;
static void vk_result_begin(void) { result_depth++; }
static void vk_result_end(void) { result_depth--; }
static int g_perf_vcache;
static u64 cache_cpu, cache_size;
static void vk_vcache_before_write_cpu(u64 cpu, u64 size) {
    assert(result_depth && direct && !cache_size);
    cache_cpu = cpu, cache_size = size;
}
static u32 invalidations;
static void (*invalidate_hook)(void);
static int vmaInvalidateAllocation(void* vma, VmaAllocation m, u64 at, u64 n) {
    (void)vma, (void)m, (void)at, (void)n;
    invalidations++;
    if (invalidate_hook) invalidate_hook();
    return 0;
}
static struct {
    void* vma;
    struct {
        struct {
            u32 nonCoherentAtomSize;
        } limits;
    } props;
} g_vk;
static int copy_stats_on(void) { return 0; }
static u64 g_wb_outputs, g_wb_bytes;
static int g_ww;
static int written_since_gva(u64 gva, u64 len, u32 since) {
    (void)gva, (void)len, (void)since;
    return 0;
}
static u64 g_frame_id = 1;
static u64 vk_frame_id(void) { return g_frame_id; }
static u64 vk_submit_number(void) { return 1; }
static u64 gpu_mem_generation(void) { return 1; }
static u32 vk_ww_now(void) { return 1; }
static void* out_page_recs[256];
static int n_out_page_recs;
static void* held_page_recs[256];
static int n_held_page_recs;
static void page_rec_change(void** recs, int* n, void* o, int d) {
    if (d > 0) {
        assert(*n < 256);
        recs[(*n)++] = o;
        return;
    }
    for (int i = 0; i < *n; i++)
        if (recs[i] == o) {
            recs[i] = recs[--*n];
            return;
        }
}
static void out_pages(void* o, int d) { page_rec_change(out_page_recs, &n_out_page_recs, o, d); }
static int g_perf_pend_gain, held_gains;
static void held_pages(void* o, int d) {
    if (d > 0 && !n_held_page_recs) held_gains++;
    page_rec_change(held_page_recs, &n_held_page_recs, o, d);
}
/* GPU addresses are guest addresses, but for the pages check_src unmaps */
static u8 unmapped[GUEST >> 12];
#define ALIAS_PAGES 4u
static u64 alias_gva[ALIAS_PAGES], alias_cpu[ALIAS_PAGES];
static int alias_n;
static u64 gmmu_translate(u64 a) {
    for (int i = 0; i < alias_n; i++)
        if ((a & ~4095ull) == alias_gva[i]) return alias_cpu[i] + (a & 4095);
    return a < GUEST && !unmapped[a >> 12] ? a : 0;
}
int g_readwatch_on;
enum { RWK_HOLD, RWK_STALE, RWK_WRITTEN, RWK_BEGIN, RWK_END, RWK_UNMAPPED };
static struct {
    int kind;
    u64 addr, size;
    unsigned n;
} rw_calls[128];
static unsigned rw_ncalls;
static void rw_add(int kind, u64 addr, u64 size, unsigned n) {
    assert(rw_ncalls < sizeof rw_calls / sizeof *rw_calls);
    rw_calls[rw_ncalls].kind = kind;
    rw_calls[rw_ncalls].addr = addr;
    rw_calls[rw_ncalls].size = size;
    rw_calls[rw_ncalls].n = n;
    rw_ncalls++;
}
void readwatch_hold(const ReadWatchSpan* s, unsigned n) {
    rw_add(RWK_HOLD, n ? s[0].addr : 0, n ? s[0].size : 0, n);
}
void readwatch_stale(const ReadWatchSpan* s, unsigned n) {
    rw_add(RWK_STALE, n ? s[0].addr : 0, n ? s[0].size : 0, n);
}
void readwatch_written(u64 addr, u64 size) { rw_add(RWK_WRITTEN, addr, size, 0); }
void readwatch_unmapped(unsigned pages) { rw_add(RWK_UNMAPPED, 0, pages, 0); }
void readwatch_runtime_begin(u64 addr, u64 size) { rw_add(RWK_BEGIN, addr, size, 0); }
void readwatch_runtime_end(u64 addr, u64 size) { rw_add(RWK_END, addr, size, 0); }
int readwatch_next_span(const u64* vmap, unsigned npages, u64 addr, u64 size, u64* pos, ReadWatchSpan* out) {
    if (!vmap || !npages || !pos || !out || !size) return 0;
    const u64 off0 = addr & (READWATCH_PAGE_SIZE - 1);
    while (*pos < size) {
        const u64 at = *pos, rel = off0 + at;
        const unsigned i = (unsigned)(rel / READWATCH_PAGE_SIZE);
        if (i >= npages) return 0;
        const u64 page_off = rel & (READWATCH_PAGE_SIZE - 1);
        u64 n = READWATCH_PAGE_SIZE - page_off;
        if (n > size - at) n = size - at;
        const u64 first = vmap[i];
        if (first == ~0ull) {
            *pos = at + n;
            continue;
        }
        ReadWatchSpan span = {(first << 12) + page_off, n};
        *pos = at + n;
        u64 last = first;
        while (*pos < size) {
            const u64 rel2 = off0 + *pos;
            if ((rel2 & (READWATCH_PAGE_SIZE - 1)) != 0) break;
            const unsigned j = (unsigned)(rel2 / READWATCH_PAGE_SIZE);
            if (j >= npages) break;
            const u64 next = vmap[j];
            if (next == ~0ull || next != last + 1) break;
            u64 m = READWATCH_PAGE_SIZE;
            if (m > size - *pos) m = size - *pos;
            span.size += m;
            *pos += m;
            last = next;
        }
        *out = span;
        return 1;
    }
    return 0;
}
static u64 g_vk_drawn, g_vk_dispatches, g_last_submit = 1000;
static u64 g_walk_seq;
static int g_out_pages, g_held_pages;
static unsigned finishes, land_through_calls;
static int g_out_landing, g_gfx_any, g_gfx_held_any;
static u64* g_xl_nested;
/* wait events recorded by the stubs, for T19: kind 1 is vk_wait_submit, 2 is wait_finish */
enum { WAIT_EV_SUBMIT = 1, WAIT_EV_FINISH = 2 };
static u64 wait_events[16][2];
static unsigned n_wait_events;
static void (*wait_submit_hook)(u64 value);
static void (*wait_finish_hook)(void);
static void unlocked_note(int k) { (void)k; }
static VkPipelineStageFlags2 out_stages(void) { return 0x1u; }
static VkAccessFlags2 out_access(void) { return 0x2u; }
/* U6: events recorded by the host barrier, copy and landing stubs: 1 copy, 2 barrier, 3 invalidate */
static u8 u6_events[64];
static u32 n_u6_events;
static void u6_event(u8 kind) {
    assert(n_u6_events < sizeof u6_events);
    u6_events[n_u6_events++] = kind;
}
/* U6: the back ring stand-in, with one reply for each vk_stage_back call */
typedef struct {
    u8* ptr;
    VkBuffer buf;
    u64 off;
    VmaAllocation mem;
} BackReply;
typedef struct {
    u64 size;
    VkBuffer buf;
    u64 off;
    VmaAllocation mem;
    u8* ptr;
} BackCall;
static BackReply back_replies[16];
static BackCall back_calls[16];
static u32 n_back_calls;
static u32 back_fail_at; /* 1-based call that returns NULL, 0 for none */
static u8* vk_stage_back(u64 size, VkBuffer* buf, u64* off, VmaAllocation* mem) {
    assert(n_back_calls < sizeof back_calls / sizeof *back_calls);
    const u32 i = n_back_calls++;
    const BackReply r = back_replies[i];
    BackCall* c = &back_calls[i];
    c->size = size;
    c->buf = r.buf;
    c->off = r.off;
    c->mem = r.mem;
    c->ptr = back_fail_at == i + 1 ? NULL : r.ptr;
    if (!c->ptr) return NULL;
    *buf = r.buf;
    *off = r.off;
    *mem = r.mem;
    return c->ptr;
}
typedef struct {
    VkCommandBuffer cb;
    VkBuffer src, dst;
    u32 n;
    VkBufferCopy regions[64];
} CopyCall;
static CopyCall copy_calls[16];
static u32 n_copy_calls;
static u32 n_copy_regions;
static void rec_CmdCopyBuffer(VkCommandBuffer cb, VkBuffer src, VkBuffer dst, u32 n, const VkBufferCopy* r) {
    assert(n_copy_calls < sizeof copy_calls / sizeof *copy_calls && n <= HOST_BARRIER_REGIONS);
    CopyCall* c = &copy_calls[n_copy_calls++];
    c->cb = cb;
    c->src = src;
    c->dst = dst;
    c->n = n;
    memcpy(c->regions, r, n * sizeof *r);
    n_copy_regions += n;
    u6_event(1);
}
typedef struct {
    VkCommandBuffer cb;
    VkMemoryBarrier2 b;
} BarrierCall;
static BarrierCall barrier_calls[16];
static u32 n_barrier_calls;
static void rec_CmdPipelineBarrier2(VkCommandBuffer cb, const VkDependencyInfo* d) {
    assert(n_barrier_calls < sizeof barrier_calls / sizeof *barrier_calls && d->memoryBarrierCount == 1);
    BarrierCall* c = &barrier_calls[n_barrier_calls++];
    c->cb = cb;
    c->b = d->pMemoryBarriers[0];
    u6_event(2);
}
static void vk_release_result(u64 sub, int kind) { (void)sub, (void)kind; }
static void vk_land_through(u64 value);
static void vk_wait_submit(u64 value) {
    if (n_wait_events < 16) wait_events[n_wait_events][0] = WAIT_EV_SUBMIT, wait_events[n_wait_events][1] = value, n_wait_events++;
    if (wait_submit_hook) wait_submit_hook(value);
}
static u64 vk_last_submit(void) { return g_last_submit; }
static int pend_hit(const void* t, u64 a, u64 len) { (void)t, (void)a, (void)len; return 1; }
static void wait_finish(int reason) {
    (void)reason, finishes++;
    if (n_wait_events < 16) wait_events[n_wait_events][0] = WAIT_EV_FINISH, wait_events[n_wait_events][1] = 0, n_wait_events++;
    if (wait_finish_hook) wait_finish_hook();
    vk_land_through(TEST_FRAMES);
}
enum { WB_DRAW, WB_READ, WB_WRITE, WB_SIGNAL, WB_SYNCWAIT, WB_MAP, WB_REASON_N };
enum { HELD_LAND_NONE, HELD_LAND_RANGE, HELD_LAND_ALL, HELD_LAND_CPU };
'''

TESTS = r'''
/* a batch: results over a few shared pages, in frames 1 to FRAMES, later ones composed over earlier ones */
#define FRAMES 4
static u32 rnd(u32* s) {
    *s = *s * 1103515245u + 12345u;
    return *s >> 8;
}
static void* owned[1 << 12]; /* the stand-ins' host copies, which the ring holds in the runtime */
static u32 nowned;
static void* own(void* p) {
    assert(nowned < sizeof owned / sizeof *owned);
    return owned[nowned++] = p;
}
static void free_owned(void) {
    while (nowned) free(owned[--nowned]);
}
static int crowd; /* every result inside one guest page (the index's bound) */
static GfxOut* make(u32* s, u64 frame) {
    u32 size = crowd ? 1 + rnd(s) % 900 : 1 + rnd(s) % (rnd(s) % 4 ? 300 : 9000);
    u64 addr = crowd ? 0x5000 + rnd(s) % (4096 - size) : 0x1000 + rnd(s) % (8 * 4096);
    if (rnd(s) % 3 == 0) addr &= ~7ull;
    u32 npages = (u32)(((addr + size - 1) >> 12) - (addr >> 12) + 1);
    GfxOut* o = calloc(1, sizeof *o + 2 * (size_t)npages * 8 + size);
    o->pages = (u64*)(o + 1);
    o->vmap = o->pages + npages;
    o->npages = npages;
    o->org = (u8*)(o->vmap + npages);
    for (u32 i = 0; i < npages; i++) o->pages[i] = o->vmap[i] = (addr >> 12) + i;
    o->addr = addr;
    o->size = size;
    o->frame = frame;
    o->mem = (VmaAllocation)(uintptr_t)(1 + frame);
    o->ptr = own(malloc(size));
    memcpy(o->org, guest + addr, size);
    o->seq = 0;
    if (rnd(s) % 4 == 0) /* the guest changed some bytes since it was bound */
        for (u32 k = rnd(s) % 6; k--;) guest[addr + rnd(s) % size] ^= 1 + rnd(s) % 255;
    memcpy(o->ptr, o->org, size);
    const u32 mode = rnd(s) % 5; /* nothing changed, a few bytes, dense runs, all, a run at the end */
    if (mode == 1)
        for (u32 k = 1 + rnd(s) % 8; k--;) o->ptr[rnd(s) % size] ^= 1 + rnd(s) % 255;
    else if (mode == 2)
        for (u32 k = 0; k < size; k++) o->ptr[k] ^= (k / 37) % 3 == 0 ? 1 + rnd(s) % 255 : 0;
    else if (mode == 3)
        for (u32 k = 0; k < size; k++) o->ptr[k] ^= 1 + rnd(s) % 255;
    else if (mode == 4)
        o->ptr[size - 1] ^= 0x5a;
    o->composed = frame > 1 && rnd(s) % 2;
    if (rnd(s) % 9 == 0) { /* a GPU-owned baseline, copied into org at its landing */
        o->initial = own(malloc(size));
        for (u32 k = 0; k < size; k++) o->initial[k] = o->org[k] ^ (rnd(s) % 4 == 0);
        o->initial_mem = o->mem;
    }
    return o;
}
static void build(u32 seed, int n) {
    u32 s = seed;
    for (u32 i = 0; i < GUEST; i++) guest[i] = (u8)rnd(&s);
    g_out = g_out_tail = NULL;
    for (int i = 0; i < n; i++) {
        GfxOut* o = make(&s, 1 + (u64)i * FRAMES / n);
        walk_add(o); /* level 2's index, as at the append to g_prep */
        o->seq = ++g_walk_seq; /* at its commit */
        o->in_out = 1; /* and its commit */
        if (g_out_tail)
            g_out_tail->next = o;
        else
            g_out = o;
        g_out_tail = o;
    }
    g_gfx_any = 1;
}
static u64 hash(const u8* p, u64 n) {
    u64 h = 1469598103934665603ull;
    while (n--) h = (h ^ *p++) * 1099511628211ull;
    return h;
}
/* every pending result's original bytes, in order, after a landing */
static u64 orgs[1 << 14];
static u32 norgs;
static void note_orgs(void) {
    for (GfxOut* o = g_out; o; o = o->next) {
        assert(norgs < sizeof orgs / sizeof *orgs);
        orgs[norgs++] = hash(o->org, o->size);
    }
}
/* lands frames 1 to FRAMES */
static void land_all(u32 seed) {
    (void)seed;
    for (u64 f = 1; f <= FRAMES; f++) {
        vk_buf_frame_done(f);
        note_orgs();
    }
    assert(!g_out);
    free_owned();
}
static u8 guest0[GUEST];
static u64 calls0[1 << 16][3], orgs0[1 << 14];
static u32 ncalls0, norgs0;
/* SNX_ARCEUS_PERF_COMPARE=2 (PERF-28 1b and 3, research 22:33): the runs from the write's masked pass and the walk
   through the page index, against level 0 on the same batches: the same guest bytes, calls and original bytes after
   every landing. landing.c is built portable here (no AVX-512BW on the host), so the masked pass is its scalar
   twin, which tells the same words (vulkan_landing tests the real one against it). With nest, every write has a
   landing nested in it that fills g_chg with another result's runs, and the write's own runs must be dropped */
static uint64_t take64(uint64_t* v) { return __atomic_exchange_n(v, 0, __ATOMIC_RELAXED); }
static GfxOut* nest_other;
static void nest_runs(void) { (void)out_changed_runs(nest_other); }
/* or a whole later frame landing inside the write, once: a level 2 landing nested in one */
static int nesting;
static void nest_frame(void) {
    if (nesting || !g_out) return;
    nesting = 1;
    vk_buf_frame_done(g_out->frame);
    nesting = 0;
}
static u64 take_met(void) {
    u64 m = 0;
    for (int k = 0; k < 2; k++) m += take64(&g_perf_caps.walk[k][PCW_MET]);
    return m;
}
static int index_empty(void) {
    for (u32 i = 0; i < WALK_BUCKETS; i++)
        if (g_walk[i]) return 0;
    return 1;
}
static void check_level2(void) {
    u32 trials = 0;
    u64 found = 0, runs = 0, met = 0;
    u32 t = 99;
    nest_other = make(&t, 1);
    nest_other->size = 4096, nest_other->ptr = malloc(4096); /* not owned: it outlives every batch */
    nest_other = realloc(nest_other, sizeof *nest_other + 2 * 8 * nest_other->npages + 4096);
    nest_other->pages = (u64*)(nest_other + 1), nest_other->vmap = nest_other->pages + nest_other->npages;
    nest_other->org = (u8*)(nest_other->vmap + nest_other->npages);
    for (u32 k = 0; k < 4096; k++) nest_other->org[k] = 0, nest_other->ptr[k] = (k / 8) % 2; /* a run a word apart */
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < PCW_N; i++) (void)take64(&g_perf_caps.walk[k][i]);
    for (int nest = 0; nest < 3; nest++)
        for (int landing = 0; landing < 2; landing++)
            for (direct = 1; direct >= 0; direct--)
                for (u32 seed = 1; seed <= 150; seed++) {
                    g_perf_landing = landing ? 3 : 0;
                    g_landing_masked = landing; /* the portable pass in place of AVX-512BW */
                    const int n = 2 + (int)(seed % 40);
                    nested = nest == 2 ? nest_frame : NULL; /* the same nested landing in both */
                    g_perf_compare = 0;
                    g_perf_times = 1;
                    (void)take_met();
                    build(seed, n);
                    ncalls = norgs = 0;
                    land_all(seed);
                    const u64 met0 = take_met(); /* the whole walk's rebases */
                    memcpy(guest0, guest, GUEST);
                    memcpy(calls0, calls, sizeof calls[0] * ncalls);
                    memcpy(orgs0, orgs, sizeof orgs[0] * norgs);
                    ncalls0 = ncalls, norgs0 = norgs;
                    g_perf_compare = 2;
                    g_perf_times = 1;
                    nested = nest == 1 ? nest_runs : nest == 2 ? nest_frame : NULL;
                    build(seed, n);
                    ncalls = norgs = 0;
                    land_all(seed);
                    nested = NULL;
                    g_perf_times = 0;
                    for (int k = 0; k < 2; k++)
                        found += take64(&g_perf_caps.walk[k][PCW_FOUND]),
                            runs += take64(&g_perf_caps.walk[k][PCW_RUNS]);
                    const u64 met2 = take_met();
                    assert(met2 == met0); /* the index rebases exactly the results the whole walk meets */
                    met += met2;
                    assert(!memcmp(guest, guest0, GUEST));
                    assert(ncalls == ncalls0 && !memcmp(calls, calls0, sizeof calls[0] * ncalls));
                    assert(norgs == norgs0 && !memcmp(orgs, orgs0, sizeof orgs[0] * norgs));
                    assert(!t_depth && !result_depth && !g_chg_for && index_empty());
                    trials++;
                }
    g_perf_compare = 0, g_perf_landing = 0, g_landing_masked = 0, direct = 1;
    free(nest_other->ptr);
    free(nest_other);
    free_owned();
    printf("vulkan_compare: level 2, %u batches the same, %llu runs found by the write, %llu changed runs, %llu "
           "rebased through the index\n", trials, (unsigned long long)found, (unsigned long long)runs,
           (unsigned long long)met);
    assert(found > 5000 && runs > 20000 && met > 1000 && !g_walk_lost);
}
/* vk_write_changed_found's answer (condition iii and ii): 1 with no run for a result that changed nothing, 1 with
   out_changed_runs' runs through the whole-size masked pass, 0 through the byte loop or without a host pointer */
static ChgRun told[1 << 12];
static u32 ntold;
static void told_run(void* ctx, u32 from, u32 n) {
    (void)ctx;
    assert(ntold < sizeof told / sizeof *told);
    told[ntold++] = (ChgRun){from, from + n};
}
static void check_found(void) {
    u32 s = 17, cases[4] = {0};
    build(13, 0);
    for (int round = 0; round < 400; round++) {
        GfxOut* o = make(&s, 1);
        const int unchanged = !memcmp(o->ptr, o->org, o->size), how = round % 4; /* 3: level 3 without AVX-512BW */
        g_perf_landing = how ? 3 : 0, g_landing_masked = how == 1 || how == 2, direct = how != 2;
        g_perf_vcache = (round >> 2) & 3;
        cache_size = 0;
        ntold = 0;
        const int r = vk_write_changed_found(o->addr, o->ptr, o->org, o->size, told_run, NULL);
        if (direct && !unchanged && (g_perf_vcache & VK_VCACHE_ON))
            assert(cache_cpu == o->addr && cache_size == o->size);
        else
            assert(!cache_size);
        const u32 want = out_changed_runs(o); /* into g_chg, with nothing put there for o */
        if (unchanged)
            assert(r == 1 && !ntold && !want), cases[0]++;
        else if (how == 1)
            assert(r == 1 && ntold == want && !memcmp(told, g_chg, want * sizeof *told)), cases[1]++;
        else
            assert(r == 0), cases[how == 3 ? 3 : 2]++;
        free(o);
    }
    assert(cases[0] && cases[1] > 50 && cases[2] > 50 && cases[3] > 50);
    g_perf_vcache = 0;
    g_perf_landing = 0, g_landing_masked = 0, direct = 1;
    free_owned();
}
/* without memory for the runs, the index or the walk's list: every byte a candidate, the whole walk, and the bytes
   of level 0 without memory either */
static void check_lost(void) {
    const unsigned said0 = said;
    if (g_chg != g_chg_first) free(g_chg); /* back to its first 64 runs, so that growing it fails */
    g_chg = g_chg_first, g_capchg = 64;
    for (u32 seed = 1; seed <= 150; seed++) {
        g_perf_landing = 3, g_landing_masked = 1;
        g_perf_compare = 0;
        build(seed, 30);
        ncalls = norgs = 0;
        alloc_fails = 1;
        land_all(seed);
        alloc_fails = 0;
        memcpy(guest0, guest, GUEST);
        memcpy(orgs0, orgs, sizeof orgs[0] * norgs);
        norgs0 = norgs;
        g_perf_compare = 2;
        build(seed, 30);
        ncalls = norgs = 0;
        alloc_fails = 1;
        land_all(seed);
        alloc_fails = 0;
        assert(!memcmp(guest, guest0, GUEST) && norgs == norgs0 && !memcmp(orgs, orgs0, sizeof orgs[0] * norgs));
        assert(index_empty());
        g_walk_lost = 0;
    }
    g_perf_compare = 0, g_perf_landing = 0, g_landing_masked = 0;
    assert(said > said0); /* a lost run list is said (reviewer N2) */
}
/* two pages in one bucket of the index: a result on the other page is not visited */
static void check_collide(void) {
    g_perf_compare = 2;
    build(21, 0);
    u32 s = 3;
    GfxOut *e = make(&s, 1), *o = make(&s, 2);
    u64 q = e->pages[0] + 1;
    while (walk_bucket(q) != walk_bucket(e->pages[0])) q++;
    o->composed = 1, o->npages = 1, o->pages[0] = q;
    walk_add(o);
    e->npages = 1;
    u64 walk[PCW_N] = {0};
    assert(walk_index(e, walk) && walk[PCW_MET] == 0);
    o->in_out = 1; /* and gfx_gpu_src's list for a range on e's page leaves it out too */
    RangePages rq = {.n = 1};
    rq.page[0] = e->pages[0];
    src_index(&rq);
    assert(g_src_indexed && !g_nscand);
    walk_remove(o);
    assert(index_empty());
    free(e), free(o);
    free_owned();
    g_perf_compare = 0;
}
/* gfx_gpu_src's walks (research 00:47): for random lists with unmapped pages and ranges at, inside, across and away
   from results, the results out_meets_range and out_meets take, in order, through the index and through g_out */
static void check_src(void) {
    u32 compared = 0, taken = 0, indexed = 0;
    for (u32 seed = 1; seed <= 300; seed++) {
        g_perf_compare = 0;
        build(seed, 2 + (int)(seed % 60));
        u32 s = seed * 7 + 1;
        memset(unmapped, 0, sizeof unmapped);
        if (seed % 3) unmapped[1 + rnd(&s) % 9] = 1;
        if (seed % 5 == 0) unmapped[1 + rnd(&s) % 9] = 1;
        g_perf_compare = 2;
        for (GfxOut* o = g_out; o; o = o->next) { /* its pages as the GMMU maps them, sorted with unmapped ones last */
            for (u32 i = 0; i < o->npages; i++) {
                const u64 gp = (o->addr >> 12) + i;
                o->vmap[i] = unmapped[gp] ? ~0ull : gp;
                o->pages[i] = o->vmap[i];
            }
            qsort(o->pages, o->npages, sizeof *o->pages, page_cmp);
            o->in_out = 1;
            walk_add(o);
        }
        GfxOut* prep[8]; /* in the index but not in g_out, as in g_prep: never taken */
        for (int i = 0; i < 8; i++) {
            prep[i] = make(&s, FRAMES);
            walk_add(prep[i]);
        }
        for (u32 k = 0; k < 200; k++) {
            GfxOut* pick = g_out;
            for (u32 j = rnd(&s) % 40; j-- && pick->next;) pick = pick->next;
            const u32 how = rnd(&s) % 4;
            u64 gva = how == 0 ? pick->addr : how == 1 ? pick->addr + rnd(&s) % pick->size : 0x1000 + rnd(&s) % 0x9000;
            u64 len = how == 3 ? 1 + rnd(&s) % (20 * 4096) : 1 + rnd(&s) % 9000;
            if (gva + len > GUEST) len = GUEST - gva;
            RangePages q;
            range_pages(gva, len, &q);
            const int starve = k % 50 == 7; /* no memory for the list: the walks over g_out */
            if (starve) free(g_scand), g_scand = NULL, g_capscand = 0, alloc_fails = 1;
            src_index(&q);
            alloc_fails = 0;
            assert(!starve || !g_src_indexed || !g_nscand);
            indexed += g_src_indexed;
            for (int pred = 0; pred < 2; pred++) {
                GfxOut* want[1 << 7];
                u32 nwant = 0, ngot = 0, at;
                u64 local[16], *rmap = NULL;
                for (GfxOut* o = g_out; o; o = o->next)
                    if (pred ? out_meets(o, gva, len, &q, &rmap, local) : out_meets_range(o, gva, len, &q)) {
                        assert(nwant < 1 << 7);
                        want[nwant++] = o;
                    }
                if (rmap && rmap != local) free(rmap);
                rmap = NULL;
                for (GfxOut* o = src_first(&at); o; o = src_next(o, &at))
                    if (pred ? out_meets(o, gva, len, &q, &rmap, local) : out_meets_range(o, gva, len, &q)) {
                        assert(ngot < nwant && want[ngot] == o);
                        ngot++;
                    }
                if (rmap && rmap != local) free(rmap);
                assert(ngot == nwant);
                compared++, taken += nwant;
            }
        }
        while (g_out) {
            GfxOut* o = g_out;
            g_out = o->next;
            walk_remove(o);
            free(o);
        }
        for (int i = 0; i < 8; i++) walk_remove(prep[i]), free(prep[i]);
        g_out_tail = NULL;
        assert(index_empty());
        free_owned();
    }
    memset(unmapped, 0, sizeof unmapped);
    g_perf_compare = 0;
    printf("vulkan_compare: src walks, %u sequences the same, %u results taken, %u ranges through the index\n",
           compared, taken, indexed);
    assert(taken > 20000 && indexed > 40000 && indexed < compared / 2); /* some ranges are over 16 pages */
}
/* the pool (research 01:36): after every batch each entry is back on the free list, which holds whole blocks. Out of
   memory for a block, also part way through a result: the index is lost, and the entries made return */
static u32 free_count(void) {
    u32 n = 0;
    for (WalkRef* r = g_walk_free; r; r = r->own) n++;
    return n;
}
static void check_pool(void) {
    for (u32 seed = 1; seed <= 60; seed++) {
        g_perf_compare = 2;
        build(seed, 2 + (int)(seed % 50));
        land_all(seed);
        assert(index_empty() && free_count() % WALK_BLOCK == 0 && free_count() >= WALK_BLOCK);
    }
    const u32 all = free_count();
    u32 s = 41;
    build(9, 0);
    GfxOut* o = make(&s, 1);
    while (o->npages < 2) free(o), o = make(&s, 1);
    WalkRef* kept = g_walk_free;
    WalkRef one = {0};
    g_walk_free = &one, one.own = NULL; /* room for one entry, and none more */
    const unsigned said0 = said;
    alloc_fails = 1;
    walk_add(o);
    alloc_fails = 0;
    assert(g_walk_lost && o->wrefs == &one && !one.own && !g_walk_free && said == said0 + 1); /* said (N2) */
    walk_remove(o);
    assert(!o->wrefs && g_walk_free == &one && index_empty());
    g_walk_free = kept, g_walk_lost = 0;
    assert(free_count() == all);
    free(o);
    free_owned();
    g_perf_compare = 0;
}
/* past the bound (research 02:32): batches of up to 200 results on one page, the same as level 0, with the landings'
   lookups giving up; and a binding's lookup on that page giving up, its walks over g_out, unsorted */
static void check_bound(void) {
    crowd = 1;
    u64 fell = 0, most = 0;
    for (u32 seed = 1; seed <= 40; seed++) {
        const int n = 130 + (int)(seed % 70);
        g_perf_compare = 0;
        g_perf_times = 1, g_perf_probes = 1;
        (void)take_met();
        build(seed, n);
        ncalls = norgs = 0;
        land_all(seed);
        const u64 met0 = take_met();
        memcpy(guest0, guest, GUEST);
        memcpy(orgs0, orgs, sizeof orgs[0] * norgs);
        norgs0 = norgs;
        g_perf_compare = 2;
        build(seed, n);
        ncalls = norgs = 0;
        land_all(seed);
        assert(!memcmp(guest, guest0, GUEST) && norgs == norgs0 && !memcmp(orgs, orgs0, sizeof orgs[0] * norgs));
        assert(take_met() == met0 && index_empty());
        fell += take64(&g_perf_p29.idx_fell[1]);
        const u64 m = take64(&g_perf_p29.idx_max[1]);
        if (m > most) most = m;
    }
    assert(fell > 100 && most == WALK_BOUND + 1);
    build(77, 120); /* level 2, every result in the index and in g_out */
    RangePages q;
    range_pages(0x5000, 64, &q);
    (void)take64(&g_perf_p29.idx_fell[0]);
    src_index(&q);
    assert(!g_src_indexed && take64(&g_perf_p29.idx_fell[0]) == 1 && take64(&g_perf_p29.idx_max[0]) == WALK_BOUND + 1);
    u32 at;
    assert(src_first(&at) == g_out); /* the walk over g_out, in its order */
    land_all(77);
    assert(index_empty());
    g_perf_times = 0, g_perf_probes = 0, g_perf_compare = 0, crowd = 0;
    printf("vulkan_compare: past the bound, 40 crowded batches the same, %llu landing lookups gave up\n",
           (unsigned long long)fell);
}
/* a result dropped before it is committed leaves the index too */
static void check_abort(void) {
    g_perf_compare = 2;
    build(3, 0);
    u32 s = 5;
    for (int i = 0; i < 20; i++) {
        GfxOut* o = make(&s, 2);
        o->composed = 1;
        walk_add(o);
        o->next = g_prep, g_prep = o;
    }
    assert(!index_empty());
    vk_buf_writable_abort();
    assert(!g_prep && index_empty());
    free_owned();
    g_perf_compare = 0;
}
/* a half-landed frame: two results of one frame over the same bytes (or an overlap), the second composed over the
   first. One vk_buf_frame_land_one call lands the first; the second stays in g_out with its baseline rebased, and
   then lands the composed result. */
static GfxOut* half_result(u64 addr, u32 size, u64 frame) {
    const u32 npages = (u32)(((addr + size - 1) >> 12) - (addr >> 12) + 1);
    GfxOut* o = calloc(1, sizeof *o + 2 * (size_t)npages * sizeof(u64) + size);
    assert(o);
    o->pages = (u64*)(o + 1);
    o->vmap = o->pages + npages;
    o->npages = npages;
    o->org = (u8*)(o->vmap + npages);
    for (u32 i = 0; i < npages; i++) o->pages[i] = o->vmap[i] = (addr >> 12) + i;
    o->addr = addr;
    o->size = size;
    o->frame = frame;
    o->mem = (VmaAllocation)(uintptr_t)1;
    o->ptr = own(malloc(size));
    memcpy(o->org, guest + addr, size);
    memcpy(o->ptr, o->org, size);
    return o;
}
static void half_setup(void) {
    g_perf_compare = 2; /* the index: gfx_gpu_src's walks go over it */
    g_perf_landing = g_landing_masked = 0;
    g_perf_times = g_perf_probes = 0;
    build(0x2a, 0);
    memset(guest, 0, GUEST);
    g_out = g_out_tail = g_prep = g_prep_tail = NULL;
    g_gfx_any = g_gfx_held_any = g_out_landing = g_walk_depth = 0, g_walk_lost = 0;
    g_chg_for = NULL;
}
static GfxOut* half_commit(GfxOut* o) {
    walk_add(o);
    o->seq = ++g_walk_seq;
    o->in_out = 1;
    if (g_out_tail)
        g_out_tail->next = o;
    else
        g_out = o;
    g_out_tail = o;
    g_gfx_any = 1;
    return o;
}
/* the range's pending result in gfx_gpu_src's candidate list, if any */
static GfxOut* half_candidate(u64 addr, u64 len) {
    RangePages q;
    range_pages(addr, len, &q);
    src_index(&q);
    GfxOut* seen = NULL;
    u32 at;
    for (GfxOut* o = src_first(&at); o; o = src_next(o, &at))
        if (out_meets_range(o, addr, len, &q)) seen = o;
    return seen;
}
/* the first call removes the head result; the second stays in g_out with its baseline rebased */
static void check_half_land_head(void) {
    half_setup();
    const u64 addr = 0x2000;
    GfxOut* e = half_result(addr, 64, 3);
    GfxOut* o = half_result(addr + 32, 64, 3);
    memset(e->ptr, 0x11, e->size);
    memset(o->ptr, 0x22, o->size);
    o->composed = 1;
    half_commit(e);
    half_commit(o);
    assert(vk_buf_frame_land_one(3) == 1);
    assert(g_out == o && g_out_tail == o && !o->next && g_gfx_any);
    for (u32 i = 0; i < 32; i++) assert(o->org[i] == 0x11); /* e's bytes: o's baseline over the overlap */
    for (u32 i = 32; i < 64; i++) assert(o->org[i] == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[addr + i] == 0x11);
    assert(half_candidate(o->addr, o->size) == o); /* gfx_gpu_src's list still holds it */
    assert(vk_buf_frame_land_one(3) == 1);
    assert(!g_out && !g_out_tail && !g_gfx_any);
    for (u32 i = 0; i < 32; i++) assert(guest[addr + i] == 0x11); /* first, then second over it */
    for (u32 i = 32; i < 96; i++) assert(guest[addr + i] == 0x22);
    assert(vk_buf_frame_land_one(3) == 0);
    g_perf_compare = 0;
    printf("vulkan_compare: half-landed frame, head removed first\n");
    free_owned();
}
/* the same, but the removal that leaves a half frame is g_out_tail's: a result of another frame before it */
static void check_half_land_tail(void) {
    half_setup();
    const u64 addr = 0x2000;
    GfxOut* e = half_result(addr, 64, 3);
    GfxOut* o = half_result(addr + 32, 64, 3);
    GfxOut* x = half_result(0x4000, 32, 4);
    memset(e->ptr, 0x11, e->size);
    memset(o->ptr, 0x22, o->size);
    o->composed = 1;
    half_commit(e);
    half_commit(o);
    assert(vk_buf_frame_land_one(3) == 1); /* e: o is now the frame's only result */
    assert(g_out == o && g_out_tail == o && !o->next && g_gfx_any);
    for (u32 i = 0; i < 32; i++) assert(o->org[i] == 0x11); /* e's bytes: o's baseline over the overlap */
    for (u32 i = 32; i < 64; i++) assert(o->org[i] == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[addr + i] == 0x11);
    walk_add(x);
    x->in_out = 1;
    x->next = o;
    g_out = x; /* o stays g_out_tail */
    assert(g_out_tail == o);
    assert(vk_buf_frame_land_one(3) == 1); /* o: g_out_tail, with x before it */
    assert(g_out == x && g_out_tail == x && !x->next && g_gfx_any);
    for (u32 i = 0; i < 32; i++) assert(guest[addr + i] == 0x11);
    for (u32 i = 32; i < 96; i++) assert(guest[addr + i] == 0x22);
    for (u32 i = 0; i < 32; i++) assert(guest[0x4000 + i] == 0);
    assert(vk_buf_frame_land_one(4) == 1); /* x */
    assert(!g_out && !g_out_tail && !g_gfx_any);
    g_perf_compare = 0;
    printf("vulkan_compare: half-landed frame, tail removed\n");
    free_owned();
}
/* SNX_ARCEUS_XFB_HOLD: held results in g_held, their counters, index and page records */
static void vk_land_through(u64 value) {
    land_through_calls++;
    if (value > TEST_FRAMES) value = TEST_FRAMES;
    for (u64 f = 1; f <= value; f++)
        while (vk_buf_frame_land_one(f)) continue;
}
static int held_index_empty(void) {
    for (u32 i = 0; i < HELD_BUCKETS; i++)
        if (g_held_walk[i]) return 0;
    return 1;
}
static void xfb_clear_lists(void) {
    vk_buf_writable_abort();
    while (g_out) {
        GfxOut* o = g_out;
        g_out = o->next;
        walk_remove(o);
        out_pages(o, -1);
        free(o);
    }
    g_out_tail = NULL;
    while (g_held) {
        GfxOut* o = g_held;
        held_remove(o);
        free(o);
    }
    g_held_tail = NULL;
    g_held_count = 0;
    g_out_landing = 0;
    g_gfx_any = 0;
    g_gfx_held_any = 0;
}
static void xfb_setup(void) {
    xfb_clear_lists();
    half_setup();
    g_out = g_out_tail = g_prep = g_prep_tail = NULL;
    g_held = g_held_tail = NULL;
    g_held_count = 0;
    n_out_page_recs = n_held_page_recs = 0;
    alias_n = 0;
    g_frame_id = 1;
    g_last_submit = 1000;
    g_vk_drawn = g_vk_dispatches = 0;
    g_perf_inplace = 0;
    finishes = land_through_calls = 0;
    g_walk_lost = 0;
    g_held_walk_lost = 0;
    memset(&g_perf_xfb_hold, 0, sizeof g_perf_xfb_hold);
    memset(&g_perf_xfb_land, 0, sizeof g_perf_xfb_land);
    g_xl_nested = NULL;
    g_xfb_land_times = 0;
    alloc_fails = 0;
    wait_submit_hook = NULL;
    wait_finish_hook = NULL;
    stage_output_hook = NULL;
    stage_output_fail = 0;
    landing_before_write = NULL;
    n_wait_events = 0;
    memset(&g_pass_over, 0, sizeof g_pass_over);
}
static void xfb_prep(GfxOut* o) {
    if (g_prep_tail)
        g_prep_tail->next = o;
    else
        g_prep = o;
    g_prep_tail = o;
    walk_add(o);
}
static GfxOut* xfb_commit(GfxOut* o) {
    xfb_prep(o);
    vk_buf_writable_commit();
    return o;
}
static int list_has(GfxOut* o) {
    for (GfxOut* p = g_out; p; p = p->next)
        if (p == o) return 1;
    for (GfxOut* p = g_held; p; p = p->next)
        if (p == o) return 1;
    return 0;
}
static int recs_match_list(GfxOut* head, void** recs, int nrecs) {
    u32 n = 0;
    for (GfxOut* o = head; o; o = o->next) {
        int found = 0;
        for (int i = 0; i < nrecs; i++)
            if (recs[i] == o) found = 1;
        if (!found) return 0;
        n++;
    }
    return n == (u32)nrecs;
}
static int page_recs_match(void) {
    return recs_match_list(g_out, out_page_recs, n_out_page_recs) &&
           recs_match_list(g_held, held_page_recs, n_held_page_recs);
}
/* U1 T1 (unit 2 rule): an ordinary result lands and the held result stays in g_held; a map landing then takes it */
static void check_xfb_hold_order(void) {
    xfb_setup();
    GfxOut* h = half_result(0x3000, 64, 3);
    h->held = 1, h->frame_id = 1, h->ptr[0] = 0x77;
    GfxOut* o = half_result(0x4000, 64, 3);
    o->frame_id = 1, o->ptr[0] = 0x44;
    xfb_commit(h);
    xfb_commit(o);
    assert(vk_buf_frame_land_one(3) == 1);
    assert(!g_out && !g_out_tail && !g_gfx_any && g_held == h && g_held_tail == h && !h->next);
    assert(guest[0x4000] == 0x44 && guest[0x3000] == 0);
    assert(vk_buf_frame_land_one(3) == 0);
    assert(guest[0x3000] == 0 && g_held == h && !g_out);
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    assert(!g_out && !g_out_tail && !g_gfx_any && !g_held && !g_held_count);
    printf("vulkan_compare: xfb hold, ordinary result lands and held stays\n");
    xfb_clear_lists();
    free_owned();
}
/* T21: the read probe hooks at a held result's commit, supersede and landing */
static void check_xfb_readwatch(void) {
    xfb_setup();
    g_readwatch_on = 1;
    GfxOut* h = half_result(0x2000, 64, 3);
    h->held = 1, h->frame_id = 0;
    rw_ncalls = 0;
    xfb_commit(h);
    assert(rw_ncalls == 1 && rw_calls[0].kind == RWK_HOLD && rw_calls[0].addr == 0x2000 &&
           rw_calls[0].size == 64 && rw_calls[0].n == 1);
    rw_ncalls = 0;
    xfb_supersede(0x2000, 64, g_frame_id);
    assert(rw_ncalls == 1 && rw_calls[0].kind == RWK_STALE && rw_calls[0].addr == 0x2000 &&
           rw_calls[0].size == 64 && rw_calls[0].n == 1);
    xfb_setup();
    GfxOut* l = half_result(0x3000, 64, 3);
    l->held = 1, l->frame_id = 0;
    rw_ncalls = 0;
    xfb_commit(l);
    assert(rw_ncalls == 1 && rw_calls[0].kind == RWK_HOLD);
    rw_ncalls = 0;
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    assert(rw_ncalls == 3 && rw_calls[0].kind == RWK_BEGIN && rw_calls[0].addr == 0x3000 &&
           rw_calls[0].size == 64 && rw_calls[1].kind == RWK_END && rw_calls[1].addr == 0x3000 &&
           rw_calls[1].size == 64 && rw_calls[2].kind == RWK_WRITTEN && rw_calls[2].addr == 0x3000 &&
           rw_calls[2].size == 64);
    g_readwatch_on = 0;
    xfb_setup();
    GfxOut* z = half_result(0x4000, 64, 3);
    z->held = 1, z->frame_id = 0;
    rw_ncalls = 0;
    xfb_commit(z);
    xfb_supersede(0x4000, 64, g_frame_id);
    assert(rw_ncalls == 0);
    xfb_setup();
    GfxOut* zl = half_result(0x5000, 64, 3);
    zl->held = 1, zl->frame_id = 0;
    rw_ncalls = 0;
    xfb_commit(zl);
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    assert(rw_ncalls == 0);
    printf("vulkan_compare: T21 read probe hooks on held results\n");
    xfb_clear_lists();
    free_owned();
}
/* U1 T2: an older held result and a later ordinary one share bytes: the held lands first, the later bytes end in guest */
static void check_xfb_hold_shared(void) {
    xfb_setup();
    const u64 addr = 0x2000;
    GfxOut* h = half_result(addr, 64, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x11, h->size);
    GfxOut* o = half_result(addr + 32, 64, 4);
    o->frame_id = 1, o->composed = 1;
    memset(o->ptr, 0x22, o->size);
    xfb_commit(h);
    xfb_commit(o);
    assert(vk_buf_frame_land_one(4) == 1); /* h is nearer the head and shares bytes with o */
    assert(g_out == o && g_out_tail == o && g_gfx_any);
    for (u32 i = 0; i < 32; i++) assert(guest[addr + i] == 0x11);
    for (u32 i = 32; i < 64; i++) assert(guest[addr + i] == 0x11);
    for (u32 i = 0; i < 32; i++) assert(o->org[i] == 0x11);
    assert(vk_buf_frame_land_one(4) == 1);
    for (u32 i = 0; i < 32; i++) assert(guest[addr + i] == 0x11);
    for (u32 i = 32; i < 96; i++) assert(guest[addr + i] == 0x22);
    assert(!g_out && !g_out_tail && !g_gfx_any && !g_held && !g_held_count);
    printf("vulkan_compare: xfb hold, shared bytes land the held result first\n");
    xfb_clear_lists();
    free_owned();
}
/* U1 T3: a range need lands its held result only; the other held result stays in g_held */
static void check_xfb_held_land(void) {
    xfb_setup();
    GfxOut* a = half_result(0x3000, 64, 3);
    a->held = 1;
    memset(a->ptr, 0x33, a->size);
    GfxOut* b = half_result(0x5000, 64, 5);
    b->held = 1;
    memset(b->ptr, 0x55, b->size);
    xfb_commit(a);
    xfb_commit(b);
    assert(vk_buf_frame_land_one(3) == 0); /* only held results of frame 3: passed over */
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = a->addr, .len = a->size});
    assert(!g_out && !g_out_tail && !g_gfx_any && g_held == b && g_held_tail == b && !b->next);
    for (u32 i = 0; i < 64; i++) assert(guest[0x3000 + i] == 0x33);
    for (u32 i = 0; i < 64; i++) assert(guest[0x5000 + i] == 0);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 1);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = b->addr, .len = b->size});
    assert(!g_out && !g_out_tail && !g_gfx_any && !g_held && !g_held_count);
    for (u32 i = 0; i < 64; i++) assert(guest[0x5000 + i] == 0x55);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 2);
    printf("vulkan_compare: xfb hold, a range need lands through its result only\n");
    xfb_clear_lists();
    free_owned();
}
/* T1: H1, H2 (held, over H1), O3 (ordinary, over H2): landing O3 lands H1, H2, O3 in that order; guest[0x1000] is 0 */
static void check_u2_t1(void) {
    xfb_setup();
    GfxOut* h1 = half_result(0x1000, 0x40, 5);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x1000, 0x80, 6);
    h2->held = 1, h2->frame_id = 1, h2->composed = 1;
    memset(h2->ptr, 0x00, h2->size);
    GfxOut* o3 = half_result(0x1040, 0x40, 6);
    o3->frame_id = 1, o3->composed = 1;
    memset(o3->ptr, 0x33, o3->size);
    xfb_commit(h1);
    xfb_commit(h2);
    xfb_commit(o3);
    assert(g_held == h1 && h1->hprev == NULL && h2->hprev == h1 && g_held_tail == h2 && !h2->next);
    assert(g_out == o3 && g_out_tail == o3 && o3->seq > h2->seq && h2->seq > h1->seq);
    assert(vk_buf_frame_land_one(6) == 1);
    assert(!list_has(h1) && list_has(h2) && guest[0x1000] == 0x11);
    assert(g_perf_xfb_hold.v[XH_LANDED_ORDER] == 1);
    assert(vk_buf_frame_land_one(6) == 1);
    assert(!list_has(h2) && !g_held && g_held_count == 0 && guest[0x1000] == 0x00);
    assert(g_perf_xfb_hold.v[XH_LANDED_ORDER] == 2);
    assert(g_out == o3);
    assert(vk_buf_frame_land_one(6) == 1);
    assert(!g_out && !g_gfx_any && guest[0x1000] == 0x00 && guest[0x1040] == 0x33);
    for (u32 i = 0; i < 0x40; i++) assert(guest[0x1040 + i] == 0x33);
    assert(g_perf_xfb_hold.v[XH_LANDED_ORDER] == 2);
    printf("vulkan_compare: T1 chain H1, H2, O3 lands in order\n");
    xfb_clear_lists();
    free_owned();
}
/* T2: a need on one range lands only the held results that meet it, not a neighbour on the same page without shared bytes */
static void check_u2_t2(void) {
    xfb_setup();
    GfxOut* hm = half_result(0x1000, 0x10, 3);
    hm->held = 1, hm->frame_id = 1;
    memset(hm->ptr, 0x11, hm->size);
    GfxOut* hn = half_result(0x1020, 0x10, 3);
    hn->held = 1, hn->frame_id = 1;
    memset(hn->ptr, 0x22, hn->size);
    xfb_commit(hm);
    xfb_commit(hn);
    mem_need_reason(0x1000, 0x10, WB_READ);
    assert(!list_has(hm) && guest[0x1000] == 0x11);
    assert(list_has(hn) && g_held == hn && g_held_count == 1 && guest[0x1020] == 0);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 1 && g_perf_xfb_hold.v[XH_CALLS_READ] == 1);
    xfb_clear_lists();
    free_owned();
    xfb_setup();
    GfxOut* hm2 = half_result(0x1000, 0x10, 3);
    hm2->held = 1, hm2->frame_id = 1;
    memset(hm2->ptr, 0x33, hm2->size);
    GfxOut* hn2 = half_result(0x1020, 0x10, 3);
    hn2->held = 1, hn2->frame_id = 1;
    memset(hn2->ptr, 0x44, hn2->size);
    xfb_commit(hm2);
    xfb_commit(hn2);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x1000, .len = 0x10});
    assert(!list_has(hm2) && guest[0x1000] == 0x33);
    assert(list_has(hn2) && g_held == hn2 && g_held_count == 1 && guest[0x1020] == 0);
    printf("vulkan_compare: T2 a need lands the held range only\n");
    xfb_clear_lists();
    free_owned();
}
/* T3 case: composition of ordinary A, held B, ordinary C on shared bytes: each byte is from the newest by seq */
static void t3_case(const char* order) {
    xfb_setup();
    GfxOut* A = half_result(0x2000, 0x40, 3);
    memset(A->ptr, 0xAA, A->size);
    GfxOut* B = half_result(0x2010, 0x40, 3);
    B->held = 1;
    memset(B->ptr, 0xBB, B->size);
    GfxOut* C = half_result(0x2020, 0x40, 3);
    memset(C->ptr, 0xCC, C->size);
    GfxOut* R[3] = {A, B, C};
    for (int i = 0; i < 3; i++) {
        GfxOut* o = order[i] == 'A' ? A : order[i] == 'B' ? B : C;
        xfb_commit(o);
    }
    HeldSet hs;
    assert(held_meeting(0x2000, 0x60, &hs) == 1 && hs.n == 1 && hs.v[0].o == B);
    GfxOut* local[8];
    GfxOut** newest;
    u32 n = 0;
    newest = out_newest_first(local, 8, &n, &hs);
    assert(newest && n == 3);
    for (int i = 0; i < 3; i++) {
        GfxOut* exp = order[2 - i] == 'A' ? A : order[2 - i] == 'B' ? B : C;
        assert(newest[i] == exp);
    }
    u8 out[0x60];
    u8 covered[0x60] = {0};
    for (int i = 0; i < 3; i++) {
        const GfxOut* o = newest[i];
        for (u32 off = 0; off < 0x60; off++) {
            u64 a = 0x2000 + off;
            if (a >= o->addr && a < o->addr + o->size && !covered[off]) {
                covered[off] = 1;
                out[off] = o->ptr[a - o->addr];
            }
        }
    }
    for (u32 off = 0; off < 0x60; off++) {
        const GfxOut* win = NULL;
        for (int k = 0; k < 3; k++) {
            const GfxOut* o = R[k];
            u64 a = 0x2000 + off;
            if (a >= o->addr && a < o->addr + o->size && (!win || o->seq > win->seq)) win = o;
        }
        u8 exp = win->ptr[(0x2000 + off) - win->addr];
        assert(out[off] == exp);
    }
    assert(out[0] == 0xAA); /* only A */
    assert(out[0x50] == 0xCC); /* only C */
    u8 val = order[2] == 'A' ? 0xAA : order[2] == 'B' ? 0xBB : 0xCC;
    assert(out[0x30] == val); /* all three cover 0x2030 */
    u8 vab = order[2] != 'C' ? val : (order[1] == 'B' ? 0xBB : 0xAA);
    assert(out[0x10] == vab); /* A and B cover 0x2010 */
    u8 vbc = order[2] != 'A' ? val : (order[1] == 'C' ? 0xCC : 0xBB);
    assert(out[0x48] == vbc); /* B and C cover 0x2048 */
    held_set_free(&hs);
    if (newest != local) free(newest);
    xfb_clear_lists();
    free_owned();
}
/* T3: composition with held B oldest, middle and newest */
static void check_u2_t3(void) {
    t3_case("ABC"); /* B middle */
    t3_case("BAC"); /* B oldest */
    t3_case("ACB"); /* B newest */
    printf("vulkan_compare: T3 composition by seq with held B oldest, middle and newest\n");
}
/* T4: syncwait and signal land no held result; a full map change lands all; then lists, index and page records are empty */
static void check_u2_t4(void) {
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 0x40, 3);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x3000, 0x40, 4);
    h2->held = 1, h2->frame_id = 1;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    vk_buf_land_syncwait();
    assert(g_held == h1 && g_held_count == 2 && guest[0x2000] == 0 && guest[0x3000] == 0);
    assert(finishes == 0 && land_through_calls == 0);
    vk_buf_before_write(0, 0);
    assert(g_held == h1 && g_held_count == 2 && guest[0x2000] == 0 && finishes == 0 && land_through_calls == 0);
    vk_buf_land_map();
    assert(!g_held && !g_held_tail && g_held_count == 0 && held_index_empty());
    assert(!n_held_page_recs && !n_out_page_recs);
    assert(guest[0x2000] == 0x11 && guest[0x3000] == 0x22);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 2);
    printf("vulkan_compare: T4 syncwait and signal land no held result; full map lands all\n");
    xfb_clear_lists();
    free_owned();
}
/* T5: supersede takes only the exact range of an older frame_id; same frame, other size and ordinary stay */
static void check_xfb_supersede(void) {
    /* Single-range replacements gain the page only once with PEND_GAIN bit 0. */
    for (int mode = 0; mode < 4; mode++) {
        xfb_setup();
        g_perf_pend_gain = mode;
        held_gains = 0;
        for (u64 frame = 1; frame <= 8; frame++) {
            GfxOut* o = half_result(0x3000, 64, 3);
            o->held = 1;
            o->frame_id = g_frame_id = frame;
            xfb_commit(o);
            assert(g_held_count == 1 && g_held == o && g_held_tail == o);
            assert(n_held_page_recs == 1 && held_page_recs[0] == o);
        }
        assert(held_gains == (mode & 1 ? 1 : 8));
        assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 7);
        xfb_clear_lists();
        free_owned();
    }
    g_perf_pend_gain = 0;
    xfb_setup();
    GfxOut* old = half_result(0x3000, 64, 3);
    old->held = 1, old->frame_id = 0, old->ptr[0] = 0x77;
    GfxOut* same = half_result(0x3000, 64, 3);
    same->held = 1, same->frame_id = 1, same->ptr[0] = 0x11;
    GfxOut* other = half_result(0x3000, 32, 3);
    other->held = 1, other->frame_id = 0, other->ptr[0] = 0x22;
    GfxOut* ord = half_result(0x3000, 64, 3);
    ord->frame_id = 0, ord->ptr[0] = 0x33;
    xfb_commit(same);
    xfb_commit(other);
    xfb_commit(old);
    xfb_commit(ord);
    xfb_supersede(0x3000, 64, g_frame_id);
    assert(!list_has(old) && list_has(same) && list_has(other) && list_has(ord));
    assert(g_out == ord && g_out_tail == ord && !ord->next && g_gfx_any);
    assert(g_held == same && same->next == other && g_held_tail == other && !other->next && g_held_count == 2);
    assert(vk_buf_pending_landing());
    assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 1);
    assert(guest[0x3000] == 0);
    assert(half_candidate(0x3000, 64) == ord);
    assert(held_index_empty() == 0);
    printf("vulkan_compare: xfb hold, supersede takes the exact older range only\n");
    xfb_clear_lists();
    free_owned();
}
/* T6: land_old lands old held results in order, stops at the first young result, and clears their page records */
static void check_xfb_drop(void) {
    xfb_setup();
    g_frame_id = 5;
    const u64 addr = 0x2000;
    memset(guest + addr, 0x55, 96);
    GfxOut* a = half_result(addr, 64, 5);
    a->held = 1, a->frame_id = 3;
    memset(a->ptr, 0x11, a->size);
    GfxOut* b = half_result(0x4000, 64, 5);
    b->held = 1, b->frame_id = 4;
    GfxOut* c = half_result(0x5000, 64, 5);
    c->frame_id = 3;
    GfxOut* e = half_result(addr + 32, 64, 5);
    e->frame_id = 4, e->composed = 1;
    GfxOut* d = half_result(0x6000, 64, 5);
    d->held = 1, d->frame_id = 2;
    xfb_commit(a);
    xfb_commit(b);
    xfb_commit(c);
    xfb_commit(e);
    xfb_commit(d);
    vk_buf_xfb_land_old();
    for (u32 i = 0; i < 64; i++) assert(guest[addr + i] == 0x11);
    for (u32 i = 64; i < 96; i++) assert(guest[addr + i] == 0x55);
    for (u32 i = 0; i < 32; i++) assert(e->org[i] == 0x11);
    for (u32 i = 32; i < 64; i++) assert(e->org[i] == 0x55);
    assert(g_perf_xfb_hold.v[XH_LANDED_RECYCLE] == 1);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 0 && g_perf_xfb_hold.v[XH_LANDED_ORDER] == 0);
    assert(!list_has(a) && list_has(b) && list_has(c) && list_has(e) && list_has(d));
    assert(g_out == c && g_out_tail == e && !e->next && g_gfx_any);
    assert(g_held == b && b->next == d && d->hprev == b && g_held_tail == d && !d->next && g_held_count == 2);
    assert(page_recs_match());
    while (vk_buf_frame_land_one(5)) continue;
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    xfb_setup();
    g_frame_id = 5;
    GfxOut* f = half_result(0x7000, 64, 5);
    f->held = 1, f->frame_id = 3;
    memset(f->ptr, 0x66, f->size);
    xfb_commit(f);
    vk_buf_xfb_land_old();
    assert(guest[0x7000] == 0x66);
    assert(!g_out && !g_out_tail && !g_gfx_any && !g_held && !g_held_tail && g_held_count == 0);
    assert(page_recs_match() && held_index_empty() && !vk_buf_pending_landing());
    assert(g_perf_xfb_hold.v[XH_LANDED_RECYCLE] == 1);
    printf("vulkan_compare: xfb hold, land_old lands old results and stops at the first young result\n");
    xfb_clear_lists();
    free_owned();
}
/* U1 T6: after supersede and landings g_gfx_any, tails, counts, index and page records agree with the lists */
static void check_xfb_consistency(void) {
    xfb_setup();
    GfxOut* a = half_result(0x3000, 64, 3);
    a->held = 1, a->frame_id = 0;
    GfxOut* b = half_result(0x4000, 64, 3);
    b->frame_id = 1, b->ptr[0] = 0x22;
    GfxOut* c = half_result(0x5000, 64, 4);
    c->held = 1, c->frame_id = 1, c->ptr[0] = 0x33;
    xfb_commit(a);
    xfb_commit(b);
    xfb_commit(c);
    xfb_supersede(0x3000, 64, g_frame_id); /* head held out */
    assert(!list_has(a) && g_out == b && g_out_tail == b && !b->next && g_held == c && g_held_tail == c && !c->next);
    assert(g_gfx_any && page_recs_match() && g_held_count == 1 && vk_buf_pending_landing());
    held_land_one(c, 1, XH_R_DRAW, 0); /* tail held out */
    assert(g_out == b && g_out_tail == b && !b->next && g_gfx_any && page_recs_match());
    assert(!g_held && g_held_count == 0 && vk_buf_pending_landing() && held_index_empty());
    assert(vk_buf_frame_land_one(3) == 1); /* last ordinary out */
    assert(!g_out && !g_out_tail && !g_gfx_any && page_recs_match());
    assert(g_held_count == 0 && !vk_buf_pending_landing());
    xfb_setup();
    GfxOut* d = half_result(0x6000, 64, 1);
    d->frame_id = 1;
    GfxOut* e = half_result(0x7000, 64, 2);
    e->held = 1, e->frame_id = 0;
    xfb_commit(d);
    xfb_commit(e);
    xfb_supersede(0x7000, 64, g_frame_id); /* tail held out */
    assert(g_out == d && g_out_tail == d && !d->next && g_gfx_any && page_recs_match());
    assert(g_held_count == 0 && !g_held && vk_buf_pending_landing());
    assert(vk_buf_frame_land_one(1) == 1);
    assert(!g_out && !g_out_tail && !g_gfx_any && page_recs_match());
    xfb_setup();
    GfxOut* f = half_result(0x8000, 64, 2);
    f->held = 1, f->frame_id = 0;
    xfb_commit(f);
    xfb_supersede(0x8000, 64, g_frame_id); /* last held out by supersede */
    assert(!g_out && !g_out_tail && !g_gfx_any && page_recs_match());
    assert(g_held_count == 0 && !g_held && held_index_empty() && !vk_buf_pending_landing());
    printf("vulkan_compare: xfb hold, lists, tails and page records agree after each way out\n");
    xfb_clear_lists();
    free_owned();
}
/* T7: two GPU addresses on the same guest page: the lookup by the second address finds the held result */
static void check_u2_t7(void) {
    xfb_setup();
    GfxOut* h = half_result(0x10000, 64, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x77, h->size);
    xfb_commit(h);
    alias_n = 1;
    alias_gva[0] = 0x20000;
    alias_cpu[0] = 0x10000;
    HeldSet hs;
    assert(held_meeting(0x20000, 64, &hs) == 1);
    assert(hs.n == 1 && hs.v[0].o == h);
    held_set_free(&hs);
    mem_need_reason(0x20000, 64, WB_READ);
    assert(!list_has(h) && g_held_count == 0 && guest[0x10000] == 0x77);
    alias_n = 0;
    printf("vulkan_compare: T7 alias lookup by the second GPU address finds the held result\n");
    xfb_clear_lists();
    free_owned();
}
/* T8: a range of more than 64 pages gives the same set as the bucket lookup */
static void check_u2_t8(void) {
    xfb_setup();
    GfxOut* a = half_result(0x2000, 64, 3);
    a->held = 1, a->frame_id = 1;
    GfxOut* b = half_result(0x40000, 64, 3);
    b->held = 1, b->frame_id = 1;
    GfxOut* c = half_result(0x70000, 64, 3);
    c->held = 1, c->frame_id = 1;
    xfb_commit(a);
    xfb_commit(b);
    xfb_commit(c);
    const u64 len = 66ull * 4096ull; /* 66 pages: walks g_held */
    HeldSet hs;
    assert(held_meeting(0x1000, len, &hs) == 1);
    assert(hs.n == 2 && hs.v[0].o == a && hs.v[1].o == b);
    held_set_free(&hs);
    HeldSet small;
    assert(held_meeting(0x1000, 16ull * 4096ull, &small) == 1); /* bucket lookup */
    assert(small.n == 1 && small.v[0].o == a);
    held_set_free(&small);
    printf("vulkan_compare: T8 a range of 66 pages gives the same held set\n");
    xfb_clear_lists();
    free_owned();
}
/* T9: switch off: g_held stays empty, seq is set, and the old tests pass without a changed assertion */
static void check_u2_t9(void) {
    xfb_setup();
    g_perf_compare = 0;
    GfxOut* o = half_result(0x2000, 64, 3);
    o->frame_id = 1;
    memset(o->ptr, 0x44, o->size);
    xfb_commit(o);
    assert(!g_held && !g_held_tail && g_held_count == 0 && g_out == o && o->seq != 0 && g_gfx_any);
    assert(g_perf_xfb_hold.v[XH_HELD] == 0 && g_perf_xfb_hold.v[XH_BYTES] == 0);
    assert(n_held_page_recs == 0 && n_out_page_recs == 1);
    while (vk_buf_frame_land_one(3)) continue;
    assert(!g_out && !g_gfx_any && guest[0x2000] == 0x44 && !g_held && g_held_count == 0);
    printf("vulkan_compare: T9 switch off leaves g_held empty and sets seq\n");
    xfb_clear_lists();
    free_owned();
}
/* T11: a closure has each held result once when lookups mark too; a need lands each once in seq order */
static void t11_case(int count) {
    xfb_setup();
    GfxOut* h[3];
    u64 h_addr[3];
    u32 h_size[3];
    for (int i = 0; i < count; i++) {
        h[i] = half_result(0x2000 + (u64)i * 0x20, 0x40, 3);
        h_addr[i] = h[i]->addr;
        h_size[i] = h[i]->size;
        h[i]->held = 1, h[i]->frame_id = 1;
        if (i) h[i]->composed = 1;
        memset(h[i]->ptr, 0x11 * (i + 1), h[i]->size);
        xfb_commit(h[i]);
    }
    const u64 end = 0x2000 + (u64)count * 0x20 + 0x20;
    HeldSet s;
    assert(held_range_closure(&s, 0x2000, end - 0x2000) == 1);
    assert(s.n == (u32)count);
    for (int i = 0; i < count; i++) assert(s.v[i].o == h[i]);
    held_set_free(&s);
    mem_need_reason(0x2000, end - 0x2000, WB_READ);
    assert(!g_held && !g_held_tail && g_held_count == 0 && !g_gfx_held_any);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == (u64)count && g_perf_xfb_hold.v[XH_LANDED_ORDER] == 0);
    for (u64 a = 0x2000; a < end; a++) {
        int win = -1;
        for (int i = 0; i < count; i++)
            if (a >= h_addr[i] && a < h_addr[i] + h_size[i]) win = i;
        assert(win >= 0 && guest[a] == (u8)(0x11 * (win + 1)));
    }
    printf("vulkan_compare: T11 closure of %d held results lands each once in seq order\n", count);
    xfb_clear_lists();
    free_owned();
}
static void check_u2_t11(void) {
    t11_case(3);
    t11_case(2);
}
/* T13: g_gfx_held_any is 1 from the first held commit until the last held result leaves; ordinary results keep it 0 */
static void check_u2_t13(void) {
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 64, 3);
    h1->held = 1, h1->frame_id = 1;
    GfxOut* h2 = half_result(0x2100, 64, 3);
    h2->held = 1, h2->frame_id = 1;
    assert(!g_gfx_held_any);
    xfb_commit(h1);
    assert(g_gfx_held_any);
    xfb_commit(h2);
    assert(g_gfx_held_any);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = h1->addr, .len = h1->size});
    assert(g_gfx_held_any && g_held == h2);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = h2->addr, .len = h2->size});
    assert(!g_gfx_held_any && !g_held && g_held_count == 0);
    xfb_setup();
    GfxOut* s1 = half_result(0x2000, 64, 3);
    s1->held = 1, s1->frame_id = 0;
    GfxOut* s2 = half_result(0x2100, 64, 3);
    s2->held = 1, s2->frame_id = 0;
    xfb_commit(s1);
    assert(g_gfx_held_any);
    xfb_commit(s2);
    assert(g_gfx_held_any);
    xfb_supersede(s1->addr, s1->size, g_frame_id);
    assert(g_gfx_held_any && g_held == s2);
    xfb_supersede(s2->addr, s2->size, g_frame_id);
    assert(!g_gfx_held_any && !g_held && g_held_count == 0);
    xfb_setup();
    g_frame_id = 5;
    GfxOut* d1 = half_result(0x2000, 64, 3);
    d1->held = 1, d1->frame_id = 3;
    GfxOut* d2 = half_result(0x2100, 64, 3);
    d2->held = 1, d2->frame_id = 4;
    xfb_commit(d1);
    assert(g_gfx_held_any);
    xfb_commit(d2);
    assert(g_gfx_held_any);
    vk_buf_xfb_land_old();
    assert(g_gfx_held_any && g_held == d2 && g_held_count == 1);
    g_frame_id = 6;
    vk_buf_xfb_land_old();
    assert(!g_gfx_held_any && !g_held && g_held_count == 0);
    xfb_setup();
    GfxOut* o = half_result(0x2000, 64, 3);
    o->frame_id = 1;
    xfb_commit(o);
    assert(!g_gfx_held_any && g_out == o && g_gfx_any);
    assert(vk_buf_frame_land_one(3) == 1);
    assert(!g_gfx_held_any && !g_out && !g_gfx_any);
    printf("vulkan_compare: T13 g_gfx_held_any follows held results through landing, supersede and recycle\n");
    xfb_clear_lists();
    free_owned();
}
/* T14: the new atlas helper lands held results over changed atlas pages; none stays for composition (no atlas_fill here) */
static void check_u2_t14(void) {
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 64, 3);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x3000, 64, 3);
    h2->held = 1, h2->frame_id = 1;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    for (u32 i = 0; i < 64; i++) guest[0x2000 + i] = 0xAA, guest[0x3000 + i] = 0xBB;
    g_guest_written = 1;
    DrawPage pages[2] = {{2, 0x2000, 0, 0}, {3, 0x3000, 0, 0}};
    HeldSet left;
    atlas_land_held(pages, 2);
    assert(!g_held && !g_held_tail && g_held_count == 0 && !g_gfx_held_any);
    assert(held_atlas_pages(pages, 2, &left) == 1 && left.n == 0);
    held_set_free(&left);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 2);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0xAA && guest[0x3000 + i] == 0xBB);
    g_guest_written = 0;
    printf("vulkan_compare: T14 held results over changed atlas bytes land before composition\n");
    xfb_clear_lists();
    free_owned();
}
/* T10: vk_buf_xfb_hold is called by a test; an abandoned draw counts nothing, a committed one counts at commit */
static void check_u2_t10(void) {
    xfb_setup();
    GfxOut* o = half_result(0x2000, 64, 3);
    o->frame_id = 1, o->buf = 5;
    memset(o->ptr, 0x11, o->size);
    xfb_prep(o);
    vk_buf_xfb_hold(0x2000, 64, 5);
    assert(o->held && o->wrefs != NULL && !index_empty());
    assert(g_perf_xfb_hold.v[XH_HELD] == 0 && g_perf_xfb_hold.v[XH_BYTES] == 0);
    assert(g_held_count == 0 && !g_held);
    vk_buf_writable_abort();
    assert(!g_prep && !g_held && g_held_count == 0);
    assert(g_perf_xfb_hold.v[XH_HELD] == 0 && g_perf_xfb_hold.v[XH_BYTES] == 0);
    assert(index_empty());
    GfxOut* p = half_result(0x3000, 64, 3);
    p->frame_id = 1, p->buf = 6;
    xfb_prep(p);
    vk_buf_xfb_hold(0x3000, 64, 6);
    assert(p->held && g_perf_xfb_hold.v[XH_HELD] == 0);
    vk_buf_writable_commit();
    assert(g_held == p && g_held_tail == p && g_held_count == 1 && p->seq != 0);
    assert(g_perf_xfb_hold.v[XH_HELD] == 1 && g_perf_xfb_hold.v[XH_BYTES] == 64);
    assert(!g_out && !g_gfx_any && n_held_page_recs == 1 && !held_index_empty());
    printf("vulkan_compare: T10 hold marks a prep result; abandoned counts nothing\n");
    xfb_clear_lists();
    free_owned();
}
/* T15 helpers: two held results, only one reason counted, and cleanup */
static u64 xfb_calls(int r) { return g_perf_xfb_hold.v[XH_CALLS_DRAW + r]; }
static u64 xfb_landed(int r) { return g_perf_xfb_hold.v[XH_LANDED_DRAW + r]; }
static void xfb_reason_counts(int r, u64 calls, u64 landed, u64 order) {
    for (int k = 0; k < XH_R_N; k++) {
        assert(xfb_calls(k) == (k == r ? calls : 0));
        assert(xfb_landed(k) == (k == r ? landed : 0));
    }
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == landed);
    assert(g_perf_xfb_hold.v[XH_LANDED_ORDER] == order);
}
static void xfb_two_held(GfxOut** a, GfxOut** b) {
    xfb_setup();
    *a = half_result(0x2000, 0x40, 3);
    (*a)->held = 1, (*a)->frame_id = 1;
    memset((*a)->ptr, 0x11, (*a)->size);
    *b = half_result(0x5000, 0x40, 3);
    (*b)->held = 1, (*b)->frame_id = 1;
    memset((*b)->ptr, 0x22, (*b)->size);
    xfb_commit(*a);
    xfb_commit(*b);
}
static void xfb_case_end(void) {
    alloc_fails = 0;
    wait_submit_hook = NULL;
    wait_finish_hook = NULL;
    stage_output_hook = NULL;
    landing_before_write = NULL;
    xfb_clear_lists();
    free_owned();
}
/* T15: one call for each reason; map full lands both, syncwait and signal land none, R5 is landed_order */
static void check_u2_t15(void) {
    GfxOut *a, *b;
    xfb_two_held(&a, &b);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = a->addr, .len = a->size});
    xfb_reason_counts(XH_R_DRAW, 1, 1, 0);
    assert(!list_has(a) && list_has(b) && guest[0x2000] == 0x11 && guest[0x5000] == 0);
    xfb_case_end();
    xfb_two_held(&a, &b);
    mem_need_reason(a->addr, a->size, WB_READ);
    xfb_reason_counts(XH_R_READ, 1, 1, 0);
    assert(!list_has(a) && list_has(b));
    xfb_case_end();
    xfb_two_held(&a, &b);
    mem_need_reason(a->addr, a->size, WB_WRITE);
    xfb_reason_counts(XH_R_WRITE, 1, 1, 0);
    assert(!list_has(a) && list_has(b));
    xfb_case_end();
    xfb_two_held(&a, &b);
    mem_need_reason(a->addr, a->size, WB_MAP);
    xfb_reason_counts(XH_R_MAP_RANGE, 1, 1, 0);
    assert(!list_has(a) && list_has(b));
    xfb_case_end();
    xfb_two_held(&a, &b);
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    xfb_reason_counts(XH_R_MAP_FULL, 1, 2, 0);
    assert(!g_held && !g_held_count && guest[0x2000] == 0x11 && guest[0x5000] == 0x22);
    xfb_case_end();
    xfb_two_held(&a, &b);
    land_reason(WB_SYNCWAIT, HELD_LAND_NONE, NULL);
    xfb_reason_counts(XH_R_SYNCWAIT, 1, 0, 0);
    assert(g_held == a && g_held_count == 2 && guest[0x2000] == 0 && guest[0x5000] == 0);
    xfb_case_end();
    xfb_two_held(&a, &b);
    land_reason(WB_SIGNAL, HELD_LAND_NONE, NULL);
    xfb_reason_counts(XH_R_SIGNAL, 1, 0, 0);
    assert(g_held == a && g_held_count == 2 && guest[0x2000] == 0 && guest[0x5000] == 0);
    xfb_case_end();
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 0x20, 3);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x2010, 0x40, 4);
    h2->held = 1, h2->frame_id = 1, h2->composed = 1;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2030, .len = 0x10}); /* meets h2 only; h1 blocks h2 by R5 */
    xfb_reason_counts(XH_R_DRAW, 1, 1, 1);
    assert(!g_held && !g_held_count && guest[0x2000] == 0x11 && guest[0x2010] == 0x22);
    xfb_case_end();
    printf("vulkan_compare: T15 each held reason counts its calls and landings, R5 is landed_order\n");
}
/* T16: held length, lookup, visited and full-walk counts for a small list and a range of more than 64 pages */
static void check_u2_t16(void) {
    xfb_setup();
    g_xfb_hold = 1;
    GfxOut* a = half_result(0x2000, 64, 3);
    a->held = 1, a->frame_id = 1;
    memset(a->ptr, 0x11, a->size);
    xfb_commit(a);
    vk_buf_xfb_land_old(); /* before the land_old: g_held has 1 */
    assert(g_perf_xfb_hold.v[XH_HELD_LEN_SUM] == 1 && g_perf_xfb_hold.v[XH_HELD_LEN_MAX] == 1);
    GfxOut* b = half_result(0x4000, 64, 3);
    b->held = 1, b->frame_id = 1;
    GfxOut* c = half_result(0x6000, 64, 3);
    c->held = 1, c->frame_id = 1;
    xfb_commit(b);
    xfb_commit(c);
    vk_buf_xfb_land_old(); /* 3 held: sum 4, max 3, none landed */
    assert(g_perf_xfb_hold.v[XH_HELD_LEN_SUM] == 4 && g_perf_xfb_hold.v[XH_HELD_LEN_MAX] == 3);
    assert(g_held_count == 3 && g_perf_xfb_hold.v[XH_LANDED_RECYCLE] == 0);
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    HeldSet hs;
    assert(held_meeting(0x2000, 0x10, &hs) == 1 && hs.n == 1 && hs.v[0].o == a);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_VISITED] == 1);
    assert(g_perf_xfb_hold.v[XH_LONG_WALKS] == 0);
    held_set_free(&hs);
    assert(held_meeting(0x2000, 0x2040, &hs) == 1 && hs.n == 2 && hs.v[0].o == a && hs.v[1].o == b);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 2 && g_perf_xfb_hold.v[XH_VISITED] == 3);
    assert(g_perf_xfb_hold.v[XH_LONG_WALKS] == 0);
    held_set_free(&hs);
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    RangePages q;
    range_pages(0x2000, 0x10, &q);
    assert(held_pending(0x2000, 0x10, &q) == 1);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_VISITED] == 1);
    assert(g_perf_xfb_hold.v[XH_LONG_WALKS] == 0);
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    const u64 len = 66ull * 4096ull;
    assert(held_meeting(0x1000, len, &hs) == 1 && hs.n == 3);
    assert(hs.v[0].o == a && hs.v[1].o == b && hs.v[2].o == c);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_VISITED] == 3);
    assert(g_perf_xfb_hold.v[XH_LONG_WALKS] == 1);
    held_set_free(&hs);
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    range_pages(0x1000, len, &q);
    assert(held_pending(0x1000, len, &q) == 1);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_VISITED] == 1);
    assert(g_perf_xfb_hold.v[XH_LONG_WALKS] == 1);
    g_held_walk_lost = 1; /* lost index: a small range walks all of g_held too */
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    assert(held_meeting(0x2000, 0x10, &hs) == 1 && hs.n == 1 && hs.v[0].o == a);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_VISITED] == 3);
    assert(g_perf_xfb_hold.v[XH_LONG_WALKS] == 1);
    held_set_free(&hs);
    g_held_walk_lost = 0;
    g_frame_id = 3; /* every held result is outside the window now: sampled before the landing */
    vk_buf_xfb_land_old();
    assert(g_perf_xfb_hold.v[XH_HELD_LEN_SUM] == 7 && g_perf_xfb_hold.v[XH_HELD_LEN_MAX] == 3);
    assert(g_perf_xfb_hold.v[XH_LANDED_RECYCLE] == 3 && !g_held && g_held_count == 0);
    xfb_clear_lists();
    free_owned();
    g_xfb_hold = 0;
    printf("vulkan_compare: T16 held length, lookup, visited and full-walk counts\n");
}
/* T17: one land_reason with an ordinary and a held result, and with held results only, calls the finish once */
static void check_u2_t17(void) {
    xfb_setup();
    GfxOut* h = half_result(0x3000, 0x40, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x11, h->size);
    GfxOut* o = half_result(0x4000, 0x40, 3);
    o->frame_id = 1;
    memset(o->ptr, 0x22, o->size);
    xfb_commit(h);
    xfb_commit(o);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = h->addr, .len = h->size});
    assert(finishes == 1 && !list_has(o) && !list_has(h));
    assert(guest[0x3000] == 0x11 && guest[0x4000] == 0x22);
    xfb_case_end();
    xfb_setup();
    GfxOut* h2 = half_result(0x3000, 0x40, 3);
    h2->held = 1, h2->frame_id = 1;
    memset(h2->ptr, 0x11, h2->size);
    xfb_commit(h2);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = h2->addr, .len = h2->size});
    assert(finishes == 1 && !list_has(h2) && guest[0x3000] == 0x11);
    xfb_case_end();
    printf("vulkan_compare: T17 land_reason calls wait_finish once with ordinary and held results\n");
}
/* T18: wait_finish lands a held result of the range through land_old: one recycle landing and one counted call */
static void t18_land_old_head(void) {
    g_frame_id = 1 + g_vk_frames; /* H1 (frame_id 1) is outside the window; H2 (frame_id 2) stays */
    vk_buf_xfb_land_old();
}
static void check_u2_t18(void) {
    xfb_setup();
    GfxOut* h = half_result(0x3000, 0x40, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x77, h->size);
    xfb_commit(h);
    wait_finish_hook = t18_land_old_head;
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = h->addr, .len = h->size});
    assert(!g_held && !g_held_tail && g_held_count == 0 && !g_gfx_held_any);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 0);
    assert(g_perf_xfb_hold.v[XH_LANDED_DRAW + XH_R_DRAW] == 0);
    assert(g_perf_xfb_hold.v[XH_LANDED_RECYCLE] == 1);
    assert(g_perf_xfb_hold.v[XH_CALLS_DRAW + XH_R_DRAW] == 1);
    for (u32 i = 0; i < 0x40; i++) assert(guest[0x3000 + i] == 0x77);
    assert(finishes == 1);
    xfb_case_end();
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 0x40, 3);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x2040, 0x40, 3);
    h2->held = 1, h2->frame_id = 2;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    wait_finish_hook = t18_land_old_head;
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 0x80});
    assert(!g_held && !g_held_tail && g_held_count == 0);
    assert(g_perf_xfb_hold.v[XH_LANDED_RECYCLE] == 1);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 1);
    assert(g_perf_xfb_hold.v[XH_LANDED_DRAW + XH_R_DRAW] == 1);
    assert(g_perf_xfb_hold.v[XH_CALLS_DRAW + XH_R_DRAW] == 1);
    for (u32 i = 0; i < 0x40; i++) assert(guest[0x2000 + i] == 0x11 && guest[0x2040 + i] == 0x22);
    assert(finishes == 1);
    xfb_case_end();
    printf("vulkan_compare: T18 wait_finish lands a held result through land_old and one counted call\n");
}
/* T19: mem_need_reason waits for a newer held result before its fallback landing; waits recorded at each landing */
static u64 t19_landed[4];
static u64 t19_waits[4][8][2];
static unsigned t19_nwaits[4], t19_nlanded;
static void t19_wait_submit_hook(u64 value) { (void)value, alloc_fails = 1; }
static void t19_landing_hook(u64 a, u64 n) {
    (void)n;
    assert(t19_nlanded < 4 && n_wait_events <= 8);
    t19_landed[t19_nlanded] = a;
    t19_nwaits[t19_nlanded] = n_wait_events;
    for (unsigned i = 0; i < n_wait_events; i++)
        t19_waits[t19_nlanded][i][0] = wait_events[i][0], t19_waits[t19_nlanded][i][1] = wait_events[i][1];
    t19_nlanded++;
}
static void t19_case(u64 last_submit, int expect_finish) {
    xfb_setup();
    g_last_submit = last_submit;
    t19_nlanded = 0;
    wait_submit_hook = t19_wait_submit_hook;
    landing_before_write = t19_landing_hook;
    GfxOut* h1 = half_result(0x2000, 0x40, 1);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x5000, 0x40, 2);
    h2->held = 1, h2->frame_id = 2;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    mem_need_reason(0x2000, 0x40, WB_READ);
    assert(t19_nlanded == 2 && t19_landed[0] == 0x2000 && t19_landed[1] == 0x5000);
    assert(n_wait_events == 2);
    assert(wait_events[0][0] == WAIT_EV_SUBMIT && wait_events[0][1] == 1);
    if (expect_finish) {
        assert(wait_events[1][0] == WAIT_EV_FINISH && wait_events[1][1] == 0 && finishes == 1);
    } else {
        assert(wait_events[1][0] == WAIT_EV_SUBMIT && wait_events[1][1] == 2 && finishes == 0);
    }
    for (unsigned i = 0; i < t19_nlanded; i++) {
        assert(t19_nwaits[i] == 2);
        for (unsigned j = 0; j < 2; j++)
            assert(t19_waits[i][j][0] == wait_events[j][0] && t19_waits[i][j][1] == wait_events[j][1]);
    }
    assert(!g_held && !g_held_tail && g_held_count == 0);
    for (u32 i = 0; i < 0x40; i++) assert(guest[0x2000 + i] == 0x11 && guest[0x5000 + i] == 0x22);
    assert(g_perf_xfb_hold.v[XH_CALLS_DRAW + XH_R_READ] == 1);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 2);
    assert(g_perf_xfb_hold.v[XH_LANDED_DRAW + XH_R_READ] == 2);
    xfb_case_end();
}
static void check_u2_t19(void) {
    t19_case(2, 0); /* H2 submitted: wait for submit 2 before H2 lands */
    t19_case(1, 1); /* H2 recording: wait_finish before H2 lands */
    printf("vulkan_compare: T19 mem_need_reason waits for newer held results before the fallback landing\n");
}
/* U3 T1: two held results on different pages, a CPU change on one page lands only that one */
static void check_u3_t1(void) {
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 0x40, 3);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x5000, 0x40, 3);
    h2->held = 1, h2->frame_id = 1;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    GuestSpan span = {0x2000, 0x1000};
    vk_buf_land_map_cpu(&span, 1);
    assert(!list_has(h1) && guest[0x2000] == 0x11);
    assert(g_held == h2 && g_held_tail == h2 && !h2->next && h2->hrefs != NULL && g_held_count == 1);
    for (u32 i = 0; i < 0x40; i++) assert(guest[0x2000 + i] == 0x11 && guest[0x5000 + i] == 0);
    assert(page_recs_match());
    xfb_reason_counts(XH_R_MAP_CPU, 1, 1, 0);
    printf("vulkan_compare: U3 T1 only the held result on the changed CPU page lands\n");
    xfb_clear_lists();
    free_owned();
}
/* U3 T2: the change covers no held page: zero landings, g_held is the same */
static void check_u3_t2(void) {
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 0x40, 3);
    h1->held = 1, h1->frame_id = 1;
    GfxOut* h2 = half_result(0x5000, 0x40, 3);
    h2->held = 1, h2->frame_id = 1;
    xfb_commit(h1);
    xfb_commit(h2);
    GuestSpan span = {0x7000, 0x1000};
    vk_buf_land_map_cpu(&span, 1);
    assert(g_held == h1 && g_held_tail == h2 && h1->next == h2 && h2->hprev == h1 && g_held_count == 2);
    assert(h1->hrefs != NULL && h2->hrefs != NULL && page_recs_match());
    assert(!guest[0x2000] && !guest[0x5000]);
    xfb_reason_counts(XH_R_MAP_CPU, 0, 0, 0);
    printf("vulkan_compare: U3 T2 a CPU change over no held page lands nothing\n");
    xfb_clear_lists();
    free_owned();
}
/* U3 T5: closure: H1 (older) shares bytes with H2, only H2 has a page in the span: both land, H1 first */
static void check_u3_t5(void) {
    xfb_setup();
    GfxOut* h1 = half_result(0x2000, 0x40, 3);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x2010, 0x1000, 3);
    h2->held = 1, h2->frame_id = 1, h2->composed = 1;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    GuestSpan span = {0x3000, 0x1000};
    const u64 landed0 = vk_buf_held_landed();
    vk_buf_land_map_cpu(&span, 1);
    assert(vk_buf_held_landed() - landed0 == 2); /* H2's need and H1's R5 landing */
    assert(!g_held && !g_held_tail && g_held_count == 0);
    for (u32 i = 0; i < 0x10; i++) assert(guest[0x2000 + i] == 0x11);
    for (u32 i = 0; i < 0x1000; i++) assert(guest[0x2010 + i] == 0x22);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 1);
    assert(g_perf_xfb_hold.v[XH_LANDED_ORDER] == 1);
    printf("vulkan_compare: U3 T5 closure lands the older sharing result first\n");
    xfb_clear_lists();
    free_owned();
}
/* U3 T6: a result on 2 pages with only its last page in the span lands; the first page after the span does not */
static void check_u3_t6(void) {
    xfb_setup();
    GfxOut* h = half_result(0x2ff0, 0x20, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x33, h->size);
    GfxOut* after = half_result(0x4000, 0x40, 3);
    after->held = 1, after->frame_id = 1;
    memset(after->ptr, 0x44, after->size);
    xfb_commit(h);
    xfb_commit(after);
    GuestSpan span = {0x3000, 0x1000};
    vk_buf_land_map_cpu(&span, 1);
    assert(!list_has(h) && g_held == after && g_held_tail == after && g_held_count == 1);
    for (u32 i = 0; i < 0x20; i++) assert(guest[0x2ff0 + i] == 0x33);
    for (u32 i = 0; i < 0x40; i++) assert(guest[0x4000 + i] == 0);
    assert(page_recs_match());
    printf("vulkan_compare: U3 T6 a result lands by its last page in the span, not the page after\n");
    xfb_clear_lists();
    free_owned();
}
/* U3 T7: more than 64 pages gives the same set as the buckets, and after a lost index */
static void check_u3_t7(void) {
    xfb_setup();
    GfxOut* a = half_result(0x2000, 64, 3);
    a->held = 1, a->frame_id = 1;
    GfxOut* b = half_result(0x40000, 64, 3);
    b->held = 1, b->frame_id = 1;
    GfxOut* c = half_result(0x70000, 64, 3);
    c->held = 1, c->frame_id = 1;
    xfb_commit(a);
    xfb_commit(b);
    xfb_commit(c);
    GuestSpan span = {0x1000, 66ull * 4096ull};
    HeldSet hs;
    assert(held_on_cpu(&span, 1, &hs) == 1);
    assert(hs.n == 2 && hs.v[0].o == a && hs.v[1].o == b);
    held_set_free(&hs);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_LONG_WALKS] == 1 &&
           g_perf_xfb_hold.v[XH_VISITED] == 3);
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    GuestSpan small[2] = {{0x2000, 0x1000}, {0x40000, 0x1000}};
    assert(held_on_cpu(small, 2, &hs) == 1);
    assert(hs.n == 2 && hs.v[0].o == a && hs.v[1].o == b);
    held_set_free(&hs);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_LONG_WALKS] == 0);
    g_held_walk_lost = 1;
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    assert(held_on_cpu(small, 1, &hs) == 1);
    assert(hs.n == 1 && hs.v[0].o == a);
    held_set_free(&hs);
    assert(g_perf_xfb_hold.v[XH_LONG_WALKS] == 1 && g_perf_xfb_hold.v[XH_VISITED] == 3);
    g_held_walk_lost = 0;
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    /* the last page of a range: c at 0x70 is in {0x1000, 0x70000}, not in the one that ends before it */
    GuestSpan last = {0x1000, 0x70000};
    assert(held_on_cpu(&last, 1, &hs) == 1);
    assert(hs.n == 3 && hs.v[0].o == a && hs.v[1].o == b && hs.v[2].o == c);
    held_set_free(&hs);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_LONG_WALKS] == 1 &&
           g_perf_xfb_hold.v[XH_VISITED] == 3);
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    GuestSpan before = {0x1000, 0x6f000};
    assert(held_on_cpu(&before, 1, &hs) == 1);
    assert(hs.n == 2 && hs.v[0].o == a && hs.v[1].o == b);
    held_set_free(&hs);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_LONG_WALKS] == 1 &&
           g_perf_xfb_hold.v[XH_VISITED] == 3);
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    /* a result on 2 pages with only its second page in the span: d at 0x9ff0 is on 0x9 and 0xa */
    GfxOut* d = half_result(0x9ff0, 0x20, 3);
    d->held = 1, d->frame_id = 1;
    xfb_commit(d);
    GuestSpan second = {0xa000, 66ull * 4096ull};
    assert(held_on_cpu(&second, 1, &hs) == 1);
    assert(hs.n == 2 && hs.v[0].o == b && hs.v[1].o == d);
    held_set_free(&hs);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 1 && g_perf_xfb_hold.v[XH_LONG_WALKS] == 1 &&
           g_perf_xfb_hold.v[XH_VISITED] == 4);
    printf("vulkan_compare: U3 T7 more than 64 pages and a lost index give the bucket set\n");
    xfb_clear_lists();
    free_owned();
}
/* U3 T8: the landing for a heap span: a result in the span lands, one below the new size stays held */
static void check_u3_t8(void) {
    xfb_setup();
    GfxOut* above = half_result(0x4000, 64, 3);
    above->held = 1, above->frame_id = 1;
    memset(above->ptr, 0x11, above->size);
    GfxOut* below = half_result(0x2000, 64, 3);
    below->held = 1, below->frame_id = 1;
    memset(below->ptr, 0x22, below->size);
    xfb_commit(above);
    xfb_commit(below);
    /* shrink to 0x3000: [0x3000, HEAP_END) lands above, below stays held */
    GuestSpan shrink = {0x3000, 0x80000 - 0x3000};
    vk_buf_land_map_cpu(&shrink, 1);
    assert(!list_has(above) && guest[0x4000] == 0x11);
    assert(list_has(below) && g_held == below && g_held_count == 1 && guest[0x2000] == 0);
    xfb_clear_lists();
    free_owned();
    xfb_setup();
    GfxOut* low = half_result(0x2000, 64, 3);
    low->held = 1, low->frame_id = 1;
    memset(low->ptr, 0x22, low->size);
    GfxOut* high = half_result(0x4000, 64, 3);
    high->held = 1, high->frame_id = 1;
    memset(high->ptr, 0x11, high->size);
    xfb_commit(low);
    xfb_commit(high);
    /* grow from 0x3000: the span starts at the old size; nothing below the old size lands */
    GuestSpan grow = {0x3000, 0x80000 - 0x3000};
    vk_buf_land_map_cpu(&grow, 1);
    assert(list_has(low) && g_held == low && g_held_count == 1 && guest[0x2000] == 0);
    assert(!list_has(high) && guest[0x4000] == 0x11);
    printf("vulkan_compare: U3 T8 a heap span lands only its held results\n");
    xfb_clear_lists();
    free_owned();
}
/* U3 T11: switch off: a CPU map landing does no held lookup or allocation; the ordinary part lands */
static void check_u3_t11(void) {
    xfb_setup();
    g_perf_compare = 0;
    GfxOut* o = half_result(0x2000, 64, 3);
    o->frame_id = 1;
    memset(o->ptr, 0x44, o->size);
    xfb_commit(o);
    GuestSpan span = {0x2000, 0x1000};
    g_perf_xfb_hold.v[XH_LOOKUPS] = g_perf_xfb_hold.v[XH_VISITED] = g_perf_xfb_hold.v[XH_LONG_WALKS] = 0;
    alloc_fails = 1;
    vk_buf_land_map_cpu(&span, 1);
    alloc_fails = 0;
    assert(!g_held && g_held_count == 0 && !g_out && !g_gfx_any);
    assert(guest[0x2000] == 0x44 && finishes == 1);
    assert(g_perf_xfb_hold.v[XH_LOOKUPS] == 0 && g_perf_xfb_hold.v[XH_VISITED] == 0 &&
           g_perf_xfb_hold.v[XH_LONG_WALKS] == 0);
    printf("vulkan_compare: U3 T11 switch off does no held lookup or allocation\n");
    xfb_clear_lists();
    free_owned();
}
/* U3 T12: an unmapped (~0) held result stays at a CPU change, and lands at the GPU mapping change of its page */
static void check_u3_t12(void) {
    xfb_setup();
    const u64 pg = 0x4000;
    unmapped[pg >> 12] = 1;
    GfxOut* h = half_result(pg, 0x40, 3);
    h->pages[0] = h->vmap[0] = ~0ull;
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x77, h->size);
    xfb_commit(h);
    assert(h->pages[0] == ~0ull && g_held == h && g_held_count == 1);
    GuestSpan span = {pg, 0x1000};
    vk_buf_land_map_cpu(&span, 1);
    assert(g_held == h && g_held_count == 1 && guest[pg] == 0);
    mem_need_reason(pg, 0x40, WB_MAP);
    unmapped[pg >> 12] = 0;
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 0x40; i++) assert(guest[pg + i] == 0x77);
    printf("vulkan_compare: U3 T12 an unmapped held result stays at a CPU change and lands at its GPU mapping change\n");
    xfb_clear_lists();
    free_owned();
}
/* U5b: held results outside the frame window land in order, their bytes reach guest memory, and landed_recycle grows */
static void check_u5b_land_recycle(void) {
    xfb_setup();
    g_frame_id = 1 + g_vk_frames;
    GfxOut* h1 = half_result(0x2000, 64, 3);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x4000, 64, 3);
    h2->held = 1, h2->frame_id = 1;
    memset(h2->ptr, 0x22, h2->size);
    GfxOut* young = half_result(0x6000, 64, 3);
    young->held = 1, young->frame_id = 2;
    memset(young->ptr, 0x33, young->size);
    xfb_commit(h1);
    xfb_commit(h2);
    xfb_commit(young);
    assert(g_held == h1 && g_held_tail == young);
    vk_buf_xfb_land_old();
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x11 && guest[0x4000 + i] == 0x22);
    assert(guest[0x6000] == 0);
    assert(g_held == young && g_held_tail == young && !young->next && g_held_count == 1 && g_gfx_held_any);
    assert(g_perf_xfb_hold.v[XH_LANDED_RECYCLE] == 2);
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 0 && g_perf_xfb_hold.v[XH_LANDED_ORDER] == 0);
    assert(page_recs_match() && !vk_buf_pending_landing());
    printf("vulkan_compare: U5b held results outside the window land and count landed_recycle\n");
    xfb_clear_lists();
    free_owned();
}
/* U5b: a capture that is not whole is an ordinary result: no supersede, and R lands before it */
static void check_u5b_nonwhole_keeps_held(void) {
    xfb_setup();
    g_frame_id = 2;
    GfxOut* r = half_result(0x3000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    GfxOut* p = half_result(0x3000, 64, 4);
    p->frame_id = 2, p->composed = 1;
    memset(p->ptr, 0x22, p->size);
    xfb_commit(p); /* a not-whole capture: it calls neither xfb_supersede nor vk_buf_xfb_hold */
    assert(g_held == r && g_held_tail == r && g_held_count == 1);
    assert(g_out == p && g_out_tail == p && !p->next && p->seq > r->seq);
    assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 0);
    assert(guest[0x3000] == 0);
    assert(vk_buf_frame_land_one(4) == 1); /* R lands first */
    assert(g_out == p && !g_held && g_held_count == 0 && g_perf_xfb_hold.v[XH_LANDED_ORDER] == 1);
    assert(guest[0x3000] == 0x11);
    assert(vk_buf_frame_land_one(4) == 1);
    assert(!g_out && !g_gfx_any && guest[0x3000] == 0x22);
    for (u32 i = 0; i < 64; i++) assert(guest[0x3000 + i] == 0x22);
    printf("vulkan_compare: U5b a not-whole capture keeps held R, which lands before it\n");
    xfb_clear_lists();
    free_owned();
}
/* U5b: the recycle landing closes the held result's read watch as written, not as stale */
static void check_u5b_land_probe(void) {
    xfb_setup();
    g_readwatch_on = 1;
    g_frame_id = 1 + g_vk_frames;
    GfxOut* h = half_result(0x2000, 64, 3);
    h->held = 1, h->frame_id = 1;
    rw_ncalls = 0;
    xfb_commit(h);
    assert(rw_ncalls == 1 && rw_calls[0].kind == RWK_HOLD);
    rw_ncalls = 0;
    vk_buf_xfb_land_old();
    assert(rw_ncalls == 3 && rw_calls[0].kind == RWK_BEGIN && rw_calls[0].addr == 0x2000 &&
           rw_calls[0].size == 64 && rw_calls[1].kind == RWK_END && rw_calls[1].addr == 0x2000 &&
           rw_calls[1].size == 64 && rw_calls[2].kind == RWK_WRITTEN && rw_calls[2].addr == 0x2000 &&
           rw_calls[2].size == 64);
    g_readwatch_on = 0;
    printf("vulkan_compare: U5b the recycle landing closes the read watch as written\n");
    xfb_clear_lists();
    free_owned();
}
static void u6_reset(void) {
    n_back_calls = n_copy_calls = n_copy_regions = n_barrier_calls = n_u6_events = 0;
    memset(back_replies, 0, sizeof back_replies);
    memset(back_calls, 0, sizeof back_calls);
    memset(copy_calls, 0, sizeof copy_calls);
    memset(barrier_calls, 0, sizeof barrier_calls);
    back_fail_at = 0;
    invalidate_hook = NULL;
    g_inv_mem = NULL;
    g_inv_frame = 0;
}
/* T6-1: held results of one submit and an ordinary result all copy back; another submit's held result stays */
static void check_u6_t6_1(void) {
    xfb_setup();
    u6_reset();
    GfxOut* h1 = half_result(0x2000, 64, 3);
    h1->held = 1, h1->frame = 10, h1->frame_id = 1, h1->buf = 101, h1->off = 0x100;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x3000, 64, 3);
    h2->held = 1, h2->frame = 10, h2->frame_id = 1, h2->buf = 101, h2->off = 0x200;
    memset(h2->ptr, 0x22, h2->size);
    GfxOut* ordin = half_result(0x4000, 64, 3);
    ordin->frame = 10, ordin->frame_id = 1, ordin->buf = 102, ordin->off = 0x300;
    memset(ordin->ptr, 0x33, ordin->size);
    GfxOut* other = half_result(0x5000, 64, 3);
    other->held = 1, other->frame = 11, other->frame_id = 2, other->buf = 103, other->off = 0x400;
    memset(other->ptr, 0x44, other->size);
    u8* other_ptr = other->ptr;
    VmaAllocation other_mem = other->mem;
    xfb_commit(h1);
    xfb_commit(h2);
    xfb_commit(ordin);
    xfb_commit(other);
    u8 copy1[64], copy2[64], copy_o[64];
    memset(copy1, 0x11, sizeof copy1);
    memset(copy2, 0x22, sizeof copy2);
    memset(copy_o, 0x33, sizeof copy_o);
    back_replies[0] = (BackReply){.ptr = copy_o, .buf = 202, .off = 0x5000, .mem = (VmaAllocation)(uintptr_t)0x202};
    back_replies[1] = (BackReply){.ptr = copy1, .buf = 201, .off = 0x4000, .mem = (VmaAllocation)(uintptr_t)0x201};
    back_replies[2] = (BackReply){.ptr = copy2, .buf = 201, .off = 0x4040, .mem = (VmaAllocation)(uintptr_t)0x201};
    vk_buf_host_barrier(1, 10);
    assert(n_back_calls == 3 && n_copy_regions == 3);
    assert(h1->ptr == copy1 && h1->mem == (VmaAllocation)(uintptr_t)0x201);
    assert(h2->ptr == copy2 && h2->mem == (VmaAllocation)(uintptr_t)0x201);
    assert(ordin->ptr == copy_o && ordin->mem == (VmaAllocation)(uintptr_t)0x202);
    assert(h1->buf == 101 && h1->off == 0x100 && h2->buf == 101 && h2->off == 0x200);
    assert(other->ptr == other_ptr && other->mem == other_mem && other->buf == 103 && other->off == 0x400);
    u32 seen = 0;
    for (u32 i = 0; i < n_copy_calls; i++)
        for (u32 j = 0; j < copy_calls[i].n; j++) {
            const VkBufferCopy* r = &copy_calls[i].regions[j];
            if (copy_calls[i].src == 101 && copy_calls[i].dst == 201 &&
                r->srcOffset == 0x100 && r->dstOffset == 0x4000 && r->size == 64) seen |= 1;
            if (copy_calls[i].src == 101 && copy_calls[i].dst == 201 &&
                r->srcOffset == 0x200 && r->dstOffset == 0x4040 && r->size == 64) seen |= 2;
            if (copy_calls[i].src == 102 && copy_calls[i].dst == 202 &&
                r->srcOffset == 0x300 && r->dstOffset == 0x5000 && r->size == 64) seen |= 4;
        }
    assert(seen == 7);
    assert(n_barrier_calls == 2);
    assert(n_u6_events == 4 && u6_events[0] == 2 && u6_events[1] == 1 && u6_events[2] == 1 && u6_events[3] == 2);
    printf("vulkan_compare: T6-1 held results of one submit copy back with the ordinary result\n");
    xfb_case_end();
}
/* T6-2: a submit with held results and no ordinary result still copies them back */
static void check_u6_t6_2(void) {
    xfb_setup();
    u6_reset();
    GfxOut* h1 = half_result(0x2000, 64, 3);
    h1->held = 1, h1->frame = 10, h1->frame_id = 1, h1->buf = 101, h1->off = 0x100;
    memset(h1->ptr, 0x11, h1->size);
    GfxOut* h2 = half_result(0x3000, 64, 3);
    h2->held = 1, h2->frame = 10, h2->frame_id = 1, h2->buf = 101, h2->off = 0x200;
    memset(h2->ptr, 0x22, h2->size);
    xfb_commit(h1);
    xfb_commit(h2);
    assert(!g_out);
    u8 copy1[64], copy2[64];
    memset(copy1, 0x11, sizeof copy1);
    memset(copy2, 0x22, sizeof copy2);
    back_replies[0] = (BackReply){.ptr = copy1, .buf = 201, .off = 0x4000, .mem = (VmaAllocation)(uintptr_t)0x201};
    back_replies[1] = (BackReply){.ptr = copy2, .buf = 201, .off = 0x4040, .mem = (VmaAllocation)(uintptr_t)0x201};
    vk_buf_host_barrier(1, 10);
    assert(n_back_calls == 2 && n_copy_calls == 1 && n_copy_regions == 2);
    assert(copy_calls[0].src == 101 && copy_calls[0].dst == 201 && copy_calls[0].n == 2);
    assert(h1->ptr == copy1 && h1->mem == (VmaAllocation)(uintptr_t)0x201);
    assert(h2->ptr == copy2 && h2->mem == (VmaAllocation)(uintptr_t)0x201);
    assert(n_barrier_calls == 2);
    assert(n_u6_events == 3 && u6_events[0] == 2 && u6_events[1] == 1 && u6_events[2] == 2);
    printf("vulkan_compare: T6-2 a submit with held results only copies them back\n");
    xfb_case_end();
}
/* T6-3: the second held result gets no back ring copy and keeps its output ring bytes, which still land */
static void check_u6_t6_3(void) {
    xfb_setup();
    u6_reset();
    GfxOut* h1 = half_result(0x2000, 64, 3);
    h1->held = 1, h1->frame = 10, h1->frame_id = 1, h1->buf = 101, h1->off = 0x100;
    GfxOut* h2 = half_result(0x3000, 64, 3);
    h2->held = 1, h2->frame = 10, h2->frame_id = 1, h2->buf = 101, h2->off = 0x200;
    memset(h1->ptr, 0x00, h1->size);
    memset(h2->ptr, 0x22, h2->size);
    u8* ring1 = h1->ptr;
    u8* ring2 = h2->ptr;
    xfb_commit(h1);
    xfb_commit(h2);
    u8 copy1[64];
    memset(copy1, 0x11, sizeof copy1);
    back_replies[0] = (BackReply){.ptr = copy1, .buf = 201, .off = 0x4000, .mem = (VmaAllocation)(uintptr_t)0x201};
    back_fail_at = 2;
    vk_buf_host_barrier(1, 10);
    assert(n_back_calls == 2 && n_copy_calls == 1 && n_copy_regions == 1);
    assert(h1->ptr == copy1 && h1->mem == (VmaAllocation)(uintptr_t)0x201 && h1->ptr != ring1);
    assert(h2->ptr == ring2 && h2->mem == (VmaAllocation)(uintptr_t)1);
    g_frame_id = 1 + g_vk_frames;
    vk_buf_xfb_land_old();
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x11 && guest[0x3000 + i] == 0x22);
    printf("vulkan_compare: T6-3 a held result without a back copy keeps its output ring and lands\n");
    xfb_case_end();
}
/* T6-4: a held result landed through land_old writes the back ring bytes, not the output ring bytes */
static void check_u6_t6_4(void) {
    xfb_setup();
    u6_reset();
    GfxOut* h = half_result(0x2000, 64, 8);
    h->held = 1, h->frame = 10, h->frame_id = 1, h->buf = 101, h->off = 0x100;
    memset(h->ptr, 0x00, h->size);
    xfb_commit(h);
    u8 copy[64];
    memset(copy, 0x11, sizeof copy);
    back_replies[0] = (BackReply){.ptr = copy, .buf = 201, .off = 0x4000, .mem = (VmaAllocation)(uintptr_t)0x201};
    vk_buf_host_barrier(1, 10);
    assert(h->ptr == copy && h->mem == (VmaAllocation)(uintptr_t)0x201);
    assert(n_copy_regions == 1);
    g_frame_id = 1 + g_vk_frames;
    vk_buf_xfb_land_old();
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x11);
    printf("vulkan_compare: T6-4 land_old writes the back ring copy of a held result\n");
    xfb_case_end();
}
static void u6_t65_submit(void) { vk_buf_host_barrier(1, 1001); }
static void u6_t65_read(void) {
    assert(n_copy_calls == 1 && n_copy_regions == 1);
    u6_event(3);
}
/* T6-5: a range need lands a held result of the open recording: the copy is recorded before the read */
static void check_u6_t6_5(void) {
    xfb_setup();
    u6_reset();
    GfxOut* h = half_result(0x2000, 64, 8);
    h->held = 1, h->frame = 1001, h->frame_id = 1, h->buf = 101, h->off = 0x100;
    memset(h->ptr, 0x00, h->size);
    xfb_commit(h);
    u8 copy[64];
    memset(copy, 0x11, sizeof copy);
    back_replies[0] = (BackReply){.ptr = copy, .buf = 201, .off = 0x4000, .mem = (VmaAllocation)(uintptr_t)0x201};
    wait_finish_hook = u6_t65_submit;
    invalidate_hook = u6_t65_read;
    mem_need_reason(0x2000, 64, WB_READ);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x11);
    assert(n_back_calls == 1 && n_copy_calls == 1 && n_copy_regions == 1);
    assert(copy_calls[0].src == 101 && copy_calls[0].dst == 201 &&
           copy_calls[0].regions[0].srcOffset == 0x100 && copy_calls[0].regions[0].dstOffset == 0x4000 &&
           copy_calls[0].regions[0].size == 64);
    assert(n_barrier_calls == 2);
    assert(n_u6_events == 4 && u6_events[0] == 2 && u6_events[1] == 1 && u6_events[2] == 2 &&
           u6_events[3] == 3);
    printf("vulkan_compare: T6-5 a range need of an open recording copies before it lands\n");
    invalidate_hook = NULL;
    xfb_case_end();
}
/* T7-1: P's original bytes come after the held result that vk_stage_output lands */
static void u7_t71_land(void) {
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 64});
}
static void check_u7_t7_1(void) {
    xfb_setup();
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    assert(g_held == r && g_held_count == 1 && guest[0x2000] == 0);
    stage_output_hook = u7_t71_land;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_writable(0x2000, 64, &buf, &off) == 1);
    assert(!g_held && g_held_count == 0);
    GfxOut* p = g_prep;
    assert(p && g_prep_tail == p && !p->next);
    assert(p->addr == 0x2000 && p->size == 64 && p->composed == 0 && p->passed_held == 0);
    for (u32 i = 0; i < 64; i++) assert(p->org[i] == 0x11);
    printf("vulkan_compare: T7-1 P's original bytes follow a held result landed by vk_stage_output\n");
    stage_output_hook = NULL;
    xfb_case_end();
}
/* T7-2: passed_held follows landings in walk_cand and out_rebase_later; both 0 does not */
static void check_u7_t7_2(void) {
    xfb_setup();
    GfxOut* p = half_result(0x2000, 64, 3);
    p->passed_held = 1;
    GfxOut* q = half_result(0x3000, 64, 3);
    u32 n = 0;
    assert(walk_cand(p, 0x51, &n) == 1 && n == 1 && g_wcand[0] == p && p->wstamp == 0x51);
    assert(walk_cand(q, 0x51, &n) == 1 && n == 1 && q->wstamp != 0x51);
    free(p);
    free(q);
    xfb_case_end();
    xfb_setup();
    g_perf_compare = 0;
    GfxOut* e = half_result(0x2000, 64, 3);
    GfxOut* o = half_result(0x2000, 64, 3);
    GfxOut* z = half_result(0x2000, 64, 3);
    memset(e->ptr, 0x11, e->size);
    memset(o->ptr, 0x22, o->size);
    memset(z->ptr, 0x33, z->size);
    o->passed_held = 1;
    half_commit(e);
    half_commit(o);
    half_commit(z);
    assert(vk_buf_frame_land_one(3) == 1);
    assert(g_out == o && o->next == z && g_out_tail == z);
    assert(guest[0x2000] == 0x11);
    for (u32 i = 0; i < 64; i++) assert(o->org[i] == 0x11);
    for (u32 i = 0; i < 64; i++) assert(z->org[i] == 0);
    printf("vulkan_compare: T7-2 passed_held follows landings, both 0 does not\n");
    xfb_case_end();
    g_perf_compare = 0;
}
/* T7-3: composed behaves as before in walk_cand and out_rebase_later */
static void check_u7_t7_3(void) {
    xfb_setup();
    GfxOut* p = half_result(0x2000, 64, 3);
    p->composed = 1;
    u32 n = 0;
    assert(walk_cand(p, 0x61, &n) == 1 && n == 1 && g_wcand[0] == p && p->wstamp == 0x61);
    free(p);
    xfb_case_end();
    xfb_setup();
    g_perf_compare = 0;
    GfxOut* e = half_result(0x2000, 64, 3);
    GfxOut* o = half_result(0x2000, 64, 3);
    memset(e->ptr, 0x11, e->size);
    memset(o->ptr, 0x22, o->size);
    o->composed = 1;
    half_commit(e);
    half_commit(o);
    assert(vk_buf_frame_land_one(3) == 1);
    assert(g_out == o && !o->next && g_out_tail == o);
    assert(guest[0x2000] == 0x11);
    for (u32 i = 0; i < 64; i++) assert(o->org[i] == 0x11);
    printf("vulkan_compare: T7-3 composed still is a candidate and rebases\n");
    xfb_case_end();
    g_perf_compare = 0;
}
/* T8: a capture copy passes over a held result of the same range and an older frame_id (design u5 rule 2) */
static void u8_t81_land(void) {
    assert(g_pass_over.on == 1 && g_pass_over.addr == 0x2000 && g_pass_over.len == 64 &&
           g_pass_over.frame_id == g_frame_id);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 64});
}
static void check_u8_t8_1(void) {
    xfb_setup();
    g_frame_id = 2;
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    stage_output_hook = u8_t81_land;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    assert(g_held == r && g_held_count == 1);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0);
    assert(finishes == 0);
    GfxOut* p = g_prep;
    assert(p && g_prep_tail == p && !p->next);
    assert(p->addr == 0x2000 && p->size == 64 && p->composed == 0 && p->passed_held == 1);
    assert(g_pass_over.on == 0);
    printf("vulkan_compare: T8-1 a capture passes over a held result of the same range\n");
    stage_output_hook = NULL;
    xfb_case_end();
}
static void u8_t82_land(void) {
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 64});
}
static void check_u8_t8_2(void) {
    xfb_setup();
    g_frame_id = 2;
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    stage_output_hook = u8_t82_land;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_writable(0x2000, 64, &buf, &off) == 1);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x11);
    assert(finishes == 1);
    GfxOut* p = g_prep;
    assert(p && g_prep_tail == p && !p->next);
    assert(p->addr == 0x2000 && p->size == 64 && p->composed == 0 && p->passed_held == 0);
    assert(g_pass_over.on == 0);
    printf("vulkan_compare: T8-2 vk_buf_copy_writable lands the held result as before\n");
    stage_output_hook = NULL;
    xfb_case_end();
}
static void u8_t83_land(void) {
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 64});
}
static void check_u8_t8_3(void) {
    xfb_setup();
    g_frame_id = 2;
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 2;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    stage_output_hook = u8_t83_land;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x11);
    assert(finishes == 1);
    GfxOut* p = g_prep;
    assert(p && p->passed_held == 0);
    assert(g_pass_over.on == 0);
    printf("vulkan_compare: T8-3 a held result of the same frame_id is not passed over\n");
    stage_output_hook = NULL;
    xfb_case_end();
}
static void u8_t84_other_gva(void) {
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x3000, .len = 64});
}
static void u8_t84_other_len(void) {
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 32});
}
static void check_u8_t8_4(void) {
    xfb_setup();
    g_frame_id = 2;
    GfxOut* r = half_result(0x3000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    stage_output_hook = u8_t84_other_gva;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x3000 + i] == 0x11);
    assert(finishes == 1);
    GfxOut* p = g_prep;
    assert(p && p->addr == 0x2000 && p->size == 64 && p->passed_held == 0);
    assert(g_pass_over.on == 0);
    stage_output_hook = NULL;
    xfb_case_end();
    xfb_setup();
    g_frame_id = 2;
    r = half_result(0x2000, 32, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x22, r->size);
    xfb_commit(r);
    stage_output_hook = u8_t84_other_len;
    buf = 0, off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 32; i++) assert(guest[0x2000 + i] == 0x22);
    assert(guest[0x2020] == 0);
    assert(finishes == 1);
    p = g_prep;
    assert(p && p->addr == 0x2000 && p->size == 64 && p->passed_held == 0);
    assert(g_pass_over.on == 0);
    printf("vulkan_compare: T8-4 a held result of another range is not passed over\n");
    stage_output_hook = NULL;
    xfb_case_end();
}
static void check_u8_t8_5(void) {
    xfb_setup();
    g_frame_id = 2;
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    stage_output_fail = 1;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 0);
    assert(g_pass_over.on == 0);
    assert(!g_prep && !g_prep_tail);
    assert(g_held == r && g_held_count == 1);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0);
    assert(vk_buf_copy_capture(0, 64, &buf, &off) == 0);
    assert(g_pass_over.on == 0);
    printf("vulkan_compare: T8-5 a capture copy that fails clears the pass-over\n");
    stage_output_fail = 0;
    xfb_case_end();
}
static void check_u8_t8_6(void) {
    xfb_setup();
    u6_reset();
    g_frame_id = 2;
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1, r->buf = 401, r->off = 0x80;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    GfxOut* q = half_result(0x2000, 32, 3);
    q->frame_id = 2, q->buf = 501, q->off = 0x100;
    memset(q->ptr, 0x22, q->size);
    xfb_commit(q);
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    assert(n_copy_calls >= 1 && copy_calls[0].src == q->buf && copy_calls[0].n == 1 &&
           copy_calls[0].regions[0].size == 32);
    assert(g_held == r && g_held_count == 1);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0);
    assert(finishes == 0);
    GfxOut* p = g_prep;
    assert(p && g_prep_tail == p && !p->next);
    assert(p->addr == 0x2000 && p->size == 64 && p->composed == 1 && p->passed_held == 1);
    assert(g_pass_over.on == 0);
    u32 bytes = 0;
    for (u32 i = 0; i < n_copy_calls; i++) {
        assert(copy_calls[i].src == q->buf);
        for (u32 j = 0; j < copy_calls[i].n; j++) {
            assert(copy_calls[i].src != r->buf);
            bytes += copy_calls[i].regions[j].size;
        }
    }
    assert(bytes == 32);
    printf("vulkan_compare: T8-6 a capture composition passes over a held result and composes the rest\n");
    u6_reset();
    xfb_case_end();
}
static void check_u8_t8_7(void) {
    xfb_setup();
    g_frame_id = 2;
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    g_pass_over.addr = 0x2000;
    g_pass_over.len = 64;
    g_pass_over.frame_id = 2;
    g_pass_over.on = 1;
    assert(out_any_meets(0x2000, 64) == 0);
    assert(g_pass_over.passed == 1);
    memset(&g_pass_over, 0, sizeof g_pass_over);
    assert(out_any_meets(0x2000, 64) == 1);
    printf("vulkan_compare: T8-7 out_any_meets passes over the held result\n");
    memset(&g_pass_over, 0, sizeof g_pass_over);
    xfb_case_end();
}
/* U5b2b2 T9: R held at 0x2000, 64, frame_id 1; a capture at g_frame_id 2 makes P. Returns P, with R still held. */
static GfxOut* t9_capture_held(GfxOut** r_out) {
    xfb_setup();
    g_frame_id = 2;
    memset(guest + 0x2000, 0x5A, 64);
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    assert(g_held == r && g_held_count == 1);
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    vk_buf_xfb_hold(0x2000, 64, buf);
    GfxOut* p = g_prep;
    assert(p && p != r && p->held && p->addr == 0x2000 && p->size == 64);
    if (r_out) *r_out = r;
    return p;
}
/* T9-1: the commit of P supersedes R, and guest memory stays unchanged */
static void check_u5b_t9_1(void) {
    GfxOut* r;
    GfxOut* p = t9_capture_held(&r);
    assert(g_held == r && g_held_count == 1);
    vk_buf_writable_commit();
    assert(g_held == p && g_held_tail == p && !p->next && g_held_count == 1);
    assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 1);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x5A);
    assert(finishes == 0);
    printf("vulkan_compare: T9-1 the commit of a captured held result supersedes the older held result\n");
    xfb_case_end();
}
/* T9-2: an abandoned draw keeps R held; landing R writes R's bytes */
static void check_u5b_t9_2(void) {
    GfxOut* r;
    t9_capture_held(&r);
    vk_buf_writable_abort();
    assert(g_held == r && g_held_tail == r && g_held_count == 1);
    assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 0);
    assert(!g_prep && !g_prep_tail);
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x11);
    printf("vulkan_compare: T9-2 an abandoned draw keeps the older held result\n");
    xfb_case_end();
}
/* T9-3: after the commit, P's bytes win on landing, including one byte equal to the original guest byte */
static void check_u5b_t9_3(void) {
    GfxOut* r;
    GfxOut* p = t9_capture_held(&r);
    memset(p->ptr, 0x22, p->size);
    p->ptr[7] = 0x5A;
    r->ptr[7] = 0x11;
    vk_buf_writable_commit();
    assert(g_held == p && g_held_tail == p && !p->next && g_held_count == 1);
    assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 1);
    u8 expect[64];
    memcpy(expect, p->ptr, sizeof expect);
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == expect[i]);
    assert(expect[7] == 0x5A && expect[8] == 0x22);
    printf("vulkan_compare: T9-3 after the commit, the bytes of P win in guest memory\n");
    xfb_case_end();
}
/* T9-4: R and P with the same frame_id both stay held after the commit */
static void check_u5b_t9_4(void) {
    xfb_setup();
    g_frame_id = 2;
    memset(guest + 0x2000, 0x5A, 64);
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 2;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    vk_buf_xfb_hold(0x2000, 64, buf);
    GfxOut* p = g_prep;
    assert(p && p->held && p->frame_id == 2);
    vk_buf_writable_commit();
    assert(g_held == r && r->next == p && g_held_tail == p && !p->next && g_held_count == 2);
    assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x5A);
    assert(finishes == 0);
    printf("vulkan_compare: T9-4 held results of the same frame_id both stay held\n");
    xfb_case_end();
}
/* T9-5: the commit uses P's frame_id, not g_frame_id, so R stays */
static void check_u5b_t9_5(void) {
    xfb_setup();
    g_frame_id = 2;
    memset(guest + 0x2000, 0x5A, 64);
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 2;
    memset(r->ptr, 0x11, r->size);
    xfb_commit(r);
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    vk_buf_xfb_hold(0x2000, 64, buf);
    GfxOut* p = g_prep;
    assert(p && p->held && p->frame_id == 2);
    g_frame_id = 3;
    vk_buf_writable_commit();
    assert(g_held == r && r->next == p && g_held_tail == p && !p->next && g_held_count == 2);
    assert(g_perf_xfb_hold.v[XH_SUPERSEDED] == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0x5A);
    assert(finishes == 0);
    printf("vulkan_compare: T9-5 the frame_id of P counts at the commit\n");
    xfb_case_end();
}
/* T9-6: in the commit, the stale mark of R comes before the hold of P */
static void check_u5b_t9_6(void) {
    GfxOut* r;
    GfxOut* p = t9_capture_held(&r);
    g_readwatch_on = 1;
    rw_ncalls = 0;
    vk_buf_writable_commit();
    assert(g_held == p && g_held_tail == p && !p->next && g_held_count == 1);
    assert(rw_ncalls == 2 && rw_calls[0].kind == RWK_STALE && rw_calls[0].addr == 0x2000 &&
           rw_calls[0].size == 64 && rw_calls[0].n == 1 && rw_calls[1].kind == RWK_HOLD &&
           rw_calls[1].addr == 0x2000 && rw_calls[1].size == 64 && rw_calls[1].n == 1);
    g_readwatch_on = 0;
    printf("vulkan_compare: T9-6 the commit marks R stale before it holds P\n");
    xfb_case_end();
}
/* T10-1: R (passed over) still lands before a newer held result H that meets it, before an abandoned draw */
static void u5fix_t10_1_land(void) {
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 64});
}
static void check_u5fix_t10_1(void) {
    xfb_setup();
    g_frame_id = 3;
    memset(guest + 0x2000, 0x5A, 0x60);
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1, r->composed = 1;
    memset(r->ptr, 0xBB, r->size);
    GfxOut* h = half_result(0x2020, 64, 3);
    h->held = 1, h->frame_id = 1, h->composed = 1;
    memset(h->ptr, 0xCC, h->size);
    xfb_commit(r);
    xfb_commit(h);
    assert(g_held == r && r->next == h && g_held_tail == h && g_held_count == 2);
    stage_output_hook = u5fix_t10_1_land;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    assert(g_prep && g_prep->addr == 0x2000 && g_prep->size == 64);
    vk_buf_writable_abort();
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    assert(!g_prep && !g_held && g_held_count == 0);
    for (u32 i = 0; i < 0x20; i++) assert(guest[0x2000 + i] == 0xBB);
    for (u32 i = 0x20; i < 0x60; i++) assert(guest[0x2000 + i] == 0xCC);
    printf("vulkan_compare: T10-1 a passed-over held blocker lands before the newer held result\n");
    stage_output_hook = NULL;
    xfb_case_end();
}
/* T10-2: with g_perf_compare == 2, a held result of g_prep stays in the walk index and rebases before its commit */
static GfxOut* u5fix_t10_2_r;
static void u5fix_t10_2_pass(void) {
    assert(out_passed_over(u5fix_t10_2_r) == 1);
}
static void check_u5fix_t10_2(void) {
    xfb_setup();
    assert(g_perf_compare == 2);
    g_frame_id = 3;
    memset(guest + 0x2000, 0xAA, 64);
    GfxOut* r = half_result(0x2000, 64, 3);
    r->held = 1, r->frame_id = 1;
    memset(r->ptr, 0xBB, r->size);
    xfb_commit(r);
    assert(g_held == r && g_held_count == 1);
    u5fix_t10_2_r = r;
    stage_output_hook = u5fix_t10_2_pass;
    VkBuffer buf = 0;
    u64 off = 0;
    assert(vk_buf_copy_capture(0x2000, 64, &buf, &off) == 1);
    stage_output_hook = NULL;
    GfxOut* p = g_prep;
    assert(p && p->addr == 0x2000 && p->size == 64 && p->passed_held == 1);
    assert(p->org[0] == 0xAA && p->ptr[0] == 0xAA);
    vk_buf_xfb_hold(0x2000, 64, buf);
    assert(p->held && g_held == r && g_held_count == 1);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = 0x2000, .len = 64});
    assert(!g_held && g_held_count == 0 && guest[0x2000] == 0xBB);
    vk_buf_writable_commit();
    assert(g_held == p && g_held_count == 1 && p->held);
    land_reason(WB_MAP, HELD_LAND_ALL, NULL);
    assert(!g_held && g_held_count == 0);
    for (u32 i = 0; i < 64; i++) assert(guest[0x2000 + i] == 0xAA);
    printf("vulkan_compare: T10-2 a held prep result rebases from a landing before commit\n");
    u5fix_t10_2_r = NULL;
    xfb_case_end();
}
static void check_three_frame_window(void) {
    xfb_setup();
    g_vk_frames = 3;
    GfxOut* h = half_result(0x2000, 64, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x55, h->size);
    xfb_commit(h);
    g_frame_id = 3;
    vk_buf_xfb_land_old();
    assert(g_held == h && g_held_count == 1);
    g_frame_id++;
    vk_buf_xfb_land_old();
    assert(!g_held && !g_held_count && guest[0x2000] == 0x55);
    g_vk_frames = 2;
    xfb_case_end();
}
/* T-j: with the switch on one recycled held landing adds one landing of kind recycle with its size and pages; an
   ordinary landing adds nothing; with the switch off a held landing adds nothing */
static void check_u7_t_j(void) {
    const u32 size = 0x1234; /* two pages */
    xfb_setup();
    g_xfb_land_times = 1;
    GfxOut* h = half_result(0x2000, size, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x11, h->size);
    xfb_commit(h);
    g_frame_id = 1 + g_vk_frames;
    vk_buf_xfb_land_old();
    assert(g_perf_xfb_land.landings == 1 && g_perf_xfb_land.kind == XLK_RECYCLE);
    assert(g_perf_xfb_land.bytes == size && g_perf_xfb_land.pages == 2);
    assert(g_perf_xfb_land.ns == g_perf_xfb_land.total);
    xfb_setup();
    g_xfb_land_times = 1;
    GfxOut* o = half_result(0x2000, 64, 3);
    o->frame_id = 1;
    memset(o->ptr, 0x22, o->size);
    xfb_commit(o);
    assert(vk_buf_frame_land_one(3) == 1);
    assert(g_perf_xfb_land.landings == 0 && g_perf_xfb_land.ns == 0);
    xfb_setup();
    GfxOut* off = half_result(0x2000, 64, 3);
    off->held = 1, off->frame_id = 1;
    memset(off->ptr, 0x33, off->size);
    xfb_commit(off);
    g_frame_id = 1 + g_vk_frames;
    vk_buf_xfb_land_old();
    assert(g_perf_xfb_land.landings == 0 && g_perf_xfb_land.ns == 0);
    printf("vulkan_compare: T-j held land times count a recycled held landing only with the switch on\n");
    xfb_clear_lists();
    free_owned();
}
/* T-k: the land times keep kind need and order for their landings */
static void check_u7_t_k(void) {
    xfb_setup();
    g_xfb_land_times = 1;
    GfxOut* h = half_result(0x3000, 64, 3);
    h->held = 1, h->frame_id = 1;
    memset(h->ptr, 0x11, h->size);
    xfb_commit(h);
    land_reason(WB_DRAW, HELD_LAND_RANGE, &(HeldStart){.gva = h->addr, .len = h->size});
    assert(g_perf_xfb_hold.v[XH_LANDED_NEED] == 1);
    assert(g_perf_xfb_land.landings == 1 && g_perf_xfb_land.kind == XLK_NEED);
    assert(g_perf_xfb_land.bytes == 64 && g_perf_xfb_land.pages == 1);
    xfb_setup();
    g_xfb_land_times = 1;
    GfxOut* h1 = half_result(0x1000, 0x40, 5);
    h1->held = 1, h1->frame_id = 1;
    memset(h1->ptr, 0x22, h1->size);
    GfxOut* o = half_result(0x1020, 0x40, 6);
    o->frame_id = 1;
    memset(o->ptr, 0x33, o->size);
    xfb_commit(h1);
    xfb_commit(o);
    assert(vk_buf_frame_land_one(6) == 1);
    assert(g_perf_xfb_hold.v[XH_LANDED_ORDER] == 1);
    assert(g_perf_xfb_land.landings == 1 && g_perf_xfb_land.kind == XLK_ORDER);
    assert(g_perf_xfb_land.bytes == 0x40 && g_perf_xfb_land.pages == 1);
    printf("vulkan_compare: T-k held land times keep kind need and order\n");
    g_xfb_land_times = 0;
    xfb_case_end();
}
static int t_l_nested_done;
static void t_l_land_nested(void) {
    if (t_l_nested_done) return;
    t_l_nested_done = 1;
    vk_buf_xfb_land_old();
}
/* R-e: a held landing inside another gives two landings, the longest with nested one, and resets g_xl_nested */
static void check_u7_t_l(void) {
    xfb_setup();
    g_xfb_land_times = 1;
    GfxOut* a = half_result(0x2000, 64, 3);
    a->held = 1, a->frame_id = 1;
    memset(a->ptr, 0x11, a->size);
    xfb_commit(a);
    GfxOut* b = half_result(0x3000, 64, 3);
    b->held = 1, b->frame_id = 1;
    memset(b->ptr, 0x22, b->size);
    xfb_commit(b);
    g_frame_id = 1 + g_vk_frames;
    g_inv_mem = NULL;
    g_inv_frame = 0;
    t_l_nested_done = 0;
    invalidate_hook = t_l_land_nested;
    vk_buf_xfb_land_old();
    invalidate_hook = NULL;
    assert(!g_held && g_held_count == 0);
    assert(g_perf_xfb_land.landings == 2 && g_perf_xfb_land.nested == 1);
    assert(g_xl_nested == NULL);
    printf("vulkan_compare: R-e nested held landing counts two landings and one nested\n");
    g_xfb_land_times = 0;
    xfb_case_end();
}
int main(void) {
    check_level2();
    check_found();
    check_lost();
    check_collide();
    check_src();
    check_pool();
    check_bound();
    check_abort();
    check_half_land_head();
    check_half_land_tail();
    check_xfb_hold_order();
    check_xfb_readwatch();
    check_xfb_hold_shared();
    check_xfb_held_land();
    check_u2_t1();
    check_u2_t2();
    check_u2_t3();
    check_u2_t4();
    check_xfb_supersede();
    check_xfb_drop();
    check_xfb_consistency();
    check_u2_t7();
    check_u2_t8();
    check_u2_t9();
    check_u2_t10();
    check_u2_t11();
    check_u2_t13();
    check_u2_t14();
    check_u2_t15();
    for (int fast = 0; fast <= 1; fast++) {
        g_perf_copyable_fast = fast ? 5 : 0;
        for (g_perf_hold_walk = 0; g_perf_hold_walk <= 7; g_perf_hold_walk++) check_u2_t16();
    }
    g_perf_copyable_fast = 0;
    g_perf_hold_walk = 0;
    check_u2_t17();
    check_u2_t18();
    check_u2_t19();
    check_u3_t1();
    check_u3_t2();
    check_u3_t5();
    check_u3_t6();
    check_u3_t7();
    check_u3_t8();
    check_u3_t11();
    check_u3_t12();
    check_u5b_land_recycle();
    check_u5b_nonwhole_keeps_held();
    check_u5b_land_probe();
    check_u6_t6_1();
    check_u6_t6_2();
    check_u6_t6_3();
    check_u6_t6_4();
    check_u6_t6_5();
    check_u7_t7_1();
    check_u7_t7_2();
    check_u7_t7_3();
    check_u8_t8_1();
    check_u8_t8_2();
    check_u8_t8_3();
    check_u8_t8_4();
    check_u8_t8_5();
    check_u8_t8_6();
    check_u8_t8_7();
    check_u5b_t9_1();
    check_u5b_t9_2();
    check_u5b_t9_3();
    check_u5b_t9_4();
    check_u5b_t9_5();
    check_u5b_t9_6();
    check_u5fix_t10_1();
    check_u5fix_t10_2();
    check_three_frame_window();
    check_u7_t_j();
    check_u7_t_k();
    check_u7_t_l();
    printf("vulkan_compare: all checks passed\n");
    return 0;
}
'''


STUBS = r'''
/* the smallest stand-ins that vk_buf_copy_writable needs for T7-1 */
static void (*stage_output_hook)(void);
static int stage_output_fail;
static u8 stage_output_buf[4096];
static u8* vk_stage_output(u64 size, u64 align, VkBuffer* buf, u64* off, VmaAllocation* mem) {
    assert(size <= sizeof stage_output_buf);
    memset(stage_output_buf, 0, (size_t)size);
    *buf = 301;
    *off = 0x4000;
    *mem = (VmaAllocation)(uintptr_t)0x301;
    (void)align;
    if (stage_output_hook) stage_output_hook();
    return stage_output_fail ? NULL : stage_output_buf;
}
static u64 vk_stage_align(void) { return 64; }
static int vk_buf_copy(u64 gva, u64 len, VkBuffer* buf, u64* off) {
    (void)gva; (void)len; (void)buf; (void)off;
    return 0;
}
static int gfx_gpu_src(u64 gva, u64 len, VkBuffer* buf, u64* off, int writable, u64 align, int kind) {
    (void)gva; (void)len; (void)buf; (void)off; (void)writable; (void)align; (void)kind;
    return g_out && g_held_count ? 2 : 0;
}
static void composed_note(u64 gva, u64 len) { (void)gva; (void)len; }
static void gmem_need(u64 gva, u64 len) { (void)gva; (void)len; }
static int range_owned(u64 gva, u64 len) { (void)gva; (void)len; return 0; }
static GfxOut* gfx_out_new(u32 npages, u32 len) {
    GfxOut* o = calloc(1, (size_t)out_block(npages, len));
    if (!o) return NULL;
    o->pages = (u64*)(o + 1);
    o->vmap = o->pages + npages;
    o->npages = npages;
    o->org = (u8*)(o->vmap + npages);
    return o;
}
static void read_untracked(u64 gva, u8* dst, u64 len) {
    if (len) memcpy(dst, guest + gva, len);
}
static const u8* guest_bytes(u64 gva, u64 len) { return gmem_ptr(gva, len); }
static void out_map(GfxOut* o, u64 gva) {
    for (u32 i = 0; i < o->npages; i++) {
        const u64 cpu = gmmu_translate((gva & ~0xFFFull) + (u64)i * 0x1000);
        o->vmap[i] = o->pages[i] = cpu ? cpu >> 12 : ~0ull;
    }
}
static int writable_owned(GfxOut* o, u64 gva, u32 len, VkBuffer buf, u64 off) {
    (void)o; (void)gva; (void)len; (void)buf; (void)off;
    return 0;
}
static void wmark_set(const GfxOut* o) { (void)o; }
static void copy_note(u64 gva, u64 len) { (void)gva; (void)len; }
static void cap_note(u64 gva, u32 len) { (void)gva; (void)len; }
static void vk_perf_empty(int site, u64 bytes) { (void)site; (void)bytes; }
static void vk_perf_extra(int which) { (void)which; }
static void vk_perf_made(int producer) { (void)producer; }
static void vk_perf_writable(int path, const u64* ns, u64 bytes) { (void)path; (void)ns; (void)bytes; }
static void wr_step(u64* t, u64* st, int k) { (void)t; (void)st; (void)k; }
#define VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT 0x20u
#define VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT 0x40u
#define VK_ACCESS_2_MEMORY_READ_BIT 0x80u
#define VK_ACCESS_2_MEMORY_WRITE_BIT 0x100u
static VkCommandBuffer vk_cmd(void) { return 0; }
static void vk_render_end(void) {}
static void vk_perf_copy(int site) { (void)site; }
static void vk_perf_copy_bytes(u64 n) { (void)n; }
'''


def main():
    buffer = (SRC / "nx/gpu/vk/buffer.c").read_text()
    writeback = (SRC / "nx/gpu/vk/writeback.c").read_text()
    body = HEAD + "#define malloc test_malloc\n#define realloc test_realloc\n"
    body += between(buffer, "typedef struct GfxOut {", "} GfxOut;") + "} GfxOut;\n"
    body += "typedef struct { GfxOut* o; u8 need; } HeldPick;\n"
    body += "typedef struct { HeldPick* v; u32 n, cap, direct; u64 mark; u8 closure; HeldPick local[VK_HOLD_WALK_INLINE_CAP]; } HeldSet;\n"
    body += "typedef struct { u64 gva, len; const GuestSpan* cpu; int ncpu; } HeldStart;\n"
    body += "static GfxOut *g_prep, *g_prep_tail, *g_out, *g_out_tail, *g_held, *g_held_tail;\n"
    body += "static u64 g_held_count;\nstatic u64 g_held_landed_total;\n"
    body += between(buffer, "/* SNX_ARCEUS_XFB_HOLD: a capture copy passes over", "/* SNX_ARCEUS_PERF_TIMES (PERF-11)")
    body += function(buffer, "static u64 out_block(")
    body += between(buffer, "static GfxOut* g_rewrites;", "static GfxOut* gfx_out_new(")
    body += STUBS
    body += between(buffer, "/* SNX_ARCEUS_PERF_COMPARE=2 (PERF-28 3): the results not landed yet",
                    "/* e has landed")
    body += function(buffer, "void vk_buf_writable_abort(void) {")
    body += between(buffer, "static u64 g_out_write_work;", "void vk_buf_writable_commit(void) {")
    body += function(buffer, "void vk_buf_writable_commit(")
    body += between(buffer, "static ChgRun g_chg_first[64];", "/* whether e's w bytes")
    body += between(buffer, "typedef void (*SpanFn)", "/* the run of R's page")
    body += function(buffer, "static int page_cmp(const void* a, const void* b) {")
    body += function(writeback, "static int in_guest(")
    body += between(writeback, "typedef struct {\n    u64 addr;", "static void landing_put(")
    for sig in ("static void landing_put(", "static void landing_note(", "static int write_changed(",
                "void vk_write_changed(", "int vk_write_changed_found("):
        body += function(writeback, sig)
    body += between(buffer, "typedef struct {\n    const GfxOut* e;", "/* the changed bytes of e's")
    for sig in ("static void out_span_page(", "static void out_spans(", "static int pages_meet(",
                "static int word_changed("):
        body += function(buffer, sig)
    body += between(buffer, "/* SNX_ARCEUS_PERF_COMPARE=2 (PERF-28 1b): the result whose", "/* e's changed runs into")
    for sig in ("static u32 out_changed_runs(", "static void rebase_bytes(", "static void rebase_span(",
                "static void out_rebase(const GfxOut* e, GfxOut* o) {"):
        body += function(buffer, sig)
    body += between(buffer, "static GfxOut** g_wcand;", "/* the composed results recorded after e")
    body += function(buffer, "static u64* range_map(")
    body += between(buffer, "typedef struct {\n    u64 page[16];", "static void range_pages(")
    for sig in ("static void range_pages(", "static u64* range_pages_map(", "static int out_has_unmapped(",
                "static int held_has_unmapped(", "static int backing_overlap(", "static void any_span(",
                "static int out_meets_known_overlap(", "static int out_meets(const GfxOut* o,", "static int out_meets_range("):
        body += function(buffer, sig)
    for sig in ("static int held_meeting_q(",
                "static int held_meeting(u64 gva, u64 len, HeldSet* s) {",
                "static int held_any_meets(",
                "static int held_pages_hit(const GfxOut* o, const GuestSpan* cpu, int ncpu) {",
                "static int held_on_cpu(const GuestSpan* cpu, int ncpu, HeldSet* s) {",
                "static int held_start_seeds(const HeldStart* st, HeldSet* seeds) {",
                "static int held_closure(HeldSet* s, const HeldStart* st) {",
                "static int held_range_closure(HeldSet* s, u64 gva, u64 len) {",
                "static int held_blockers_closure(HeldSet* s, const GfxOut* target) {"):
        body += function(buffer, sig)
    body += between(buffer, "static GfxOut** g_scand;", "/* kind: the caller")
    for sig in ("static void out_rebase_later(", "static void cap_step(", "static void xl_step("):
        body += function(buffer, sig)
    # PERF-35's per-frame probe stays apart: the landing's behavior does not use it
    body += "static VmaAllocation g_inv_mem;\nstatic u64 g_inv_frame;\n"
    body += "static void land_count_frame(u64 frame) { (void)frame; }\nstatic void land_copy(void) {}\n"
    body += "static void frame_probe_begin(u64 frame) { (void)frame; }\n"
    body += "static void frame_probe_end(u64 frame) { (void)frame; }\n"
    for sig in ("static void out_unlink(", "static void held_remove(", "static void result_free(",
                "static void out_land_body(", "static void out_land_result(", "static void held_land_one(",
                "static void held_land_all(int reason, int xr) {", "static GfxOut* xfb_bucket_find(",
                "static GfxOut* xfb_supersede_find(", "static void xfb_supersede(u64 gva, u32 size, u64 frame_id) {",
                "void vk_buf_xfb_land_old(",
                "void vk_buf_land_times_present(",
                "void vk_buf_xfb_hold(", "static GfxOut* held_blocker(GfxOut* target) {",
                "static int held_land_closure_start(const HeldStart* st, int reason) {",
                "static int held_land_closure(u64 gva, u64 len, int reason) {",
                "int vk_buf_pending_landing(", "static void host_barrier_held(", "void vk_buf_host_barrier("):
        body += function(buffer, sig)
    body += function(buffer, "static int held_pending_q(")
    body += function(buffer, "static int held_pending(")
    body += function(buffer, "static int xfb_hold_reason(")
    body += function(buffer, "static void land_reason(")
    body += function(buffer, "void vk_buf_land_syncwait(")
    body += function(buffer, "void vk_buf_land_map(")
    body += function(buffer, "void vk_buf_land_map_cpu(")
    body += function(buffer, "u64 vk_buf_held_landed(void)")
    body += function(buffer, "static u64 draw_page_key(")
    body += function(buffer, "static u32 draw_page_index(")
    body += function(buffer, "static int out_copyable(")
    body += function(buffer, "static int held_atlas_pages(")
    body += function(buffer, "static void atlas_land_held(")
    body += function(buffer, "static void mem_need_reason(")
    body += function(buffer, "void vk_buf_before_write(")
    body += function(buffer, "int vk_buf_frame_land_one(")
    body += function(buffer, "void vk_buf_frame_done(")
    body += function(buffer, "static int seq_desc_cmp(")
    body += function(buffer, "static GfxOut** out_newest_first(")
    body += between(buffer, "typedef struct {\n    VkBufferCopy regions[64];", "static void read_untracked(")
    body += between(buffer, "typedef struct {\n    u64 a, b;\n} CoverRun;", "static int seq_desc_cmp(")
    body += between(buffer, "typedef struct {\n    CopyBatch* c;", "/* A draw or dispatch can read an earlier one's storage result")
    body += function(buffer, "static int out_any_meets(")
    body += function(buffer, "static void copyable_seed(")
    body += function(buffer, "static int buf_copy_writable_body(")
    body += function(buffer, "int vk_buf_copy_writable(")
    body += function(buffer, "int vk_buf_copy_capture(")
    body += "#undef malloc\n#undef realloc\n" + TESTS
    cc = sys.argv[1:] or ["cc", "-std=gnu11", "-O2"]
    with tempfile.TemporaryDirectory() as d:
        c = pathlib.Path(d) / "compare.c"
        c.write_text(body)
        exe = pathlib.Path(d) / "compare"
        subprocess.run([*cc, "-I", str(SRC), "-DSNX_LANDING_PORTABLE", "-Wall", "-Wno-unused-function", "-o",
                        str(exe), str(c),
                        str(SRC / "nx/gpu/vk/landing.c"), str(SRC / "nx/gpu/perf_times.c"), "-lpthread"], check=True)
        # A mark never cleared hangs a landing: fail after 120 s instead (reviewer N3), on Windows too.
        return subprocess.run([str(exe)], timeout=120).returncode


if __name__ == "__main__":
    sys.exit(main())
