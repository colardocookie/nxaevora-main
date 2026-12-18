/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* SNX_ARCEUS_PERF_READ: marks guest pages of held results with PAGE_GUARD and counts the CPU accesses to their
   bytes. The table logic is pure C; the page guard and the handler are the Windows backend. */
#ifndef SNX_GPU_VK_READWATCH_H
#define SNX_GPU_VK_READWATCH_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define READWATCH_SPANS 8u                  /* the spans of one watch; more is lost */
#define READWATCH_STEPS_PER_PAGE 16u        /* the shared steps of one page between two holds */
#define READWATCH_WATCHES 8192u             /* the watch table holds this many open watches */
#define READWATCH_PAGES 16384u              /* the page records: open addressed, no tombstone */
#define READWATCH_PAGE_WATCHES 64u          /* the watches one page record holds */
#define READWATCH_SITES 64u                 /* the site table entries of a window */
#define READWATCH_RT_SITES 32u              /* the runtime site entries of a window; they do not push out guest sites */
#define READWATCH_OS_SITES 64u              /* the host access site entries of a window */
#define READWATCH_BLIND_SITES 64u           /* the blind site entries of a window */
#define READWATCH_STEP_PAGES 16u            /* the pending re-guards of one thread */
#define READWATCH_UNWIND_FRAMES 8u          /* the frames the Windows runtime fault unwind checks */
#define READWATCH_HOST_SPANS 32u            /* the active host calls bracketed by their guest byte ranges */
#define READWATCH_WINDOW_NS 10000000000ull  /* the host time between two perf-read lines: 10 s */
#define READWATCH_PAGE_SIZE 4096u
#define READWATCH_LINE_SIZE 1024u
#define READWATCH_SITE_LINE_SIZE 512u

/* a guest CPU byte range, not rounded to pages */
typedef struct ReadWatchSpan {
    uint64_t addr, size;
} ReadWatchSpan;

extern int g_readwatch_on; /* the probe level: 0 off, 1 or 2 with SNX_ARCEUS_PERF_READ on Windows */

int readwatch_next_span(const uint64_t* vmap, unsigned npages, uint64_t addr, uint64_t size, uint64_t* pos,
                        ReadWatchSpan* out);

typedef enum ReadWatchFault {
    RW_FAULT_NOT_OURS = 0,
    RW_FAULT_DONE,
    RW_FAULT_STEP
} ReadWatchFault;

enum {
    READWATCH_BLIND_HOST = 0,
    READWATCH_BLIND_STEP,
    READWATCH_BLIND_POOL,
    READWATCH_BLIND_RT,
    READWATCH_BLIND_CAUSES
};

enum { READWATCH_HELD = 0, READWATCH_STALE = 1 };

void readwatch_hold(const ReadWatchSpan* s, unsigned n);
void readwatch_stale(const ReadWatchSpan* s, unsigned n);
void readwatch_written(uint64_t addr, uint64_t size);
void readwatch_unmap(const ReadWatchSpan* s, unsigned n); /* n == 0: all */
int readwatch_host_begin(uint64_t addr, uint64_t size, int is_write, const char* site);
void readwatch_host_end(int token);
void readwatch_unmapped(unsigned pages);
void readwatch_copy_begin(uint64_t addr, uint64_t size, int is_write, const char* site);
void readwatch_runtime_begin(uint64_t addr, uint64_t size);
void readwatch_runtime_end(uint64_t addr, uint64_t size);
void readwatch_present(void);
void readwatch_exit(void);
void readwatch_start(int on);
#if defined(SNX_READWATCH_TEST_WIN32)
unsigned readwatch_test_veh_adds(void); /* the count of handler registrations */
#endif
ReadWatchFault readwatch_fault(uint64_t addr, int is_write, int runtime, uint64_t rip);
int readwatch_step(void);

/* the backend: one 4 KiB guest page by its page number (guest CPU address >> 12); arm returns 0 on failure */
int readwatch_arm_page(uint64_t page);
void readwatch_disarm_page(uint64_t page);

typedef struct ReadWatchCounts {
    uint64_t watches_held, watches_stale; /* open watches now */
    uint64_t pages, armed, asked;         /* page records now; pages of all holds in the window */
    uint64_t r_held, r_stale, w_held, w_stale;
    uint64_t rt, shared, blind, blind_rt;
    uint64_t blind_host, blind_step, blind_pool;
    uint64_t os_r, os_w;
    uint64_t stray, unmapped, lost, arm_failed, sites_lost, blind_sites_lost;
    uint64_t sites; /* occupied site table entries now */
} ReadWatchCounts;

typedef struct ReadWatchSiteInfo {
    uint64_t rip, first_addr, count;
    int is_write, runtime, state;
} ReadWatchSiteInfo;

typedef struct ReadWatchBlindSite {
    uint64_t rip, first_addr, count;
    int cause, is_write;
    const char* site;
} ReadWatchBlindSite;

void readwatch_counts(ReadWatchCounts* out);
unsigned readwatch_sites(ReadWatchSiteInfo* out, unsigned max);
unsigned readwatch_blind_sites(ReadWatchBlindSite* out, unsigned max);
void readwatch_reset(void); /* the host test: clear the table and the counts */
int readwatch_window_due(uint64_t now_ns);
size_t readwatch_line(char* out, size_t size);
void readwatch_print(void);

#ifdef __cplusplus
}
#endif
#endif
