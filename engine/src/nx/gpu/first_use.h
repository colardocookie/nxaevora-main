/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* First-use measurement of new graphics and compute pipelines (first_use.c): the pure time split and line formats,
   the atomic line limit, the switch read once and the two program set times of the GPU thread. */
#ifndef SNX_GPU_FIRST_USE_H
#define SNX_GPU_FIRST_USE_H
#include <stddef.h>
#include <stdint.h>

#define FIRST_USE_LINES_MAX  4096u /* lines in a run; one more line tells that the limit was reached */
#define FIRST_USE_LINE_MAX   320u  /* bytes of one line with its terminator */
#define FIRST_USE_NS_PER_MS  1000000ull
#define FIRST_USE_NS_PER_FRAC 1000ull

typedef struct {
    uint64_t ms, frac; /* ms and thousandths of a ms, cut down */
} FirstUseSpan;

typedef struct {
    uint64_t key, vs, fs; /* the pipeline key and the vertex and fragment shader hashes, 0 when unknown */
    int64_t lead;         /* whole ms from the program set to the first request, -1 when not known */
    uint64_t queue_ns;    /* first request to the start of the make */
    uint64_t make_ns;     /* start of the make to its end */
    int hit;              /* the pipeline cache had the pipeline */
    int fast;             /* the entry had a fast link */
} FirstUseGfx;

typedef struct {
    uint64_t key, vs, fs; /* the pipeline key and the shader hashes */
    uint64_t vi_ns, out_ns; /* the vertex input and fragment output library makes, 0 when they were there */
    uint64_t link_ns;       /* the link call */
} FirstUseGfxLink;

typedef struct {
    uint64_t code; /* the code hash of the compute program */
    uint32_t lx, ly, lz, shared;
    int64_t lead; /* whole ms from the program set to the first request, -1 when not known */
    uint64_t translate_ns, module_ns, make_ns;
    uint64_t wait_ns; /* the GPU thread's wait for the job */
    uint32_t masks[3]; /* tex_int, tex_sint, image_sint of the dispatch */
    int from_worker; /* made on a pipeline worker: 1, on the GPU thread: 0 */
} FirstUseCs;

typedef struct {
    uint64_t content;  /* the content hash of the compute program */
    int ok;            /* the pipeline was made */
    uint64_t queue_ns; /* the request to the take */
    uint64_t make_ns;  /* the take to the end */
} FirstUseCsJob;

enum { FIRST_USE_LINE_NONE = 0, FIRST_USE_LINE_OK = 1, FIRST_USE_LINE_LIMIT = 2 };

extern int g_perf_pipes;           /* SNX_ARCEUS_PERF_PIPES=1, read once at the start */
extern uint64_t g_cs_new, g_cs_ns; /* compute pipelines made on the GPU thread, and their full cs_pipe time in ns */

void first_use_init(void);
void first_use_set_gfx(uint64_t set_ns); /* the GPU thread's current graphics program; 0 when not known */
void first_use_set_cs(uint64_t set_ns);  /* the GPU thread's current compute program; 0 when not known */
uint64_t first_use_gfx_set_ns(void);
uint64_t first_use_cs_set_ns(void);
int64_t first_use_lead_ms(uint64_t set_ns, uint64_t request_ns);
FirstUseSpan first_use_span(uint64_t ns);
size_t first_use_format_gfx(const FirstUseGfx* g, char* out, size_t size);
size_t first_use_format_gfx_link(const FirstUseGfxLink* l, char* out, size_t size);
size_t first_use_format_cs(const FirstUseCs* c, char* out, size_t size);
size_t first_use_format_cs_job(const FirstUseCsJob* j, char* out, size_t size);
size_t first_use_format_limit(char* out, size_t size);
int first_use_line_take(void); /* FIRST_USE_LINE_OK, once FIRST_USE_LINE_LIMIT, then FIRST_USE_LINE_NONE */
#endif
