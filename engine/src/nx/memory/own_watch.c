/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Guest bytes waiting for Asagiri readback. These writes have no VkOwnRes
   and cannot use own_begin's page traps on Windows. A CPU access can land
   a slice early. Flush lands all remaining bytes before guest synchronization
   makes the submission visible, including to direct recompiled loads. */
#include "nx/memory/own.h"
#include "common/filesystem/host.h"
#include "nx/runtime/platform/log.h"
#include <stdlib.h>
#include <string.h>

typedef struct Watch {
    u64 cpu, end, gva;
    OwnWatchLand land;
    void* ctx;
    struct Watch* next;
} Watch;

typedef struct {
    u64 cpu, end, gva;
    OwnWatchLand land;
    void* ctx;
    u64 seq;
} WatchSpan;

enum {
    PENDING_INLINE_CAP = 64,
    PENDING_STASH_MAX = 65536,
    BULK_STACK_CAP = 64,
};

typedef struct {
    WatchSpan* items;
    size_t count, cap;
    WatchSpan inline_items[PENDING_INLINE_CAP];
} PendingBuf;

int g_own_watch_any;
typedef struct {
    Watch *head, *tail;
} WatchQueue;
static WatchQueue live;
static u64 landing_lo, landing_hi;
static WatchSpan* pending_stash;
static size_t pending_stash_cap;
static int pending_stash_avail;
static OwnWatchSpan* bulk_spans;
static size_t bulk_spans_cap;
static PMutex ranges = PMUTEX_INIT, readers = PMUTEX_INIT;
/* Keep unaccepted ranges private. A submission that gets rejected will
   never signal its fence. Neither the producer nor a reader may wait on it. */
static _Thread_local PendingBuf pending;
static _Thread_local int submitting, reading;

void own_watch_begin(void) { submitting = 1; }

static Watch* watch_new(void) {
    Watch* w = malloc(sizeof *w);
    if (!w) fatal("Out of memory tracking an Asagiri GPU write");
    return w;
}

static void pending_ensure_buf(void) {
    if (pending.items) return;
    if (__atomic_load_n(&pending_stash_avail, __ATOMIC_ACQUIRE)) {
        pm_lock(&ranges);
        if (pending_stash) {
            pending.items = pending_stash;
            pending.cap = pending_stash_cap;
            pending_stash = NULL;
            pending_stash_cap = 0;
            __atomic_store_n(&pending_stash_avail, 0, __ATOMIC_RELEASE);
        }
        pm_unlock(&ranges);
    }
    if (!pending.items) {
        pending.items = pending.inline_items;
        pending.cap = PENDING_INLINE_CAP;
    }
}

static void pending_reserve(size_t need) {
    pending_ensure_buf();
    if (need <= pending.cap) return;
    if (need > SIZE_MAX / sizeof *pending.items) fatal("Out of memory tracking an Asagiri GPU write");
    size_t new_cap = pending.cap ? pending.cap : PENDING_INLINE_CAP;
    while (new_cap < need) {
        if (new_cap > SIZE_MAX / 2u / sizeof *pending.items) {
            new_cap = need;
            break;
        }
        new_cap *= 2u;
    }
    WatchSpan* next = NULL;
    if (pending.items == pending.inline_items) {
        next = malloc(new_cap * sizeof *next);
        if (!next) fatal("Out of memory tracking an Asagiri GPU write");
        if (pending.count) memcpy(next, pending.inline_items, pending.count * sizeof *next);
    } else {
        next = realloc(pending.items, new_cap * sizeof *next);
        if (!next) fatal("Out of memory tracking an Asagiri GPU write");
    }
    pending.items = next;
    pending.cap = new_cap;
}

/* Return any heap-backed pending array to the global stash so steady-state
   frames avoid malloc/free and worker threads never leak TLS buffers. */
static void pending_release_locked(void) {
    pending.count = 0;
    if (!pending.items) return;
    if (pending.items != pending.inline_items) {
        WatchSpan* buf = pending.items;
        const size_t cap = pending.cap;
        if (cap <= PENDING_STASH_MAX && cap > pending_stash_cap) {
            free(pending_stash);
            pending_stash = buf;
            pending_stash_cap = cap;
            __atomic_store_n(&pending_stash_avail, 1, __ATOMIC_RELEASE);
        } else {
            free(buf);
        }
    }
    pending.items = NULL;
    pending.cap = 0;
}

