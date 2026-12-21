/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
/* The standalone Maxwell tests supply their own gmmu_run and gmmu_aliases. Walk one page at a time so
   excluding the source address is exact even when a fixture reports multiple pages per callback. */
#include "nx/gpu/maxwell/alias_skip.h"
typedef struct {
    u64 source;
    void (*fn)(void*, u64, u64);
    void* ctx;
} OtherAlias;
static unsigned other_calls, other_batches;
static void other_note(void* ctx, u64 gva, u64 n) {
    OtherAlias* a = ctx;
    if (gva != a->source) a->fn(a->ctx, gva, n);
}
void gmmu_other_aliases(u64 gva, u64 size, void (*fn)(void*, u64, u64), void* ctx) {
    other_calls++;
    if (!gpu_alias_skip_range_ok(gva, size)) return;
    while (size) {
        u64 cpu, step = 4096 - (gva & 4095);
        if (step > size) step = size;
        u64 n = gmmu_run(gva, step, &cpu);
        OtherAlias a = {gva, fn, ctx};
        if (n) gmmu_aliases(cpu, n, other_note, &a);
        gva += step;
        size -= step;
    }
}
void gmmu_other_aliases_batch(const u64* gva, const u64* size, u32 count, void (*fn)(void*, u64, u64), void* ctx) {
    other_batches++;
    for (u32 i = 0; i < count; i++) gmmu_other_aliases(gva[i], size[i], fn, ctx);
}
