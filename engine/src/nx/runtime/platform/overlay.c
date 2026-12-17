/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
#include "nx/runtime/platform/overlay.h"
#include "nx/runtime/platform/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char toast[OVERLAY_COLS_MAX + 1];
static u64 toast_until;

void overlay_toast(const char* text, u64 now_ns) {
    snprintf(toast, sizeof toast, "%s", text);
    toast_until = now_ns + (u64)SNX_OVERLAY_TOAST_MS * 1000000u;
}
int overlay_toasting(u64 now_ns) { return toast[0] && now_ns < toast_until; }
static int display_percent = 100; /* set on the event thread, read by the renderer's */
void overlay_set_display_scale(float scale) {
    __atomic_store_n(&display_percent, scale > 0.0f ? (int)(scale * 100.0f) : 100, __ATOMIC_RELAXED);
}
int overlay_display_percent(void) { return __atomic_load_n(&display_percent, __ATOMIC_RELAXED); }
void overlay_place(int sw, int sh, int* x, int* y, int* scale) {
    /* the tallest dialog sets the scale, so the letters keep their size: half the picture, or twice the display's
       scale if that is more, within three quarters of it. A phone's short picture held its letters at 2x by the half
       alone */
    int w = OVERLAY_COLS * 8, h = OVERLAY_ROWS * 16;
    int s = sw / 2 / w < sh / 2 / h ? sw / 2 / w : sh / 2 / h;
    int dense = 2 * __atomic_load_n(&display_percent, __ATOMIC_RELAXED) / 100;
    if (dense > s) s = dense;
    if (s > sw * 3 / 4 / w) s = sw * 3 / 4 / w;
    if (s > sh * 3 / 4 / h) s = sh * 3 / 4 / h;
    *scale = s < 1 ? 1 : s;
    *x = (sw - overlay_cols(sw, *scale) * 8 * *scale) / 2;
    *y = (sh - 16 * *scale) / 2;
}
int overlay_cols(int sw, int scale) {
    int cols = sw * 3 / 4 / (8 * (scale < 1 ? 1 : scale));
    return cols < OVERLAY_COLS ? OVERLAY_COLS : cols > OVERLAY_COLS_MAX ? OVERLAY_COLS_MAX : cols;
}
/* ---- the software keyboard's box ---- */
/* the keyboard's box's answer */
enum { KB_WAITING, KB_GIVEN, KB_CANCELLED };
/* The keyboard's box: what the game asked, the line as typed (kb.text) and its UTF-16 units, whether it shows (the
   renderer and the backend read it), Enter pressed short of the least (said until the line changes), and the answer
   until it is taken */
static struct {
    OverlayKeyboard kb;
    u32 units;
    int kb_shown, refused, answer;
} g_overlay;
/* the bytes of the UTF-8 character at s: a lead byte's continuations, three at most; any other byte alone */
static size_t kb_step(const char* s) {
    size_t n = 1;
    if ((unsigned char)s[0] >= 0xC0)
        while (n < 4 && s[n] && ((unsigned char)s[n] & 0xC0) == 0x80) ++n;
    return n;
}
/* text added to the line: its characters while the line's most has room for each (two units for one past U+FFFF,
   which UTF-16 makes a pair of), controls left out */