static void pending_release(void) {
    pending.count = 0;
    if (!pending.items) return;
    if (pending.items != pending.inline_items) {
        pm_lock(&ranges);
        pending_release_locked();
        pm_unlock(&ranges);
        return;
    }
    pending.items = NULL;
    pending.cap = 0;
}

/* Remove exactly the intersection. A CPU access takes the oldest matching
   slice. A newer write replaces only slices through the same GPU alias. */
static int watch_take(WatchQueue* queue, u64 lo, u64 hi, const Watch* replacement, Watch* out) {
    Watch* prev = NULL;
    for (Watch* w = queue->head; w; prev = w, w = w->next) {
        if (w->end <= lo || w->cpu >= hi) continue;
        const u64 a = lo > w->cpu ? lo : w->cpu;
        const u64 b = hi < w->end ? hi : w->end;
        const u64 gva = w->gva + (a - w->cpu);
        if (replacement && (replacement->gva + (a - lo) != gva || replacement->ctx != w->ctx ||
                            replacement->land != w->land)) continue;
        if (out) *out = (Watch){a, b, gva, w->land, w->ctx, NULL};
        if (a > w->cpu) {
            if (b < w->end) {
                Watch* right = watch_new();
                *right = (Watch){b, w->end, w->gva + (b - w->cpu), w->land, w->ctx, w->next};
                w->next = right;
                if (queue->tail == w) queue->tail = right;
            }
            w->end = a;
        } else if (b < w->end) {
            w->gva += b - w->cpu;
            w->cpu = b;
        } else {
            if (prev) prev->next = w->next;
            else queue->head = w->next;
            if (queue->tail == w) queue->tail = prev;
            free(w);
        }
        return 1;
    }
    return 0;
}

static void watch_append_dedup(WatchQueue* queue, u64 cpu, u64 end, u64 gva, OwnWatchLand land, void* ctx) {
    const Watch added = {cpu, end, gva, land, ctx, NULL};
    /* Reading a GVA consumes its latest result. For alias writes A, B, A,
       reading A early would leave the final A clean and B in guest RAM. */
    while (watch_take(queue, cpu, end, &added, NULL)) {}
    Watch* tail = queue->tail;
    if (tail && tail->end == cpu && tail->gva + (cpu - tail->cpu) == gva && tail->land == land && tail->ctx == ctx) {
        tail->end = end;
    } else {
        Watch* w = watch_new();
        *w = added;
        if (tail) tail->next = w;
        else queue->head = w;
        queue->tail = w;
    }
}

void own_watch_write(u64 cpu, u64 size, u64 gva, OwnWatchLand land, void* ctx) {
    if (!size || !cpu || !gva || size > UINT64_MAX - cpu || size > UINT64_MAX - gva || !land) return;
    if (submitting) {
        if (pending.count) {
            WatchSpan* last = &pending.items[pending.count - 1];
            if (last->end == cpu && last->gva + (cpu - last->cpu) == gva && last->land == land && last->ctx == ctx) {
                last->end += size;
                return;
            }
        }
        pending_reserve(pending.count + 1);
        pending.items[pending.count] = (WatchSpan){cpu, cpu + size, gva, land, ctx, (u64)pending.count};
        pending.count++;
        return;
    }
    pm_lock(&ranges);
    watch_append_dedup(&live, cpu, cpu + size, gva, land, ctx);
    __atomic_store_n(&g_own_watch_any, 1, __ATOMIC_RELEASE);
    pm_unlock(&ranges);
}

static void watch_finish(u64 lo, u64 hi) {
    if (reading || !__atomic_load_n(&g_own_watch_any, __ATOMIC_ACQUIRE)) return;
    /* Only readers serialize. Keep the fast-path flag set until the last
       callback has returned so two readers of a span both see its result.
       No range, ownership, alias or readwatch lock is held by this layer
       across a readback. Process overlapping aliases in publication order. */
    pm_lock(&readers);
    reading = 1;
    pm_lock(&ranges);
    Watch w;
    while (watch_take(&live, lo, hi, NULL, &w)) {
        landing_lo = w.cpu;
        landing_hi = w.end;
        pm_unlock(&ranges);
        if (!w.land(w.ctx, w.gva, w.cpu, w.end - w.cpu))
            fatal("Could not read back Asagiri GPU bytes at %llx", (unsigned long long)w.gva);
        pm_lock(&ranges);
        landing_lo = landing_hi = 0;
    }
    if (!live.head) __atomic_store_n(&g_own_watch_any, 0, __ATOMIC_RELEASE);
    pm_unlock(&ranges);
    reading = 0;
    pm_unlock(&readers);
}

