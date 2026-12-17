/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The store of the save state slot lists (state_slots.h): one published block that holds one reference, and the
   holders that the Game page acquires. ui_lock covers only the pointer, the generation and the counts; a block and its
   thumbnails are freed after the unlock, at the last release. There is no state shutdown today, so the published block
   lives for the process. */
#include "nx/runtime/state_slots.h"
#include "nx/runtime/platform/ui.h"
#include <stdlib.h>

/* free each thumbnail and the block */
static void destroy_default(StateSlots* b) {
    int i;
    for (i = 0; i < STATE_SLOTS_MAX; ++i) free((void*)b->slot[i].thumb);
    free(b);
}

/* the store: the published block, its last generation, and the destroy function (set before the store is used) */
static StateSlots* g_published;
static unsigned g_gen;
static void (*g_destroy)(StateSlots*) = destroy_default;

/* one reference of b dropped; the caller holds ui_lock. 1 when this was the last one, so b must be destroyed */
static int drop_locked(StateSlots* b) {
    if (!b) return 0;
    --b->refs;
    return b->refs == 0;
}

void state_slots_publish(StateSlots* b) {
    StateSlots* old;
    int gone;
    if (!b) return;
    ui_lock();
    b->gen = ++g_gen;
    b->refs = 1;
    old = g_published;
    g_published = b;
    gone = drop_locked(old);
    ui_unlock();
    if (gone) g_destroy(old);
}

const StateSlots* state_slots_acquire(unsigned have_gen) {
    StateSlots* b;
    ui_lock();
    b = g_published;
    if (!b || b->gen == have_gen) {
        ui_unlock();
        return NULL;
    }
    ++b->refs;
    ui_unlock();
    return b;
}

void state_slots_release(const StateSlots* b) {
    StateSlots* p = (StateSlots*)b;
    int gone;
    if (!p) return;
    ui_lock();
    gone = drop_locked(p);
    ui_unlock();
    if (gone) g_destroy(p);
}

void state_slots_init_destroy(void (*fn)(StateSlots*)) { g_destroy = fn ? fn : destroy_default; }
