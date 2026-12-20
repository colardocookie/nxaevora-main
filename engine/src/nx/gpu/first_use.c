/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* First-use measurement of new graphics and compute pipelines: the pure time split, lead, line formats and atomic
   line limit, the switch read once, the GPU thread's program set times and the always-on compute counters. It calls
   no Vulkan function. */
#include "nx/gpu/first_use.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void vk_compute_stats(uint64_t* pipes, uint64_t* ms); /* vk.h, declared here without its Vulkan headers */

int g_perf_pipes;
uint64_t g_cs_new, g_cs_ns;
static uint64_t g_gfx_set_ns, g_cs_set_ns; /* the GPU thread's */
static uint32_t g_first_use_lines;         /* atomic */

void first_use_init(void) {
    static int read;
    if (read) return;
    read = 1;
    const char* v = getenv("SNX_ARCEUS_PERF_PIPES");
    g_perf_pipes = v && !strcmp(v, "1");
}
void first_use_set_gfx(uint64_t set_ns) { g_gfx_set_ns = set_ns; }
void first_use_set_cs(uint64_t set_ns) { g_cs_set_ns = set_ns; }
uint64_t first_use_gfx_set_ns(void) { return g_gfx_set_ns; }
uint64_t first_use_cs_set_ns(void) { return g_cs_set_ns; }

int64_t first_use_lead_ms(uint64_t set_ns, uint64_t request_ns) {
    if (!set_ns || set_ns > request_ns) return -1;
    const uint64_t ms = (request_ns - set_ns) / FIRST_USE_NS_PER_MS;
    return ms > (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)ms;
}
FirstUseSpan first_use_span(uint64_t ns) {
    return (FirstUseSpan){ns / FIRST_USE_NS_PER_MS, (ns % FIRST_USE_NS_PER_MS) / FIRST_USE_NS_PER_FRAC};
}
int first_use_line_take(void) {
    const uint32_t n = __atomic_add_fetch(&g_first_use_lines, 1, __ATOMIC_RELAXED);
    if (n <= FIRST_USE_LINES_MAX) return FIRST_USE_LINE_OK;
    return n == FIRST_USE_LINES_MAX + 1 ? FIRST_USE_LINE_LIMIT : FIRST_USE_LINE_NONE;
}
static size_t format_done(char* out, size_t size, int n) {
    if (n < 0) {
        if (out && size) out[0] = 0;
        return 0;
    }
    return (size_t)n < size ? (size_t)n : size - 1;
}
size_t first_use_format_gfx(const FirstUseGfx* g, char* out, size_t size) {
    if (!out || !size) return 0;
    if (!g) {
        out[0] = 0;
        return 0;
    }
    const FirstUseSpan q = first_use_span(g->queue_ns), m = first_use_span(g->make_ns);
    const int n = snprintf(out, size,
        "first-use: gfx key=%016llx vs=%016llx fs=%016llx lead=%lld queue=%llu.%03llu make=%llu.%03llu hit=%d fast=%d",
        (unsigned long long)g->key, (unsigned long long)g->vs, (unsigned long long)g->fs, (long long)g->lead,
        (unsigned long long)q.ms, (unsigned long long)q.frac, (unsigned long long)m.ms,
        (unsigned long long)m.frac, g->hit, g->fast);
    return format_done(out, size, n);
}
size_t first_use_format_gfx_link(const FirstUseGfxLink* l, char* out, size_t size) {
    if (!out || !size) return 0;
    if (!l) {
        out[0] = 0;
        return 0;
    }
    const FirstUseSpan vi = first_use_span(l->vi_ns), o = first_use_span(l->out_ns),
                       lk = first_use_span(l->link_ns);
    const int n = snprintf(out, size,
        "first-use: gfx-link key=%016llx vs=%016llx fs=%016llx vi_ms=%llu.%03llu out_ms=%llu.%03llu link_ms=%llu.%03llu",
        (unsigned long long)l->key, (unsigned long long)l->vs, (unsigned long long)l->fs, (unsigned long long)vi.ms,
        (unsigned long long)vi.frac, (unsigned long long)o.ms, (unsigned long long)o.frac, (unsigned long long)lk.ms,
        (unsigned long long)lk.frac);
    return format_done(out, size, n);
}
size_t first_use_format_cs(const FirstUseCs* c, char* out, size_t size) {
    if (!out || !size) return 0;
    if (!c) {
        out[0] = 0;
        return 0;
    }
    const FirstUseSpan t = first_use_span(c->translate_ns), m = first_use_span(c->module_ns),
                       mk = first_use_span(c->make_ns), w = first_use_span(c->wait_ns);
    const int n = snprintf(out, size,
        "first-use: cs code=%016llx block=%ux%ux%u shared=%u lead=%lld translate=%llu.%03llu module=%llu.%03llu "
        "make=%llu.%03llu masks=%08x/%08x/%08x from=%s wait=%llu.%03llu",
        (unsigned long long)c->code, (unsigned)c->lx, (unsigned)c->ly, (unsigned)c->lz, (unsigned)c->shared,
        (long long)c->lead, (unsigned long long)t.ms, (unsigned long long)t.frac, (unsigned long long)m.ms,
        (unsigned long long)m.frac, (unsigned long long)mk.ms, (unsigned long long)mk.frac, (unsigned)c->masks[0],
        (unsigned)c->masks[1], (unsigned)c->masks[2], c->from_worker ? "worker" : "gpu", (unsigned long long)w.ms,
        (unsigned long long)w.frac);
    return format_done(out, size, n);
}
size_t first_use_format_cs_job(const FirstUseCsJob* j, char* out, size_t size) {
    if (!out || !size) return 0;
    if (!j) {
        out[0] = 0;
        return 0;
    }
    const FirstUseSpan q = first_use_span(j->queue_ns), m = first_use_span(j->make_ns);
    const int n = snprintf(out, size, "first-use: cs-job content=%016llx ok=%d queue=%llu.%03llu make=%llu.%03llu",
                           (unsigned long long)j->content, j->ok, (unsigned long long)q.ms,
                           (unsigned long long)q.frac, (unsigned long long)m.ms, (unsigned long long)m.frac);
    return format_done(out, size, n);
}
size_t first_use_format_limit(char* out, size_t size) {
    if (!out || !size) return 0;
    const int n = snprintf(out, size, "first-use: limit reached (%u lines)", (unsigned)FIRST_USE_LINES_MAX);
    return format_done(out, size, n);
}
void vk_compute_stats(uint64_t* pipes, uint64_t* ms) {
    if (pipes) *pipes = g_cs_new;
    if (ms) *ms = g_cs_ns / FIRST_USE_NS_PER_MS;
}
