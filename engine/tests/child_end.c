/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The stage child's end rule (common/utilities/process.c): the result and the exit code of each way a child ends. */
#include "common/utilities/progress.h"
#include <stdio.h>
#include <stdlib.h>

static void child_end(int kind, unsigned code, int interrupted, int expected_result, int expected_rc) {
    int rc = -1;
    int result = snx_child_end(kind, code, interrupted, &rc);
    if (result != expected_result || rc != expected_rc) {
        fprintf(stderr, "child_end: kind %d code %u interrupted %d: got result %d rc %d, expected %d and %d\n",
                kind, code, interrupted, result, rc, expected_result, expected_rc);
        exit(1);
    }
}

int main(void) {
    /* 1a: a child that exited by itself keeps its own code, also after an interrupt of the parent */
    child_end(SNX_CHILD_END_EXITED, 0, 0, SNX_CHILD_EXITED_OK, 0);
    child_end(SNX_CHILD_END_EXITED, 0, 1, SNX_CHILD_EXITED_OK, 0);
    child_end(SNX_CHILD_END_EXITED, 7, 0, SNX_CHILD_EXITED_ERROR, 7);
    child_end(SNX_CHILD_END_EXITED, 7, 1, SNX_CHILD_EXITED_ERROR, 7);
    /* 1b and 1c: a POSIX signal with the parent's flag is an interrupt, and without it 128 + the signal */
    child_end(SNX_CHILD_END_SIGNALED, 15, 0, SNX_CHILD_SIGNALED, 143);
    child_end(SNX_CHILD_END_SIGNALED, 15, 1, SNX_CHILD_INTERRUPTED, 130);
    /* Windows: 0 to 255 is the child's own code, STATUS_CONTROL_C_EXIT is an interrupt, another above 255 a crash */
    child_end(SNX_CHILD_END_WINDOWS, 0, 0, SNX_CHILD_EXITED_OK, 0);
    child_end(SNX_CHILD_END_WINDOWS, 0xC000013Aul, 0, SNX_CHILD_INTERRUPTED, 130);
    child_end(SNX_CHILD_END_WINDOWS, 0xC000013Aul, 1, SNX_CHILD_INTERRUPTED, 130);
    child_end(SNX_CHILD_END_WINDOWS, 0xC0000005ul, 0, SNX_CHILD_SIGNALED, 6);
    child_end(SNX_CHILD_END_WINDOWS, 255, 0, SNX_CHILD_EXITED_ERROR, 255);
    child_end(SNX_CHILD_END_WINDOWS, 256, 0, SNX_CHILD_SIGNALED, 6);
    printf("Child end: 12 checks passed\n");
    return 0;
}
