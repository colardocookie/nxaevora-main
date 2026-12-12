/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The save state slot lists' store (src/nx/runtime/state_slots.c): the read rule, and a block's life. A published
   block stays while a holder uses it, a newer one does not free it early, and the last release destroys it once. */
#include "nx/runtime/state_slots.h"
#include "nx/runtime/platform/plat.h"
#include <stdio.h>
#include <string.h>

/* ui.c's lock, without the platform layer: the store's calls leave the depth at 0 */
static int g_lock_depth;
void pm_lock(PMutex* m) {
    (void)m;
    ++g_lock_depth;
}
void pm_unlock(PMutex* m) {
    (void)m;
    --g_lock_depth;
}

static unsigned checks, failures;
#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(expr)) {                                                                                                 \
            failures++;                                                                                                \
            fprintf(stderr, "state_slots.c:%d: %s\n", __LINE__, #expr);                                                \
        }                                                                                                              \
    } while (0)

/* a counting destroy function: the store's blocks are static here, so it frees nothing; it records the block and the
   lock depth at the call */
static unsigned g_destroyed;
static const StateSlots* g_destroyed_block;
static int g_destroy_depth;
static void count_destroy(StateSlots* b) {
    ++g_destroyed;
    g_destroyed_block = b;
    g_destroy_depth = g_lock_depth;
}

int main(void) {
    static StateSlots a, b, c;
    static unsigned char a_thumb[4], b_thumb[4], c_thumb[4];
    const StateSlots* got, *again;
    unsigned char* at;

    /* the read rule: a refresh, or a want with a stale list */
    CHECK(!slots_should_read(0, 1, 0));
    CHECK(slots_should_read(1, 1, 0));
    CHECK(!slots_should_read(1, 0, 0));
    CHECK(slots_should_read(0, 0, 1));

    state_slots_init_destroy(count_destroy);
    CHECK(g_lock_depth == 0);

    /* nothing published: no block */
    CHECK(state_slots_acquire(0) == NULL);
    CHECK(g_lock_depth == 0);

    /* A published: generation 1, acquired at 0 and not again at its own */
    memset(a_thumb, 0x11, sizeof a_thumb);
    a.slot[1].used = 1;
    a.slot[1].thumb = a_thumb;
    at = a_thumb;
    state_slots_publish(&a);
    CHECK(g_lock_depth == 0);
    got = state_slots_acquire(0);
    CHECK(got == &a && got->gen == 1);
    CHECK(g_lock_depth == 0);
    CHECK(state_slots_acquire(1) == NULL);
    CHECK(g_lock_depth == 0);

    /* B published: the held A stays and its thumbnail bytes do not change; B is generation 2 */
    memset(b_thumb, 0x22, sizeof b_thumb);
    b.slot[1].used = 1;
    b.slot[1].thumb = b_thumb;
    state_slots_publish(&b);
    CHECK(g_lock_depth == 0);
    CHECK(b.gen == 2);
    CHECK(g_destroyed == 0);
    CHECK(at[0] == 0x11 && at[1] == 0x11 && at[2] == 0x11 && at[3] == 0x11);

    /* the last holder of A gone: A is destroyed once, after the unlock, and it is A */
    state_slots_release(&a);
    CHECK(g_lock_depth == 0);
    CHECK(g_destroyed == 1);
    CHECK(g_destroy_depth == 0);
    CHECK(g_destroyed_block == &a);

    /* C published with no holder of B: B is destroyed once, after the unlock, and it is B */
    memset(c_thumb, 0x33, sizeof c_thumb);
    c.slot[1].used = 1;
    c.slot[1].thumb = c_thumb;
    state_slots_publish(&c);
    CHECK(g_lock_depth == 0);
    CHECK(c.gen == 3);
    CHECK(g_destroyed == 2);
    CHECK(g_destroy_depth == 0);
    CHECK(g_destroyed_block == &b);

    /* C acquired twice and released twice: the published reference keeps it */
    got = state_slots_acquire(0);
    CHECK(got == &c && got->gen == 3);
    CHECK(g_lock_depth == 0);
    again = state_slots_acquire(0);
    CHECK(again == &c);
    CHECK(g_lock_depth == 0);
    state_slots_release(got);
    CHECK(g_lock_depth == 0);
    state_slots_release(again);
    CHECK(g_lock_depth == 0);
    CHECK(g_destroyed == 2);
    CHECK(state_slots_acquire(3) == NULL);
    CHECK(g_lock_depth == 0);

    /* a NULL release has no effect */
    state_slots_release(NULL);
    CHECK(g_lock_depth == 0);
    CHECK(g_destroyed == 2);

    printf("state_slots: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
