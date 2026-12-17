/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* What the screen of a fatal error says (backend/sdl3.c draws it in the game's window): what the error means, for the
   errors a player can act on or report */
#ifndef SNX_FATAL_SCREEN_H
#define SNX_FATAL_SCREEN_H
#include <stddef.h>

/* what msg (the text fatal() logged) means, in a sentence; NULL for an error with no known cause */
const char* fatal_hint(const char* msg);
/* An absolute desktop log path as a file URI, with reserved and UTF-8 bytes
   percent encoded. Returns 0, leaving an empty string, if it will not fit or
   the path is relative. Windows drive and UNC paths use forward slashes. */
int fatal_log_url(const char* path, char* out, size_t size);
/* Share Log's file, as the launcher's: the build, the error and the game's log (its last 4 MiB, or a line saying it is
   missing), written to scarletnx.log in folder. Its path in saved; 0 when written */
int fatal_share_log(const char* folder, const char* build, const char* msg, const char* game_log, char* saved,
                    size_t size);
#endif
