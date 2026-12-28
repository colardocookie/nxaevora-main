/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* SetRenderEnable (3D 0x554-0x556) and its override (0x651) gate draws and clears: the 3D engine's methods run
   against a renderer that counts what reaches it, with a few words of GPU memory the conditions read. */
#include "nx/gpu/gpu.h"
#include "nx/gpu/maxwell/engines_int.h"
#include "nx/gpu/renderer.h"
#include "nx/hle/services/nvdrv.h"
#include "nx/memory/mem.h"
#include "nx/runtime/clock.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------ what engines.c and maxwell3d.c reach outside themselves */
u8* g_mem;
u64 g_draws;
int g_renderer_up = 1;
static int draws, clears;
static void count_clear(GpuChannel* ch, u32 v) {
    (void)ch;
    (void)v;
    clears++;
}
static void count_draw(GpuChannel* ch, int indexed, u32 topology, u32 first, u32 count, u32 base_vertex,
                       u32 base_instance, u32 instances) {
    (void)ch, (void)indexed, (void)topology, (void)first, (void)count, (void)base_vertex, (void)base_instance;
    (void)instances;
    draws++;
}
static const Renderer counting = {.name = "counting", .clear = count_clear, .draw = count_draw};
const Renderer* g_renderer = &counting;

#define VA 0x100000ull
static u8 vram[4096 + 64];
int gmem_read(u64 gva, void* dst, u64 size) {
    if (gva < VA || gva - VA + size > sizeof vram) {
        memset(dst, 0, size);
        return -1;
    }
    memcpy(dst, vram + (gva - VA), size);
    return 0;
}
static unsigned before_writes;
void gmem_before_write(u64 gva, u64 size) { (void)gva, (void)size, before_writes++; }
void gmem_write_raw(u64 gva, const void* src, u64 size) {
    if (gva >= VA && gva - VA + size <= sizeof vram) memcpy(vram + (gva - VA), src, size);
}
int gmem_write(u64 gva, const void* src, u64 size) {
    if (gva < VA || gva - VA + size > sizeof vram) return -1;
    gmem_before_write(gva, size);
    gmem_write_raw(gva, src, size);
    gpu_mem_written(gva, size);
    return 0;
}
int gmem_write_raw_if_changed(u64 gva, const void* src, u64 size, int* changed) {
    gmem_before_write(gva, size);
    *changed = 0;
    if (gva < VA || gva - VA + size > sizeof vram) return -1;
    if (memcmp(vram + (gva - VA), src, size)) {
        gmem_write_raw(gva, src, size);
        *changed = 1;
    }
    return 0;
}
int gmem_write_by(u64 gva, const void* src, u64 size, GpuWriter who) {
    return (void)who, gmem_write(gva, src, size);
}
int g_xfb_order_on;
void xfb_order_write(u64 gva, u64 len, u8 src) { (void)gva, (void)len, (void)src; }
u32 gmem_r32(u64 gva) {
    u8 b[4] = {0};
    gmem_read(gva, b, 4);
    return snx_ld_le32(b);
}
void gmem_w32(u64 gva, u32 v) {
    u8 b[4];
    snx_st_le32(b, v);
    gmem_write(gva, b, 4);
}
u64 gmmu_translate(u64 gva) { return gva; }
/* maxwell3d.c's runs of contiguous pages, from the translation above */
u64 gmmu_run(u64 gva, u64 max, u64* cpu) {
    u64 n, first = gmmu_translate(gva);
    if (!max || !first) return 0;
    *cpu = first;
    n = 0x1000 - (gva & 0xFFF);
    while (n < max && gmmu_translate(gva + n) == first + n) n += 0x1000;
    return n < max ? n : max;
}
/* nvdrv.c's index of mappings by guest address, for the translation above */
void gmmu_aliases(u64 cpu, u64 size, void (*fn)(void* ctx, u64 gva, u64 n), void* ctx) {
    fn(ctx, cpu, size);
    if (cpu >= VA && cpu < VA + sizeof vram) fn(ctx, cpu + 0x4000, size);
}
#include "support/other_aliases.h"
u32 gpu_color_bpp(u32 format) {
    (void)format;
    return 4;
}
u64 bl_offset(u32 x_bytes, u32 y, u32 z, u32 width_bytes, u32 height, u32 bh_log2, u32 bd_log2) {
    (void)x_bytes, (void)y, (void)z, (void)width_bytes, (void)height, (void)bh_log2, (void)bd_log2;
    return 0;
}
void gpu_signal_point(void) {}
void gpu_release_write(u64 gva, const void* data, u32 len) { gmem_write(gva, data, len); }
u64 guest_ns(void) { return 0; }
static struct { /* the last wait the 3D engine asked for */
    u32 kind, val;
    u64 addr;
    int geq, n;
} parked;
void gpu_park(GpuChannel* ch, u32 kind, u64 addr, u32 val, int geq) {
    (void)ch;
    parked.kind = kind, parked.addr = addr, parked.val = val, parked.geq = geq;
    parked.n++;
}
void pm_lock(PMutex* m) { (void)m; }
void pm_unlock(PMutex* m) { (void)m; }
void i2m_launch(GpuChannel* ch, u32* regs, int base) { (void)ch, (void)regs, (void)base; }
void i2m_data(GpuChannel* ch, u32 v) { (void)ch, (void)v; }
void mme_run(GpuChannel* ch, u32 idx, u32 np) { (void)ch, (void)idx, (void)np; }
void mme_upload_ptr(GpuChannel* ch, u32 v) { (void)ch, (void)v; }
void mme_upload(GpuChannel* ch, u32 v) { (void)ch, (void)v; }
void mme_bind(GpuChannel* ch, u32 v) { (void)ch, (void)v; }
void logf_(int lvl, const char* fmt, ...) { (void)lvl, (void)fmt; }

