/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The stage child's end rule (common/utilities/process.c): the result and the exit code of each way a child ends. */
#include "common/utilities/progress.h"
#include <stdio.h>
#include <stdlib.h>

static void child_end(int kind, unsigned code, int parent_signal, int expected_result, int expected_rc) {
    int rc = -1;
    int result = snx_child_end(kind, code, parent_signal, &rc);
    if (result != expected_result || rc != expected_rc) {
        fprintf(stderr, "child_end: kind %d code %u parent_signal %d: got result %d rc %d, expected %d and %d\n",
                kind, code, parent_signal, result, rc, expected_result, expected_rc);
        exit(1);
    }
}
static void child_end_null(int kind, unsigned code, int parent_signal, int expected_result) {
    int result = snx_child_end(kind, code, parent_signal, NULL);
    if (result != expected_result) {
        fprintf(stderr, "child_end: kind %d code %u parent_signal %d with rc NULL: got result %d, expected %d\n", kind,
                code, parent_signal, result, expected_result);
        exit(1);
    }
}

int main(void) {
    /* 1a: a child that exited by itself keeps its own code, also after an interrupt of the parent */
    child_end(SNX_CHILD_END_EXITED, 0, 0, SNX_CHILD_EXITED_OK, 0);
    child_end(SNX_CHILD_END_EXITED, 0, 1, SNX_CHILD_EXITED_OK, 0);
    child_end(SNX_CHILD_END_EXITED, 7, 0, SNX_CHILD_EXITED_ERROR, 7);
    child_end(SNX_CHILD_END_EXITED, 7, 1, SNX_CHILD_EXITED_ERROR, 7);
    /* 1b and 1c: a POSIX signal with a parent signal gives 128 + the parent's signal, and without it 128 + the child's */
    child_end(SNX_CHILD_END_SIGNALED, 15, 0, SNX_CHILD_SIGNALED, 143);
    child_end(SNX_CHILD_END_SIGNALED, 15, 2, SNX_CHILD_INTERRUPTED, 130);
    child_end(SNX_CHILD_END_SIGNALED, 15, 15, SNX_CHILD_INTERRUPTED, 143);
    child_end(SNX_CHILD_END_SIGNALED, 9, 15, SNX_CHILD_INTERRUPTED, 143);
    /* Windows: 0 to 255 is the child's own code, STATUS_CONTROL_C_EXIT is an interrupt, another above 255 a crash */
    child_end(SNX_CHILD_END_WINDOWS, 0, 0, SNX_CHILD_EXITED_OK, 0);
    child_end(SNX_CHILD_END_WINDOWS, 0xC000013Aul, 0, SNX_CHILD_INTERRUPTED, 130);
    child_end(SNX_CHILD_END_WINDOWS, 0xC000013Aul, 1, SNX_CHILD_INTERRUPTED, 130);
    child_end(SNX_CHILD_END_WINDOWS, 0xC0000005ul, 0, SNX_CHILD_SIGNALED, 6);
    child_end(SNX_CHILD_END_WINDOWS, 255, 0, SNX_CHILD_EXITED_ERROR, 255);
    child_end(SNX_CHILD_END_WINDOWS, 256, 0, SNX_CHILD_SIGNALED, 6);
    /* the parent signal changes nothing for a Windows child */
    child_end(SNX_CHILD_END_WINDOWS, 0, 1, SNX_CHILD_EXITED_OK, 0);
    child_end(SNX_CHILD_END_WINDOWS, 7, 1, SNX_CHILD_EXITED_ERROR, 7);
    child_end(SNX_CHILD_END_WINDOWS, 0xC0000005ul, 1, SNX_CHILD_SIGNALED, 6);
    /* rc may be NULL for each kind */
    child_end_null(SNX_CHILD_END_EXITED, 0, 0, SNX_CHILD_EXITED_OK);
    child_end_null(SNX_CHILD_END_SIGNALED, 15, 0, SNX_CHILD_SIGNALED);
    child_end_null(SNX_CHILD_END_WINDOWS, 0, 0, SNX_CHILD_EXITED_OK);
    printf("Child end: 20 checks passed\n");
    return 0;
}
