/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#ifndef SNX_NVN_LIST_PROFILE_H
#define SNX_NVN_LIST_PROFILE_H
#include "nx/w23.h"
#include "nx/gpu/nvn/nvn_objtab.h"
#include "nx/runtime/platform/plat.h"

static inline u64 gt_now_ticks(void) {
#if defined(__x86_64__) || defined(_M_X64)
    return nvn_gt_ticks_now();
#else
    return plat_ns();
#endif
}

static inline u64 gt_start(void) {
    return __atomic_load_n(&g_nvn_gt_profile_on, __ATOMIC_RELAXED) ? gt_now_ticks() : 0;
}

/* lists_lock is non-recursive. Each acquisition and release is paired in the same translation unit. */
static _Thread_local u64 list_begin;
static inline void list_lock_ex(PMutex* lock) {
    pm_lock(lock);
    list_begin = gt_start();
}
static inline void list_unlock_kind(PMutex* lock, int kind) {
    const u64 dt = list_begin ? gt_now_ticks() - list_begin : 0;
    pm_unlock(lock);
    if (list_begin) nvn_gt_list_ticks(kind, dt);
}
static inline void list_unlock_ex(PMutex* lock) { list_unlock_kind(lock, GT_EX); }
static inline void list_lock_shared(PMutex* lock, unsigned tag) {
    if (!__atomic_load_n(&g_nvn_gt_profile_on, __ATOMIC_RELAXED)) {
        pm_lock_shared(lock);
        return;
    }
    if (pm_trylock_shared(lock)) {
        if (w_gates(w_gpu)) W_INC(w_row(w_gpu)->fast[tag]);
        return;
    }
    const uint64_t blocked = w_gates(w_gpu) ? w_gpu->now() : 0;
    const u64 start = gt_now_ticks();
    pm_lock_shared(lock);
    nvn_gt_list_ticks(GT_SHARED, gt_now_ticks() - start);
    w_end(w_gpu, tag, blocked, 0);
}
#endif
