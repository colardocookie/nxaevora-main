/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* The game's menu (runtime/platform/overlay.c): where it goes and the toast, and the software keyboard's box */
#include "nx/runtime/platform/overlay.h"
#include "nx/runtime/platform/prepare_screen.h"
#include "nx/runtime/platform/fatal_screen.h"
#include "nx/runtime/platform/backend.h"
#include "nx/runtime/platform/touch.h"
#include "nx/runtime/platform/stats.h"
#include "nx/runtime/platform/vpad.h"
#include "nx/runtime/platform/plat.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* vpad.c's check of settings.txt's keys against its controls: a mismatch fails the test */
void fatal(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    abort();
}
/* settings.txt's Display table names options.c's setter of the game's language */
void options_language_set(const IniOpt* o, const char* v) {
    (void)o;
    (void)v;
}
/* the platform's lock and the backend's touch screen, without either */
void pm_lock(PMutex* m) { (void)m; }
void pm_unlock(PMutex* m) { (void)m; }

enum { SW = 2424, SH = 1080 };
static int px, py, s, C; /* C: the dialog's columns, overlay_cols' */
/* the settings' warnings (vpad.c, stats.c), unseen */
void logf_(int lvl, const char* fmt, ...) {
    (void)lvl;
    (void)fmt;
}

/* The screen before the game (prepare_screen.c): hidden until told, then up with the name and the steps, and hidden
   again; the copy that the render thread takes says the same */
static void prepare_screen(void) {
    static char notes[SNX_PREPARE_NOTES][SNX_PREPARE_NOTE_SIZE];
    SnxPrepareStep st[3] = {{0}};
    SnxPrepareCopy copy;
    assert(!prepare_screen_shown());
    prepare_screen_copy(&copy);
    assert(!copy.shown);
    st[0].label = "FINDING SHADERS";
    st[0].value = st[0].total = 10;
    st[0].done = 1;
    st[1].label = "PREPARING SHADERS";
    st[1].value = 5;
    st[1].total = 20;
    st[2].label = NULL; /* kept as no label */
    prepare_screen_set("GAME", st, 3, (const char (*)[SNX_PREPARE_NOTE_SIZE])notes, SNX_PREPARE_NOTES, 1000);
    assert(prepare_screen_shown());
    prepare_screen_copy(&copy);
    assert(copy.shown && copy.count == 3 && !strcmp(copy.name, "GAME"));
    prepare_screen_set(NULL, NULL, 0, NULL, 0, 0);
    assert(!prepare_screen_shown());
    prepare_screen_copy(&copy);
    assert(!copy.shown);
}
static int g_windows_run = 1;
static int windows_run(void) { return g_windows_run; }
/* The software keyboard's box: the state machine and its answer, the typing, the limits and the password; a request
   without the ImGui windows is cancelled. The ImGui dialog draws the box (imgui.c) */