void own_watch_acquire(u64 cpu, u64 size) {
    if (reading || !size || size > UINT64_MAX - cpu || !__atomic_load_n(&g_own_watch_any, __ATOMIC_ACQUIRE)) return;
    /* An unrelated CPU access need never wait on a GPU fence. Include the
       bytes already taken by a reader until its callback has completed. */
    const u64 end = cpu + size;
    pm_lock(&ranges);
    int hit = cpu < landing_hi && end > landing_lo;
    for (Watch* w = live.head; !hit && w; w = w->next) hit = cpu < w->end && end > w->cpu;
    pm_unlock(&ranges);
    if (hit) watch_finish(cpu, end);
}

/* Publish pending spans into live in original seq order, applying the exact
   same-GVA deduplication rules that preserve A->B->A alias ordering. */
static void pending_publish_to_live(void) {
    if (!pending.count) {
        pending_release();
        return;
    }
    WatchQueue q = {0};
    for (size_t i = 0; i < pending.count; i++) {
        const WatchSpan* s = &pending.items[i];
        watch_append_dedup(&q, s->cpu, s->end, s->gva, s->land, s->ctx);
    }
    pm_lock(&ranges);
    if (q.head) {
        if (live.tail) live.tail->next = q.head;
        else live.head = q.head;
        live.tail = q.tail;
        __atomic_store_n(&g_own_watch_any, 1, __ATOMIC_RELEASE);
    }
    pending_release_locked();
    pm_unlock(&ranges);
}

void own_watch_flush(void) {
    submitting = 0;
    pending_publish_to_live();
    watch_finish(0, UINT64_MAX);
}

static int watch_span_cmp_cpu(const void* pa, const void* pb) {
    const WatchSpan* a = pa;
    const WatchSpan* b = pb;
    if (a->cpu != b->cpu) return a->cpu < b->cpu ? -1 : 1;
    if (a->seq != b->seq) return a->seq < b->seq ? -1 : 1;
    return 0;
}

static int watch_span_cmp_seq(const void* pa, const void* pb) {
    const WatchSpan* a = pa;
    const WatchSpan* b = pb;
    if (a->seq != b->seq) return a->seq < b->seq ? -1 : 1;
    return 0;
}

/* Sweep sorted pending spans to detect any cross-GVA CPU overlap and compute
   the merged span count plus [min_cpu, max_end). Returns 1 on alias overlap. */
static int pending_check_alias_and_bounds(const WatchSpan* items, size_t count, size_t* out_merged, u64* out_min,
                                          u64* out_max) {
    u64 run_end = items[0].end;
    u64 run_delta = items[0].gva - items[0].cpu;
    u64 max_end = run_end;
    size_t merged = 1;
    for (size_t i = 1; i < count; i++) {
        const WatchSpan* s = &items[i];
        const u64 s_delta = s->gva - s->cpu;
        if (s->cpu < run_end) {
            if (s_delta != run_delta) return 1;
            if (s->end > run_end) run_end = s->end;
        } else if (s->cpu == run_end && s_delta == run_delta) {
            run_end = s->end;
        } else {
            merged++;
            run_end = s->end;
            run_delta = s_delta;
        }
        if (run_end > max_end) max_end = run_end;
    }
    *out_merged = merged;
    *out_min = items[0].cpu;
    *out_max = max_end;
    return 0;
}

