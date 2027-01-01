/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* g_hle, the HLE's state, its initialization, and its pools (hle.h) */
#include "nx/hle/hle.h"
#include <assert.h>
#include <string.h>

int (*kernel_profile_name)(const KThread*, char*, int);
KThread* (*kernel_profile_current)(void);

int kernel_profile_slot(const KThread* t) {
    if (!t) return -1;
    const u32 ix = kt_ix(t) - 1u;
    if (ix >= KTHREAD_MAX) return -1;
    const int cached = __atomic_load_n(&g_host.thread.prof_slot[ix], __ATOMIC_RELAXED);
    if (cached) return cached - 1;
    char sdk[32];
    const char* name = t->name;
    if (kernel_profile_name && kernel_profile_name(t, sdk, sizeof sdk)) name = sdk;
    int slot = -1;
    if (!strcmp(name, "MainThread") || (ix == 0 && !strcmp(name, "main"))) slot = PROF_MAIN;
    else if (!strcmp(name, "JobThread1")) slot = PROF_JOB1;
    else if (!strcmp(name, "JobThread2")) slot = PROF_JOB2;
    if (slot >= 0) __atomic_store_n(&g_host.thread.prof_slot[ix], (u8)(slot + 1), __ATOMIC_RELAXED);
    return slot;
}

int kernel_profile_tls_slot(void) {
    return kernel_profile_current ? kernel_profile_slot(kernel_profile_current()) : -1;
}

void kernel_profile_take(ThreadProfile* out) {
#define TAKE(field) out->field = __atomic_exchange_n(&g_host.thread.profile.field, 0, __ATOMIC_RELAXED)
    for (int i = 0; i < PROF_THREADS; i++) {
        TAKE(threads[i].svc_n);
        TAKE(threads[i].svc_ns);
        TAKE(threads[i].core_n);
        TAKE(threads[i].core_ns);
        TAKE(threads[i].cv_n);
        TAKE(threads[i].cv_ns);
    }
    TAKE(pre_n);
    TAKE(pre_ns);
    TAKE(wake_n);
    TAKE(signal_ns);
    TAKE(resume_ns);
#undef TAKE
}


/* zero, in .bss: hle_init sets what starts out non-zero */
Hle g_hle;
HleHost g_host;
/* Host-only kernel spin switch and core-wait telemetry (GB3: defined in hle.c for all kernel tests). */
int g_kernel_spin;
int g_kernel_sync_profile_on;
u64 g_core_wait_calls, g_core_spin_hits, g_core_wait_ns;

void hle_init(void) {
    int i;
    /* every lock: PMUTEX_INIT's value isn't all zero on every platform */
    pm_init(&g_host.kernel.klock);
    pm_init(&g_host.kernel.pool_lk);
    pm_init(&g_host.svcmem.views_lk);
    pm_init(&g_host.svcmem.map_lk);
    pm_init(&g_host.thread.core_lk);
    pm_init(&g_host.ipc.lk);
    pm_init(&g_host.acc.pic_lk);
    pm_init(&g_host.audio.lk);
    pm_init(&g_host.audren.lk);
    pm_init(&g_host.ldr.lock);
    pm_init(&g_host.misc.mm_lock);
    pm_init(&g_host.misc.aoc_lock);
    pm_init(&g_host.misc.irs_lock);
    pm_init(&g_host.hid.input_lock);
    pm_init(&g_host.nvdrv.seen_lock);
    pm_init(&g_host.bsd.iface_lk);
    pm_init(&g_host.bsd.bind_lk);
    pm_init(&g_host.bsd.client_lk);
    pm_init(&g_host.ldn.ldns_lk);
    pm_init(&g_host.ssl.init_lk);
    pm_init(&g_host.sm.lk);
    /* the kernel: the title until the module names its own, the first thread id, the handle table's empty free list,
       and the process and resource limit objects, which live as long as the program */
    g_hle.kernel.title_id = 0x0100000000001000ull;
    g_hle.kernel.next_tid = 0x50;
    g_hle.kernel.hfree = -1;
    g_hle.kernel.hlinear = 1;
    g_hle.kernel.process.type = KO_PROCESS;
    g_hle.kernel.process.refs = 1;
    kobj_set_name(&g_hle.kernel.process, "process");
    g_hle.svc.reslimit.type = KO_RESLIMIT;
    g_hle.svc.reslimit.refs = 1;
    kobj_set_name(&g_hle.svc.reslimit, "resource limit");
    for (i = 0; i < NCORES; i++) g_hle.thread.core_best[i] = 64; /* no thread waits for a core */
    g_hle.thread.tls_used = 8;
    /* an application's cores and priorities, until the npdm says (main.c) */
    g_hle.svcmem.core_mask = 0xF;
    g_hle.svcmem.prio_mask = 0xFFFFFFFFFFFFFFF0ull;
    /* the services' defaults */
    g_hle.misc.apm_config[0] = g_hle.misc.apm_config[1] = APM_CONFIGURATION;
    g_hle.audio.device_volume = 1.0f;
    g_hle.audren.gain = 1.0f;
    g_hle.set.vibration = 1.0f;
    g_hle.set.battery_percentage = 1;
}

/* ============================================================ the pools */
static int slot_free(const void* slot, size_t size) {
    const u8* p = (const u8*)slot;
    return !p[0] && !memcmp(p, p + 1, size - 1);
}
void* pool_take(void* base, size_t size, u32 count, u32* next, const char* what) {
    u32 i = *next < count ? *next : 0, k; /* a save state's next past the pool's end starts it over */
    for (k = 0; k < count; k++, i = i + 1 == count ? 0 : i + 1)
        if (slot_free((u8*)base + (size_t)i * size, size)) {
            *next = i + 1 == count ? 0 : i + 1;
            return (u8*)base + (size_t)i * size;
        }
    assert(!"an HLE pool is full");
    (void)what;
    /*fatal("More than %u %s at once", (unsigned)count, what);*/ /* NDEBUG builds */
    return NULL;
}
void pool_put(void* slot, size_t size) { memset(slot, 0, size); }