static void keyboard_box(void) {
    OverlayKeyboard k = {0};
    OverlayKeyboardView v;
    char out[OVERLAY_KB_TEXT];
    u32 ticket = 0;
    overlay_keyboard_external_set(windows_run);
    assert(overlay_keyboard_take(&ticket, out, sizeof out) == -1);
    snprintf(k.text, sizeof k.text, "Ann");
    snprintf(k.header, sizeof k.header, "Your rival's name");
    snprintf(k.sub, sizeof k.sub, "Up to six letters");
    snprintf(k.guide, sizeof k.guide, "Pick a name");
    snprintf(k.ok, sizeof k.ok, "Done");
    k.min = 4;
    k.max = 6;
    k.ticket = 7;
    overlay_keyboard_show(&k);
    assert(overlay_keyboard_shown());
    assert(overlay_keyboard_view(&v) && v.ticket == 7 && v.units == 3 && !v.password && !v.numbers);
    assert(!strcmp(v.text, "Ann") && !strcmp(v.header, "Your rival's name"));
    /* Enter short of the least: still there, until the line changes */
    assert(overlay_keyboard_key(OVERLAY_KEY_ENTER) == OVERLAY_NONE && overlay_keyboard_shown());
    assert(overlay_keyboard_take(&ticket, out, sizeof out) == -1);
    /* typed: the controls left out, up to the most */
    assert(overlay_keyboard_apply(7, "Anni\te!x", -1));
    assert(overlay_keyboard_view(&v) && v.units == 6 && !strcmp(v.text, "Annie!"));
    /* Backspace a character at a time; one past U+FFFF is two units, and doesn't fit in one */
    assert(overlay_keyboard_key(OVERLAY_KEY_BACKSPACE) == OVERLAY_NONE);
    overlay_keyboard_key(OVERLAY_KEY_BACKSPACE);
    assert(overlay_keyboard_apply(7, "Anni\xC3\xA9\xF0\x9F\x98\x80", -1));
    assert(overlay_keyboard_view(&v) && v.units == 5 && !strcmp(v.text, "Anni\xC3\xA9"));
    overlay_keyboard_key(OVERLAY_KEY_BACKSPACE);
    assert(overlay_keyboard_apply(7, "Anni\xF0\x9F\x98\x80", -1));
    assert(overlay_keyboard_view(&v) && v.units == 6);
    overlay_keyboard_key(OVERLAY_KEY_BACKSPACE);
    assert(overlay_keyboard_view(&v) && v.units == 4 && !strcmp(v.text, "Anni"));
    /* Enter gives the line: the box goes, and its answer is taken once */
    assert(overlay_keyboard_key(OVERLAY_KEY_ENTER) == OVERLAY_KEYBOARD && !overlay_keyboard_shown());
    assert(overlay_keyboard_take(&ticket, out, sizeof out) == 0 && ticket == 7 && !strcmp(out, "Anni"));
    assert(overlay_keyboard_take(&ticket, out, sizeof out) == -1);
    /* nothing is typed into a box that doesn't show */
    assert(!overlay_keyboard_apply(7, "zz", -1));
    assert(overlay_keyboard_key(OVERLAY_KEY_ENTER) == OVERLAY_NONE && overlay_keyboard_take(&ticket, out, 8) == -1);
    /* Esc cancels */
    k.ticket = 8;
    overlay_keyboard_show(&k);
    assert(overlay_keyboard_key(OVERLAY_KEY_CANCEL) == OVERLAY_KEYBOARD);
    assert(overlay_keyboard_take(&ticket, out, sizeof out) == 1 && ticket == 8);
    /* the window's answer: the line and then the key, only for the box's own ticket */
    k.ticket = 9;
    snprintf(k.text, sizeof k.text, "Bo");
    overlay_keyboard_show(&k);
    assert(!overlay_keyboard_apply(8, "X", -1) && overlay_keyboard_shown());
    assert(overlay_keyboard_apply(9, "Bob", -1) && overlay_keyboard_view(&v) && !strcmp(v.text, "Bob"));
    assert(overlay_keyboard_apply(9, NULL, OVERLAY_KEY_CANCEL) && !overlay_keyboard_shown());
    assert(overlay_keyboard_take(&ticket, out, sizeof out) == 1 && ticket == 9);
    /* a password shows its kind; the game's hide keeps another box and hides its own unanswered */
    snprintf(k.text, sizeof k.text, "abc");
    k.password = 1;
    k.ticket = 10;
    overlay_keyboard_show(&k);
    assert(overlay_keyboard_view(&v) && v.password && !strcmp(v.text, "abc"));
    overlay_keyboard_hide(99);
    assert(overlay_keyboard_shown());
    overlay_keyboard_hide(10);
    assert(!overlay_keyboard_shown() && overlay_keyboard_take(&ticket, out, sizeof out) == -1);
    /* no window to draw the box: the request is cancelled with one log line */
    g_windows_run = 0;
    k.password = 0;
    k.ticket = 11;
    overlay_keyboard_show(&k);
    assert(!overlay_keyboard_shown());
    assert(overlay_keyboard_take(&ticket, out, sizeof out) == 1 && ticket == 11);
    g_windows_run = 1;
}
int main(void) {
    int x, y, sc;
    prepare_screen();
    /* letters half the screen's height at most, in whole steps, in the middle: a phone held wide, a small window. The
       tallest dialog sets the scale, and the width is three quarters of the picture, between 40 and 72 columns */
    overlay_place(SW, SH, &px, &py, &s);
    C = overlay_cols(SW, s);
    assert(s == 2 && C == OVERLAY_COLS_MAX && px == (SW - C * 16) / 2 && py == (SH - 16 * s) / 2);
    assert(overlay_cols(1280, 2) == 60 && overlay_cols(500, 1) == 46 && overlay_cols(400, 1) == OVERLAY_COLS &&
           overlay_cols(3840, 4) == OVERLAY_COLS_MAX);
    overlay_place(500, 152, &x, &y, &sc);
    assert(sc == 1 && x == (500 - 46 * 8) / 2 && y == (152 - 16 * sc) / 2);
    /* a phone's display scale: the Poco F8 (408 dpi, 2510x1156) and the Pixel 9 (420 dpi) at 3x, where half the
       picture gave 2x; a 4K picture at 100% keeps the 4x half of it gives */
    overlay_set_display_scale(408.0f / 160);
    overlay_place(2510, 1156, &x, &y, &sc);
    assert(sc == 3);
    overlay_set_display_scale(420.0f / 160);
    overlay_place(SW, SH, &x, &y, &sc);
    assert(sc == 3);
    overlay_set_display_scale(1.0f);
    overlay_place(3840, 2160, &x, &y, &sc);
    assert(sc == 4);

    /* the toast's copy, which the engine ImGui snackbar draws (toast_view.cpp): its line and the time since it started
       and left, until its 3000 ms are up; not shown for an empty line */
    {
        SnxOverlayToastCopy t;
        overlay_toast("Saved to slot 2", 1000);
        assert(overlay_toasting(1000));
        overlay_toast_copy(&t, 1000);
        assert(t.shown && !strcmp(t.text, "Saved to slot 2"));
        assert(t.since_ms == 0 && t.left_ms == SNX_OVERLAY_TOAST_MS);
        overlay_toast_copy(&t, 1000 + 1000ull * 1000000u);
        assert(t.shown && t.since_ms == 1000 && t.left_ms == SNX_OVERLAY_TOAST_MS - 1000);
        assert(!overlay_toasting(1000 + (u64)SNX_OVERLAY_TOAST_MS * 1000000u));
        overlay_toast_copy(&t, 1000 + (u64)SNX_OVERLAY_TOAST_MS * 1000000u);
        assert(!t.shown);
        overlay_toast_copy(&t, 1000 + (u64)SNX_OVERLAY_TOAST_MS * 1000000u + 1000000u);
        assert(!t.shown);
        overlay_toast("", 0);
        overlay_toast_copy(&t, 0);
        assert(!t.shown && !t.text[0]);
    }

    {
        char url[256];
        assert(fatal_log_url("/tmp/a b#c%?.log", url, sizeof url));
        assert(!strcmp(url, "file:///tmp/a%20b%23c%25%3F.log"));
        assert(fatal_log_url("C:\\games\\a b.log", url, sizeof url));
        assert(!strcmp(url, "file:///C:/games/a%20b.log"));
        assert(fatal_log_url("\\\\server\\share\\a.log", url, sizeof url));
        assert(!strcmp(url, "file://server/share/a.log"));
        assert(fatal_log_url("/tmp/caf\xC3\xA9\\x.log", url, sizeof url));
        assert(!strcmp(url, "file:///tmp/caf%C3%A9%5Cx.log"));
        assert(!fatal_log_url("relative.log", url, sizeof url) && !*url);
        assert(!fatal_log_url("https://example.org", url, sizeof url) && !*url);
        assert(!fatal_log_url("/tmp/a.log", url, 8) && !*url);
        assert(!fatal_log_url(NULL, url, sizeof url) && !*url);
        assert(!fatal_log_url("", url, sizeof url) && !*url);
        assert(!fatal_log_url("/tmp/a.log", NULL, 0));
    }
    keyboard_box();
    puts("overlay: placing, the toast and the keyboard's box passed");
    return 0;
}
