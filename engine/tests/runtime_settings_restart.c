/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The .ini's reload (src/nx/runtime/options.c): a startup setting that the file changes is noted for the next start,
   the note stays while the file keeps that value, and the note goes when the file gives the value in effect again.
   The test carries its own stub of the runtime's outside calls, so the review needs no second test file. */
#include "common/utilities/common.h"
#include "nx/hle/services/services.h"
#include "nx/memory/mem.h"
#include "nx/runtime/ini.h"
#include "nx/runtime/loader.h"
#include "nx/runtime/main.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/backend.h"
#include "nx/runtime/platform/hud.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"
#include "nx/runtime/platform/unattended.h"
#include "nx/runtime/startup.h"
#include "snx_settings.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The runtime's sections for the test: two startup rows (a text and an int) and one row read at any time */
static char g_start_text[64];
static int g_start_int;
static char g_plain_text[64];
static const IniOpt g_test_table[] = {
    {"start_text", "one", NULL, INI_TEXT, INI_STARTUP, g_start_text, 0, 0, NULL, NULL, NULL, 0, 0, sizeof g_start_text,
     NULL},
    {"start_int", "1", NULL, INI_INT, INI_STARTUP, &g_start_int, 0, 100, NULL, NULL, NULL, 0, 0, 0, NULL},
    {"plain_text", NULL, NULL, INI_TEXT, 0, g_plain_text, 0, 0, NULL, NULL, NULL, 0, 0, sizeof g_plain_text, NULL},
    {NULL, NULL, NULL, 0, 0, NULL, 0, 0, NULL, NULL, NULL, 0, 0, 0, NULL},
};
const IniSection g_ini_sections[] = {
    {"Test", 1, {g_test_table, NULL, NULL}, {NULL, NULL, NULL}},
};
const int g_ini_sections_count = 1;
const IniOpt g_debug_ini[] = {{NULL, NULL, NULL, 0, 0, NULL, 0, 0, NULL, NULL, NULL, 0, 0, 0, NULL}};

/* the log of a phase, cleared between phases */
char g_test_log[16384];
size_t g_test_log_len;

u64 g_heap_max;
MemLayout g_layout;
const SnxModule* g_mod;
char g_exename[256] = "settings-test";
int g_opt_gdb, g_opt_gdb_stop;

int set_language_count(void) { return 1; }
int unattended_known(const char* k) {
    (void)k;
    return 0;
}
int backend_ini(const char* k, const char* v) {
    (void)k;
    (void)v;
    return 0;
}
int hud_debug_set(const char* text) {
    (void)text;
    return 0;
}
int plat_replace_file(const char* tmp, const char* dst) { return snx_replace(tmp, dst); }
void pm_lock(PMutex* m) { (void)m; }
void pm_unlock(PMutex* m) { (void)m; }

/* every level, so that the test reads a LOG line as well as a warning */
void logf_(int lvl, const char* fmt, ...) {
    va_list ap;
    int n;
    size_t room = sizeof g_test_log - g_test_log_len;
    (void)lvl;
    if (!room) return;
    va_start(ap, fmt);
    n = vsnprintf(g_test_log + g_test_log_len, room, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= room) n = (int)room - 1;
    g_test_log_len += (size_t)n;
}

void fatal(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static void log_clear(void) {
    g_test_log[0] = 0;
    g_test_log_len = 0;
}
static void put(const char* path, const char* text) {
    assert(!snx_write_file(path, text, strlen(text)));
}
static int count_text(const char* text, const char* part) {
    int count = 0;
    size_t n = strlen(part);
    while ((text = strstr(text, part)) != NULL) {
        count++;
        text += n;
    }
    return count;
}
/* the note for key is expected, with that value */
static void restart_is(const char* key, const char* expected) {
    char out[64];
    assert(options_restart_value(key, out, sizeof out));
    assert(!strcmp(out, expected));
}
/* key has no note */
static void restart_none(const char* key) {
    char out[64];
    assert(!options_restart_value(key, out, sizeof out));
}

int main(void) {
    char* root = snx_temp_dir(NULL);
    char* path;
    assert(root);
    path = snx_path_join(root, "game.ini");
    assert(path);

    /* the run's start: the file's values take effect */
    put(path, "start_text=one\nstart_int=1\nplain_text=keep\n");
    ini_open(path);
    assert(!strcmp(g_start_text, "one"));
    assert(g_start_int == 1);
    assert(!strcmp(g_plain_text, "keep"));
    restart_none("start_text");

    /* a reload gives both startup keys a new value: a note for each, and the values in effect do not change */
    log_clear();
    put(path, "start_text=two\nstart_int=2\nplain_text=keep\n");
    ini_poll(0);
    ini_poll(0);
    assert(!strcmp(g_start_text, "one"));
    assert(g_start_int == 1);
    restart_is("start_text", "two");
    restart_is("start_int", "2");
    assert(count_text(g_test_log, "settings: start_text=two was read from the file; it takes effect at the next start") ==
           1);
    assert(count_text(g_test_log, "settings: start_int=2 was read from the file; it takes effect at the next start") ==
           1);

    /* a later reload that changes another key keeps the notes and adds no line for the startup keys */
    log_clear();
    put(path, "start_text=two\nstart_int=2\nplain_text=keep\nother_key=x\n");
    ini_poll(0);
    ini_poll(0);
    restart_is("start_text", "two");
    restart_is("start_int", "2");
    assert(count_text(g_test_log, "was read from the file") == 0);

    /* the file gives the values in effect again: the notes go */
    log_clear();
    put(path, "start_text=one\nstart_int=1\nplain_text=keep\n");
    ini_poll(0);
    ini_poll(0);
    restart_none("start_text");
    restart_none("start_int");
    assert(count_text(g_test_log, "was read from the file") == 0);

    /* a non-startup key changes: it is applied now and has no note */
    log_clear();
    put(path, "start_text=one\nstart_int=1\nplain_text=changed\n");
    ini_poll(0);
    ini_poll(0);
    assert(!strcmp(g_plain_text, "changed"));
    restart_none("plain_text");
    assert(count_text(g_test_log, "was read from the file") == 0);

    /* the command line holds the key: the file's value is hidden, so no note */
    ini_override("start_text", "cli");
    log_clear();
    put(path, "start_text=three\nstart_int=1\nplain_text=changed\n");
    ini_poll(0);
    ini_poll(0);
    assert(!strcmp(g_start_text, "one"));
    restart_none("start_text");
    assert(count_text(g_test_log, "was read from the file") == 0);

    free(path);
    assert(!snx_remove_tree(root));
    free(root);
    puts("runtime_settings_restart passed");
    return 0;
}