/* ------------------------------------------------ the cases */
static GpuChannel ch;
static int failures;

static void put64(u32 off, u64 v) { snx_st_le64(vram + off, v); }
static void render_enable(u64 addr, u32 mode) {
    maxwell3d_method(&ch, 0x554, (u32)(addr >> 32), 0);
    maxwell3d_method(&ch, 0x555, (u32)addr, 0);
    maxwell3d_method(&ch, 0x556, mode, 1);
}
/* a report semaphore at addr (3D 0x6C0-0x6C3): a counter report of counter sel, or a release of seq, 16 bytes */
static void report(u64 addr, u32 sel) {
    maxwell3d_method(&ch, 0x6C0, (u32)(addr >> 32), 0);
    maxwell3d_method(&ch, 0x6C1, (u32)addr, 0);
    maxwell3d_method(&ch, 0x6C3, 2u | sel << 23, 1);
}
static int reads, unread;
static u64 generation;
static u64 gen(void) { return generation; }
static int read_report(u64 a, void* dst, u32 n) {
    reads++;
    return !unread && !gmem_read(a, dst, n);
}
static int read_word(u64 a, u32* w) {
    u8 b[4];
    if (!read_report(a, b, 4)) return 0;
    *w = snx_ld_le32(b);
    return 1;
}
static void capture_reports(void) {
    static const Renderer reports = {.report_word = read_word, .report_read = read_report, .report_gen = gen};
    g_renderer = &reports;
    const u64 a = VA + 512;
    const u32 count = 26, short_count = count | (1u << 5); /* short_query at bit 28 */
    for (int i = 0; i < 4; i++) gmem_w32(a + 4 * i, 1000);
    before_writes = 0;
    report(a, short_count);
    assert(before_writes == 1 && !reads);
    g_gpu_capture_counts = 1;
    report(a, short_count);
    report(a + 4, short_count);
    assert(before_writes == 1 && reads == 2);
    g_gpu_capture_counts = 2;
    for (int i = 0; i < 4; i++) report(a + 4 * i, short_count);
    assert(before_writes == 1 && reads == 3);
    generation++;
    report(a, short_count);
    assert(reads == 4 && before_writes == 1);
    maxwell3d_method(&ch, 0x1D1, 0, 1);
    unread = 1;
    report(a, short_count);
    unread = 0;
    assert(reads == 5 && before_writes == 2);
    generation++;
    snx_st_le32(vram + 512, 7);
    report(a, short_count);
    assert(reads == 6 && before_writes == 3 && gmem_r32(a) == 1000);
    generation++; /* the changed count was queued, so a new read would now find 1000 */
    report(a, count); /* long report includes a timestamp */
    report(a, 0x15 | (1u << 5)); /* unrelated short count */
    report(a, 1u << 5); /* payload */
    assert(reads == 6 && before_writes == 6);
    g_renderer = &counting;
    report(a, short_count); /* no report callbacks */
    assert(before_writes == 7);
    g_gpu_capture_counts = 0;
}
static void release(u64 addr, u32 seq) {
    maxwell3d_method(&ch, 0x6C0, (u32)(addr >> 32), 0);
    maxwell3d_method(&ch, 0x6C1, (u32)addr, 0);
    maxwell3d_method(&ch, 0x6C2, seq, 0);
    maxwell3d_method(&ch, 0x6C3, 0, 1);
}
/* a draw and a full clear: 1 when both reach the renderer, 0 when neither does, -1 for one of them */
static int drawn(void) {
    int d = draws, c = clears;
    r3d_draw(&ch, 0, 4, 0, 3, 0, 0, 1);
    maxwell3d_method(&ch, 0x674, 0x3D, 1);
    d = draws - d;
    c = clears - c;
    return d == 1 && c == 1 ? 1 : d == 0 && c == 0 ? 0 : -1;
}
static void expect(int want, const char* what) {
    int got = drawn();
    if (got != want) {
        fprintf(stderr, "FAIL: %s: %s\n", what,
                got < 0 ? "the draw and the clear disagree"
                : got   ? "drawn"
                        : "skipped");
        failures++;
    }
}

