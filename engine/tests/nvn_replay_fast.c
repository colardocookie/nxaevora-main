/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/nvn/nvn_replay_fast.h"
#include "nx/gpu/maxwell/maxwell_3d_regs.h"
#include <assert.h>
typedef unsigned u32;
typedef struct { unsigned cb_n, r3d[4096]; } GpuChannel;
typedef int NvnOpList;
typedef struct {
    int vk_held;
    struct { uint64_t handle; const NvnOpList* list; } list_cache[64];
} NvnNativeReplayHost;
static int held, calls, lists, lists_lock, g_perf_replay_fast;
static void lock(int on) { assert(held != on); held = on; }
static struct { void (*replay_lock)(int); } renderer = {lock}, *g_renderer = &renderer;
static struct { struct { GpuChannel* ch; } deferred; } g_engines;
enum { G_ACTS = 0x8000 };
static const unsigned g_m3d_group[4096] = {[MAXWELL3D_INLINE_DATA] = G_ACTS};
#define maxwell3d_method(ch, m, v, last) (assert((last) == 1), ++calls)
static void list_lock_ex(int* p) {
    assert(!held && !*p);
    *p = 1;
}
static void list_unlock_ex(int* p) {
    assert(*p == 1);
    *p = 0;
}
static const int* nvn_list_find(int* count, uint64_t handle) {
    assert(lists_lock && handle);
    ++*count;
    return count;
}
#include "fast.h"

int main(void) {
    int bad;
    assert(!nvn_replay_fast_parse(0, &bad) && !bad);
    for (int i = 0; i <= 7; ++i) assert(nvn_replay_fast_parse((char[]){'0' + i, 0}, &bad) == i && !bad);
    const char* invalid[] = {"8", "-1", "01"};
    for (int i = 0; i < 3; ++i) assert(!nvn_replay_fast_parse(invalid[i], &bad) && bad);
    GpuChannel ch = {0}, other = {0};
    maxwell3d_method_fast(&ch, 0x60, 0, 1);
    g_perf_replay_fast = 7;
    maxwell3d_method_fast(&ch, 0x60, 0, 1);
    assert(calls == 1);
    maxwell3d_method_fast(&ch, MAXWELL3D_INLINE_DATA, 0, 1);
    maxwell3d_method_fast(&ch, MAXWELL3D_TRANSFORM_FEEDBACK_ENABLED, 0, 1);
    maxwell3d_method_fast(&ch, MAXWELL3D_SHADOW_FIRST, 0, 1);
    maxwell3d_method_fast(&ch, 0x60, 1, 1);
    ch.cb_n = 1;
    maxwell3d_method_fast(&ch, 0x60, 0, 1);
    ch.cb_n = 0;
    g_engines.deferred.ch = &other;
    maxwell3d_method_fast(&ch, 0x60, 0, 1);
    assert(calls == 7);
    NvnNativeReplayHost host = {0};
    uint64_t b = 2;
    while (nvn_list_slot(b) != nvn_list_slot(1)) ++b;
    replay_vk_enter(&host);
    assert(replay_host_find_list(&host, 1) && !held);
    replay_vk_enter(&host);
    replay_vk_enter(&host);
    assert(replay_host_find_list(&host, 1) && held && lists == 1);
    assert(replay_host_find_list(&host, b) && !held && lists == 2);
    assert(replay_host_find_list(&host, 1) && lists == 3);
    host = (NvnNativeReplayHost){0};
    assert(replay_host_find_list(&host, 1) && lists == 4);
    replay_vk_enter(&host);
    replay_vk_leave(&host);
    assert(!held && !host.vk_held && !lists_lock);
}
