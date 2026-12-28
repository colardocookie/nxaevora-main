/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* REPLAY_FAST bit 2: a native draw macro's instances after its
   second, at once (mme_hle.c draw_instances, engines.c r3d_instances_more), and the bench check of that */
#ifndef SNX_MACRO_INSTANCES_H
#define SNX_MACRO_INSTANCES_H
#include "nx/gpu/gpu.h"
#include <stdint.h>
#include <stdio.h>

extern int g_macro_instances; /* 1 the key, 2 its check: today's turns, compared with what the key leaves (engines.c) */

/* a window's counts: native draw macros of three instances or more, those the key did at once and the instances
   it skipped, those it left to today's turns. The check's comparisons, registers and shadow words that differ from
   what the key leaves, and the other state that differs (instance count, held draw, dirty groups) */
enum { MI_DRAWS, MI_DONE, MI_SKIPPED, MI_REFUSED, MI_CHECKED, MI_REGS, MI_SHADOW, MI_STATE, MI_N };
typedef struct {
    uint64_t n[MI_N];
} MiCounts;
extern MiCounts g_mi; /* the GPU thread's */

static inline size_t mi_line(MiCounts* c, uint32_t frames, char* out, size_t size) {
    uint64_t n[MI_N];
    for (int k = 0; k < MI_N; k++) n[k] = c->n[k], c->n[k] = 0;
    const double f = frames ? frames : 1;
    const int w = snprintf(out, size,
                           "perf-mi: frames=%u (a frame: native draw macros of three instances or more, done at once, "
                           "instances skipped, left to the turns; checked, registers and shadow words differing, other "
                           "state differing) draws=%.1f done=%.1f skipped=%.1f refused=%.1f checked=%.1f regs=%.2f "
                           "shadow=%.2f state=%.2f (window: %llu regs, %llu shadow, %llu state)",
                           frames ? frames : 1, n[MI_DRAWS] / f, n[MI_DONE] / f, n[MI_SKIPPED] / f, n[MI_REFUSED] / f,
                           n[MI_CHECKED] / f, n[MI_REGS] / f, n[MI_SHADOW] / f, n[MI_STATE] / f,
                           (unsigned long long)n[MI_REGS], (unsigned long long)n[MI_SHADOW],
                           (unsigned long long)n[MI_STATE]);
    return w < 0 ? 0 : (size_t)w < size ? (size_t)w : size ? size - 1 : 0;
}
void r3d_mi_check_begin(GpuChannel* ch);
void r3d_mi_check_end(GpuChannel* ch, u32 k);
int r3d_instances_more(GpuChannel* ch, u32 k);
#endif
