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

typedef struct Watch {
    u64 cpu, end, gva;
    OwnWatchLand land;
    void* ctx;
    struct Watch* next;
} Watch;

int g_own_watch_any;
typedef struct {
    Watch *head, *tail;
} WatchQueue;
static WatchQueue live;
static u64 landing_lo, landing_hi;
static PMutex ranges = PMUTEX_INIT, readers = PMUTEX_INIT;
/* Keep unaccepted ranges private. A submission that gets rejected will
   never signal its fence. Neither the producer nor a reader may wait on it. */
static _Thread_local WatchQueue pending;
static _Thread_local int submitting, reading;

void own_watch_begin(void) { submitting = 1; }

static Watch* watch_new(void) {
    Watch* w = malloc(sizeof *w);
    if (!w) fatal("Out of memory tracking an Asagiri GPU write");
    return w;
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

void own_watch_write(u64 cpu, u64 size, u64 gva, OwnWatchLand land, void* ctx) {
    if (!size || !cpu || !gva || size > UINT64_MAX - cpu || size > UINT64_MAX - gva || !land) return;
    WatchQueue* queue = submitting ? &pending : &live;
    const Watch added = {cpu, cpu + size, gva, land, ctx, NULL};
    if (!submitting) pm_lock(&ranges);
    /* Reading a GVA consumes its latest result. For alias writes A, B, A,
       reading A early would leave the final A clean and B in guest RAM. */
    while (watch_take(queue, cpu, added.end, &added, NULL)) {}
    Watch* tail = queue->tail;
    if (tail && tail->end == cpu && tail->gva + (cpu - tail->cpu) == gva && tail->land == land && tail->ctx == ctx) {
        tail->end += size;
    } else {
        Watch* w = watch_new();
        *w = added;
        if (tail) tail->next = w;
        else queue->head = w;
        queue->tail = w;
    }
    if (!submitting) {
        __atomic_store_n(&g_own_watch_any, 1, __ATOMIC_RELEASE);
        pm_unlock(&ranges);
    }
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

void own_watch_flush(void) {
    submitting = 0;
    if (pending.head) {
        pm_lock(&ranges);
        if (live.tail) live.tail->next = pending.head;
        else live.head = pending.head;
        live.tail = pending.tail;
        pending = (WatchQueue){0};
        __atomic_store_n(&g_own_watch_any, 1, __ATOMIC_RELEASE);
        pm_unlock(&ranges);
    }
    watch_finish(0, UINT64_MAX);
}

void own_watch_cancel(void) {
    submitting = 0;
    while (pending.head) {
        Watch* next = pending.head->next;
        free(pending.head);
        pending.head = next;
    }
    pending.tail = NULL;
}