static void kb_add(const char* text) {
    size_t at = strlen(g_overlay.kb.text);
    while (*text) {
        size_t n = kb_step(text);
        u32 units = n == 4 ? 2 : 1;
        if ((unsigned char)*text >= 0x20 && *text != 0x7f) {
            if (g_overlay.units + units > g_overlay.kb.max || at + n >= sizeof g_overlay.kb.text) break;
            memcpy(g_overlay.kb.text + at, text, n);
            at += n;
            g_overlay.units += units;
        }
        text += n;
    }
    g_overlay.kb.text[at] = 0;
}
void overlay_keyboard_show(const OverlayKeyboard* k) {
    if (!k) return;
    g_overlay.kb = *k;
    if (!overlay_windows_run()) { /* no window to draw the box: the request is cancelled */
        LOG_LIMIT(1, "overlay: the software keyboard needs the ImGui windows, which did not start: the request is "
                     "cancelled\n");
        g_overlay.units = 0;
        g_overlay.refused = 0;
        g_overlay.answer = KB_CANCELLED;
        __atomic_store_n(&g_overlay.kb_shown, 0, __ATOMIC_RELEASE);
        return;
    }
    if (!g_overlay.kb.max || g_overlay.kb.max > OVERLAY_KB_UNITS) g_overlay.kb.max = OVERLAY_KB_UNITS;
    if (g_overlay.kb.min > g_overlay.kb.max) g_overlay.kb.min = g_overlay.kb.max;
    g_overlay.kb.text[0] = 0;
    g_overlay.units = 0;
    kb_add(k->text);
    g_overlay.refused = 0;
    g_overlay.answer = KB_WAITING;
    __atomic_store_n(&g_overlay.kb_shown, 1, __ATOMIC_RELEASE);
}
void overlay_keyboard_hide(u32 ticket) {
    if (g_overlay.kb.ticket == ticket) __atomic_store_n(&g_overlay.kb_shown, 0, __ATOMIC_RELEASE);
}
int overlay_keyboard_shown(void) { return __atomic_load_n(&g_overlay.kb_shown, __ATOMIC_ACQUIRE); }
/* the window of Dear ImGui draws the box, whatever the setting imgui says of its debug windows */
static int (*g_external)(void);
void overlay_keyboard_external_set(int (*running)(void)) { __atomic_store_n(&g_external, running, __ATOMIC_RELEASE); }
int overlay_windows_run(void) {
    int (*running)(void) = __atomic_load_n(&g_external, __ATOMIC_ACQUIRE);
    return running && running();
}
int overlay_keyboard_view(OverlayKeyboardView* v) {
    const OverlayKeyboard* k = &g_overlay.kb;
    if (!g_overlay.kb_shown) return 0;
    v->ticket = k->ticket;
    v->units = g_overlay.units;
    v->min = k->min;
    v->max = k->max;
    v->password = k->password;
    v->numbers = k->numbers;
    memcpy(v->header, k->header, sizeof v->header);
    memcpy(v->sub, k->sub, sizeof v->sub);
    memcpy(v->guide, k->guide, sizeof v->guide);
    memcpy(v->ok, k->ok, sizeof v->ok);
    memcpy(v->text, k->text, sizeof v->text);
    return 1;
}
int overlay_keyboard_apply(u32 ticket, const char* text, int key) {
    if (!g_overlay.kb_shown || g_overlay.kb.ticket != ticket) return 0;
    if (text) {
        g_overlay.kb.text[0] = 0;
        g_overlay.units = 0;
        kb_add(text);
        g_overlay.refused = 0;
    }
    if (key >= 0) overlay_keyboard_key(key);
    return 1;
}
static int kb_answer(int answer) {
    g_overlay.answer = answer;
    __atomic_store_n(&g_overlay.kb_shown, 0, __ATOMIC_RELEASE);
    return OVERLAY_KEYBOARD;
}
int overlay_keyboard_key(int key) {
    size_t end, at;
    if (!g_overlay.kb_shown) return OVERLAY_NONE;
    if (key == OVERLAY_KEY_CANCEL) return kb_answer(KB_CANCELLED);
    if (key == OVERLAY_KEY_ENTER) {
        if (g_overlay.units >= g_overlay.kb.min) return kb_answer(KB_GIVEN);
        g_overlay.refused = 1;
        return OVERLAY_NONE;
    }
    end = strlen(g_overlay.kb.text); /* Backspace: the last character, from the byte that leads it */
    if (end) {
        for (at = end - 1; at && ((unsigned char)g_overlay.kb.text[at] & 0xC0) == 0x80; --at) {}
        g_overlay.units -= end - at == 4 ? 2 : 1;
        g_overlay.kb.text[at] = 0;
    }
    g_overlay.refused = 0;
    return OVERLAY_NONE;
}
int overlay_keyboard_take(u32* ticket, char* out, size_t size) {
    int answer = g_overlay.answer;
    if (answer == KB_WAITING) return -1;
    g_overlay.answer = KB_WAITING;
    *ticket = g_overlay.kb.ticket;
    if (answer == KB_CANCELLED) return 1;
    snprintf(out, size, "%s", g_overlay.kb.text);
    return 0;
}
/* the toast's state for the engine ImGui snackbar (gpu/vk/toast_view.cpp): not shown once its time is up or with no
   text, and otherwise the time since it started and the time left */
void overlay_toast_copy(SnxOverlayToastCopy* out, u64 now_ns) {
    int left;
    if (!out) return;
    memset(out, 0, sizeof *out);
    snprintf(out->text, sizeof out->text, "%s", toast);
    if (!toast[0] || now_ns >= toast_until) return;
    left = (int)((toast_until - now_ns) / 1000000u);
    if (left > SNX_OVERLAY_TOAST_MS) left = SNX_OVERLAY_TOAST_MS;
    out->shown = 1;
    out->left_ms = left;
    out->since_ms = SNX_OVERLAY_TOAST_MS - left;
}