static size_t pending_merge_spans(const WatchSpan* items, size_t count, OwnWatchSpan* out) {
    u64 run_cpu = items[0].cpu;
    u64 run_end = items[0].end;
    u64 run_gva = items[0].gva;
    u64 run_delta = run_gva - run_cpu;
    size_t n = 0;
    for (size_t i = 1; i < count; i++) {
        const WatchSpan* s = &items[i];
        const u64 s_delta = s->gva - s->cpu;
        if (s->cpu < run_end || (s->cpu == run_end && s_delta == run_delta)) {
            if (s->end > run_end) run_end = s->end;
        } else {
            out[n++] = (OwnWatchSpan){run_cpu, run_end - run_cpu, run_gva};
            run_cpu = s->cpu;
            run_end = s->end;
            run_gva = s->gva;
            run_delta = s_delta;
        }
    }
    out[n++] = (OwnWatchSpan){run_cpu, run_end - run_cpu, run_gva};
    return n;
}

static OwnWatchSpan* bulk_spans_get(size_t need, OwnWatchSpan* stack_buf) {
    if (need <= BULK_STACK_CAP) return stack_buf;
    if (need <= bulk_spans_cap) return bulk_spans;
    if (need > SIZE_MAX / sizeof *bulk_spans) fatal("Out of memory tracking an Asagiri GPU write");
    size_t new_cap = bulk_spans_cap ? bulk_spans_cap : 256u;
    while (new_cap < need) {
        if (new_cap > SIZE_MAX / 2u / sizeof *bulk_spans) {
            new_cap = need;
            break;
        }
        new_cap *= 2u;
    }
    OwnWatchSpan* next = realloc(bulk_spans, new_cap * sizeof *next);
    if (!next) fatal("Out of memory tracking an Asagiri GPU write");
    bulk_spans = next;
    bulk_spans_cap = new_cap;
    return bulk_spans;
}

void own_watch_flush_bulk(OwnWatchBulkFn bulk_land, void* ctx) {
    submitting = 0;
    if (!pending.count) {
        pending_release();
        if (__atomic_load_n(&g_own_watch_any, __ATOMIC_ACQUIRE)) watch_finish(0, UINT64_MAX);
        return;
    }
    if (!bulk_land || reading) {
        pending_publish_to_live();
        watch_finish(0, UINT64_MAX);
        return;
    }
    const OwnWatchLand first_land = pending.items[0].land;
    int sorted = 1;
    for (size_t i = 0; i < pending.count; i++) {
        if (pending.items[i].ctx != ctx || pending.items[i].land != first_land) {
            pending_publish_to_live();
            watch_finish(0, UINT64_MAX);
            return;
        }
        if (i && pending.items[i].cpu < pending.items[i - 1].cpu) sorted = 0;
    }
    if (!sorted) qsort(pending.items, pending.count, sizeof *pending.items, watch_span_cmp_cpu);
    size_t merged = 0;
    u64 min_cpu = 0, max_end = 0;
    if (pending_check_alias_and_bounds(pending.items, pending.count, &merged, &min_cpu, &max_end) ||
        __atomic_load_n(&g_own_watch_any, __ATOMIC_ACQUIRE)) {
        if (!sorted) qsort(pending.items, pending.count, sizeof *pending.items, watch_span_cmp_seq);
        pending_publish_to_live();
        watch_finish(0, UINT64_MAX);
        return;
    }
    pm_lock(&readers);
    pm_lock(&ranges);
    if (live.head || landing_hi) {
        pm_unlock(&ranges);
        pm_unlock(&readers);
        if (!sorted) qsort(pending.items, pending.count, sizeof *pending.items, watch_span_cmp_seq);
        pending_publish_to_live();
        watch_finish(0, UINT64_MAX);
        return;
    }
    landing_lo = min_cpu;
    landing_hi = max_end;
    __atomic_store_n(&g_own_watch_any, 1, __ATOMIC_RELEASE);
    pm_unlock(&ranges);

    OwnWatchSpan stack_spans[BULK_STACK_CAP];
    OwnWatchSpan* out = bulk_spans_get(merged, stack_spans);
    const size_t n = pending_merge_spans(pending.items, pending.count, out);
    reading = 1;
    if (!bulk_land(ctx, out, n)) fatal("Could not read back Asagiri GPU bytes");
    pm_lock(&ranges);
    landing_lo = landing_hi = 0;
    if (!live.head) __atomic_store_n(&g_own_watch_any, 0, __ATOMIC_RELEASE);
    pending_release_locked();
    pm_unlock(&ranges);
    reading = 0;
    pm_unlock(&readers);
}

void own_watch_cancel(void) {
    submitting = 0;
    pending_release();
}