static void constant_word(u32 off, u32 value) {
    ch.cb_addr = VA + off;
    ch.cb_words[0] = value;
    ch.cb_n = 1;
    r3d_const_flush(&ch);
    assert(!ch.cb_n && gmem_r32(VA + off) == value);
}

static void check_constants(void) {
    for (u32 mode = 0; mode <= 5; mode++) {
        g_perf_const_fast = mode;
        memset(vram, 0, sizeof vram);
        before_writes = 0;
        u64 start = gpu_mem_generation();
        constant_word(0, 3);
        constant_word(8, 7);
        assert(gpu_mem_generation() == start + 2);
        r3d_pending_flush(); /* make writes visible even if there is no held draw */
        assert(gpu_mem_generation() == start + 2);
        assert(gpu_mem_dirty_since(start, VA, 4));
        assert(gpu_mem_dirty_since(start, VA + 0x4000, 4));
        assert(!gpu_mem_dirty_since(start, VA + 0x2000, 4));
        start = gpu_mem_generation();
        constant_word(0, 3);
        assert(gpu_mem_generation() == start + !(mode & 1));
        assert(before_writes == 3);
    }
    g_perf_const_fast = 0;
    memset(vram, 0, sizeof vram);
}

/* Each dynamic group survives the actual method dispatch, including the window origin action.
   Rewriting the same word does not mark the group a second time. */
static void dynamic_groups(void) {
    static const struct { u32 first, last, group; } ranges[] = {
        {0x280, 0x33F, R3D_VPSC}, {0x35F, 0x35F, R3D_VPSC}, {0x380, 0x3BF, R3D_VPSC},
        {0x3FE, 0x3FE, R3D_VPSC}, {0x4EB, 0x4EB, R3D_VPSC}, {0x597, 0x597, R3D_VPSC},
        {0x649, 0x649, R3D_VPSC}, {0x64B, 0x64B, R3D_VPSC},
        {0x370, 0x372, R3D_RAST}, {0x4C7, 0x4CA, R3D_RAST}, {0x4EC, 0x4ED, R3D_RAST},
        {0x55B, 0x55C, R3D_RAST}, {0x56F, 0x56F, R3D_RAST}, {0x61F, 0x61F, R3D_RAST},
        {0x3D5, 0x3D7, R3D_STENCIL}, {0x4E0, 0x4E7, R3D_STENCIL}, {0x565, 0x569, R3D_STENCIL},
    };
    for (unsigned i = 0; i < sizeof ranges / sizeof *ranges; i++) {
        for (u32 m = ranges[i].first; m <= ranges[i].last; m++) {
            ch.r3d_dirty = 0;
            maxwell3d_method(&ch, m, 1, 1);
            if (ch.r3d_dirty != ranges[i].group || ch.r3d[m] != 1) {
                fprintf(stderr, "method %x set dirty mask %x, expected %x\n", m, ch.r3d_dirty, ranges[i].group);
                failures++;
            }
            ch.r3d_dirty = 0;
            maxwell3d_method(&ch, m, 1, 1);
            if (ch.r3d_dirty) failures++;
        }
    }
    memset(&ch, 0, sizeof ch);
}

