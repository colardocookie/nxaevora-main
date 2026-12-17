/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* What a fatal error's box says (runtime/platform/fatal_screen.c): the hint for each known error and Share Log's
   file */
#include "nx/runtime/platform/fatal_screen.h"
#include "common/utilities/common.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    assert(strstr(fatal_hint("vulkan: the GPU device was lost (driver reset or crash)"), "driver reset it"));
    assert(strstr(fatal_hint("Unsupported instruction 0x1ee0f800 at 0x80021c4"), "does not translate"));
    assert(strstr(fatal_hint("Vulkan could not start (see the log). NXAevora Engine needs a GPU and driver with Vulkan 1.3."),
                  "Vulkan 1.3"));
    assert(strstr(fatal_hint("kernel: out of memory mapping 0x10000000 bytes"), "ran out of memory"));
    assert(!fatal_hint("svc 0x7f is not implemented"));

    /* Share Log's file, as the launcher's: the build, the error and the game's log, its last 4 MiB of a bigger one; a
       log not there yet says so, and a folder that cannot take it fails with the path it tried */
    {
        enum { BIG = (4 << 20) + 100 };
        char *root = snx_temp_dir(NULL), *log = snx_path_join(root, "0100ABCD12345000.log"), saved[1024], *big;
        char* text;
        size_t n = 0;
        assert(root && log && !snx_write_file(log, "[  0.10] svc: hello\n", 20));
        assert(!fatal_share_log(root, "NXAevora Engine main abc1234 (clang 23, Linux x86_64)",
                                "Unsupported instruction e78f1000", log, saved, sizeof saved));
        text = (char*)snx_read_file(saved, &n);
        assert(text && strstr(saved, "scarletnx.log") && !strncmp(text, "NXAevora Engine main abc1234", 28));
        assert(strstr(text, "\nMessage: Unsupported instruction e78f1000\n") && strstr(text, log) &&
               strstr(text, "svc: hello"));
        free(text);
        assert(!snx_remove_tree(log));
        assert(!fatal_share_log(root, "build", "message", log, saved, sizeof saved));
        text = (char*)snx_read_file(saved, &n);
        assert(text && strstr(text, "(not written yet)"));
        free(text);
        big = (char*)malloc(BIG);
        assert(big);
        memset(big, 'a', BIG);
        memcpy(big + BIG - 4, "end\n", 4);
        big[99] = 'b'; /* the head that goes */
        assert(!snx_write_file(log, big, BIG));
        assert(!fatal_share_log(root, "build", "message", log, saved, sizeof saved));
        text = (char*)snx_read_file(saved, &n);
        /* the log's own part, after its header: the header names the log's path, which may hold a 'b' */
        assert(text && n < (size_t)(4 << 20) + 1000 && n >= (size_t)(4 << 20) && strstr(text, "end\n") &&
               strstr(text, " ==\n") && !strchr(strstr(text, " ==\n"), 'b'));
        free(text);
        free(big);
        free(log);
        log = snx_path_join(root, "no/such/folder");
        text = snx_path_join("no", "such/folder"); /* in the system's separators, as the folder said is */
        assert(fatal_share_log(log, "build", "message", NULL, saved, sizeof saved) && strstr(saved, text));
        assert(fatal_share_log(NULL, "build", "message", NULL, saved, sizeof saved));
        free(text);
        free(log);
        assert(!snx_remove_tree(root));
        free(root);
    }
    puts("fatal screen: hints and Share Log's file");
    return 0;
}
