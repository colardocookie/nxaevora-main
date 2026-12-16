/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The save state slot lists (state_slots.c): the slot files read into one block, which the Game page holds by
   reference until a newer one is published. The frontend's thread builds and publishes a block; the renderer's thread
   acquires and releases it. A block and its thumbnails are immutable once published. */
#ifndef SNX_STATE_SLOTS_H
#define SNX_STATE_SLOTS_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include "nx/runtime/state.h" /* STATE_SLOTS_MAX, STATE_SLOT_WHEN, STATE_SLOT_WHY, STATE_THUMB_W, STATE_THUMB_H */

/* a slot as a holder reads it: the state file's fields, and a thumbnail that the block owns */
typedef struct {
    char when[STATE_SLOT_WHEN]; /* when it was saved, and the play time then; "" for an empty slot */
    char why[STATE_SLOT_WHY];   /* why it can't be loaded, "" when it can */
    int used;                   /* the slot's file was read: when says what it holds */
    const unsigned char* thumb; /* RGBA8, STATE_THUMB_W x STATE_THUMB_H; NULL when it has no thumbnail */
} StateSlot;

/* one published list: its generations, its slots and the store's reference count. A holder reads gen, n and slot
   only; the store owns the block and refs */
typedef struct {
    unsigned gen;                    /* counts the lists published: 1 for the first */
    int n;                           /* the slots that the list holds, 1 to STATE_SLOTS_MAX */
    StateSlot slot[STATE_SLOTS_MAX]; /* the slots; empty past n */
    unsigned refs;                   /* the holders, the published pointer included: the store's */
} StateSlots;

/* whether state_poll reads the slot files this pass: a new setting (refresh), or the list is stale and the Game page
   drew it since the last read */
static inline int slots_should_read(int wanted, int stale, int refresh) { return refresh || (wanted && stale); }

/* the date and the play time of a slot as one line: "Dec 16, 13:02 \xC2\xB7 4:12:08 played". A month outside 0 to 11
   gives "???"; NULL or a size of 0 writes nothing */
static inline void state_slot_when_text(char* out, size_t size, const struct tm* tm, uint64_t guest_seconds) {
    static const char* const kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (!out || size == 0) return;
    if (!tm || tm->tm_mon < 0 || tm->tm_mon > 11) {
        snprintf(out, size, "???");
        return;
    }
    snprintf(out, size, "%s %d, %02d:%02d " "\xC2\xB7" " %llu:%02u:%02u played",
             kMonths[tm->tm_mon], tm->tm_mday, tm->tm_hour, tm->tm_min,
             (unsigned long long)(guest_seconds / 3600u),
             (unsigned)(guest_seconds / 60u % 60u), (unsigned)(guest_seconds % 60u));
}

#ifdef __cplusplus
extern "C" {
#endif
/* the Game page asks for a read at the next state_poll */
void state_slots_want(void);
/* b becomes the published list with the next generation; the old list loses its published reference */
void state_slots_publish(StateSlots* b);
/* the published list, or NULL when there is none or it is generation have_gen, with one reference for the caller */
const StateSlots* state_slots_acquire(unsigned have_gen);
/* one reference of b dropped (NULL: no effect); the last holder frees the block and its thumbnails */
void state_slots_release(const StateSlots* b);
/* the destroy function that the store calls for a block at its last release; NULL restores the default, which frees
   each thumbnail and the block */
void state_slots_init_destroy(void (*fn)(StateSlots*));
#ifdef __cplusplus
}
#endif

#endif