static void target_groups(void) {
    static const struct { u32 first, last, group; } ranges[] = {
        {0x200, 0x27F, R3D_TARGETS}, {0x487, 0x487, R3D_TARGETS | R3D_RTFORMAT},
        {0x3F8, 0x3FC, R3D_TARGETS}, {0x48A, 0x48C, R3D_TARGETS}, {0x54E, 0x54E, R3D_TARGETS},
    };
    for (unsigned i = 0; i < sizeof ranges / sizeof *ranges; i++) {
        for (u32 m = ranges[i].first; m <= ranges[i].last; m++) {
            ch.r3d_dirty = 0;
            maxwell3d_method(&ch, m, 1, 1);
            u32 expected = ranges[i].group;
            if (m < 0x280 && (m & 15) == 4) expected |= R3D_RTFORMAT;
            if (ch.r3d_dirty != expected || ch.r3d[m] != 1) {
                fprintf(stderr, "method %x set dirty mask %x, expected %x\n", m, ch.r3d_dirty, expected);
                failures++;
            }
            ch.r3d_dirty = 0;
            maxwell3d_method(&ch, m, 1, 1);
            if (ch.r3d_dirty) failures++;
        }
    }
    memset(&ch, 0, sizeof ch);
}

int main(void) {
    capture_reports();
    dynamic_groups();
    target_groups();
    check_constants();
    expect(1, "a fresh channel draws");
    render_enable(0, 0);
    expect(0, "FALSE skips");
    render_enable(0, 1);
    expect(1, "TRUE draws");

    /* IF_EQUAL / IF_NOT_EQUAL: the 64 bit words at the address and 16 bytes past it */
    put64(0, 9600), put64(16, 9600);
    render_enable(VA, 3);
    expect(1, "IF_EQUAL draws over equal values");
    render_enable(VA, 4);
    expect(0, "IF_NOT_EQUAL skips equal values");
    put64(16, 9601);
    render_enable(VA, 3);
    expect(0, "IF_EQUAL skips values that differ in the low word");
    render_enable(VA, 4);
    expect(1, "IF_NOT_EQUAL draws over values that differ in the low word");
    put64(16, 9600 | 1ull << 32);
    render_enable(VA, 3);
    expect(0, "IF_EQUAL skips values that differ only in the high word");
    render_enable(VA, 4);
    expect(1, "IF_NOT_EQUAL draws over values that differ only in the high word");
    put64(8, 1234), put64(24, 5678);
    put64(16, 9600);
    render_enable(VA, 3);
    expect(1, "IF_EQUAL ignores the timestamps");

    /* decided when the mode is written: the memory changing afterwards doesn't move it */
    put64(16, 1);
    expect(1, "the decision stays until the mode is written again");
    render_enable(VA, 3);
    expect(0, "rewriting the mode reads the memory again");

    /* CONDITIONAL, as Eden reads it: both words at the address nonzero */
    put64(0, 1ull | 1ull << 32);
    render_enable(VA, 2);
    expect(1, "CONDITIONAL draws when both words are set");
    put64(0, 1);
    render_enable(VA, 2);
    expect(0, "CONDITIONAL skips when one word is 0");

    /* counter reports: the counts are made up (samples passed is a constant), so a condition over them draws, as
       before conditions were read, whatever it compares; a release over the same address is a real value again */
    report(VA, 0x15);
    report(VA + 16, 0x15);
    render_enable(VA, 4);
    expect(1, "IF_NOT_EQUAL over two made-up samples-passed counts draws");
    render_enable(VA, 3);
    expect(1, "IF_EQUAL over two made-up counts draws");
    release(VA, 7);
    release(VA + 16, 8);
    render_enable(VA, 3);
    expect(0, "IF_EQUAL over two released values that differ skips");
    report(VA, 0);
    report(VA + 16, 0);
    render_enable(VA, 4);
    expect(0, "the ZERO counter is a real 0: IF_NOT_EQUAL over two of them skips");

    /* the override wins either way, and 0 hands it back to the render enable */
    render_enable(0, 0);
    maxwell3d_method(&ch, 0x651, 1, 1);
    expect(1, "override ALWAYS draws over FALSE");
    render_enable(0, 1);
    maxwell3d_method(&ch, 0x651, 2, 1);
    expect(0, "override NEVER skips over TRUE");
    maxwell3d_method(&ch, 0x651, 0, 1);
    expect(1, "override USE goes back to TRUE");

    /* a report semaphore acquire (operation 1) is a wait of the stream: the address, the value, and COMPARISON
       (bit 16) GE or EQ */
    maxwell3d_method(&ch, 0x6C0, 0x12, 0);
    maxwell3d_method(&ch, 0x6C1, 0x345600, 0);
    maxwell3d_method(&ch, 0x6C2, 77, 0);
    maxwell3d_method(&ch, 0x6C3, 1u | 1u << 16, 1);
    if (parked.n != 1 || parked.kind != GPU_PARK_REPORT || parked.addr != 0x1200345600ull || parked.val != 77 ||
        !parked.geq) {
        fprintf(stderr, "FAIL: a report semaphore acquire (GE) asks the stream to wait for its address and value\n");
        failures++;
    }
    maxwell3d_method(&ch, 0x6C3, 1, 1);
    if (parked.n != 2 || parked.geq) {
        fprintf(stderr, "FAIL: a report semaphore acquire (EQ) asks for an equal value\n");
        failures++;
    }

    g_draws = 9;
    maxwell3d_method(&ch, 0x54C, 1, 1); /* samples-passed counter reset */
    report(VA, 0x15);
    u64 samples = 1;
    samples = snx_ld_le64(vram); /* a report's count, little-endian in memory */
    if (samples != 0) {
        fprintf(stderr, "FAIL: counter report after reset is %llu, expected zero\n", (unsigned long long)samples);
        failures++;
    }
    g_draws = 10;
    report(VA, 0x15);
    samples = snx_ld_le64(vram); /* a report's count, little-endian in memory */
    if (!samples) {
        fprintf(stderr, "FAIL: counter report stayed zero after another draw\n");
        failures++;
    }
    static const struct {
        u32 reset, report;
    } reset_pairs[] = {
        {0x01, 0x15}, {0x02, 0x0A}, {0x10, 0x0B}, {0x12, 0x01}, {0x13, 0x03}, {0x13, 0x12}, {0x15, 0x05}, {0x16, 0x1B},
        {0x17, 0x1D}, {0x18, 0x1F}, {0x1A, 0x07}, {0x1B, 0x09}, {0x1C, 0x0F}, {0x1D, 0x11}, {0x1E, 0x13}, {0x1F, 0x12},
    };
    for (u32 i = 0; i < sizeof reset_pairs / sizeof reset_pairs[0]; i++) {
        g_draws = 12;
        maxwell3d_method(&ch, 0x54C, reset_pairs[i].reset, 1);
        report(VA, reset_pairs[i].report);
        samples = snx_ld_le64(vram);
        if (samples) {
            fprintf(stderr, "FAIL: reset selector %x for report %x\n", reset_pairs[i].reset, reset_pairs[i].report);
            failures++;
        }
    }

    if (failures) return 1;
    puts("SetRenderEnable: FALSE, TRUE, CONDITIONAL, IF_EQUAL, IF_NOT_EQUAL and the override gate draws and clears; a "
         "report semaphore acquire waits");
    return 0;
}
