/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Test faults of snx_run_stage (common/utilities/process.c): each host fault gives its result and error line, leaves
   no child behind, and a clear stage then runs */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "common/utilities/common.h"
#include "common/utilities/exit_codes.h"
#include "common/utilities/progress.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#define STREAM_SIZE 8192
#define CHECK(e)                                                                                                       \
    do {                                                                                                               \
        if (!(e)) {                                                                                                    \
            fprintf(stderr, "stage_faults.c:%d: check failed: %s\n", __LINE__, #e);                                    \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)

typedef struct {
#ifdef _WIN32
    HANDLE read_end, write_end;
#else
    int read_end, write_end;
#endif
} Pipe;

static char* g_exe;

static Pipe make_pipe(void) {
    Pipe p;
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    CHECK(CreatePipe(&p.read_end, &p.write_end, &sa, 0));
    CHECK(SetHandleInformation(p.read_end, HANDLE_FLAG_INHERIT, 0));
#else
    int fds[2];
    CHECK(pipe(fds) == 0);
    p.read_end = fds[0];
    p.write_end = fds[1];
#endif
    return p;
}

static void close_write(Pipe* p) {
#ifdef _WIN32
    CHECK(CloseHandle(p->write_end));
#else
    CHECK(close(p->write_end) == 0);
#endif
}

static void close_read(Pipe* p) {
#ifdef _WIN32
    CHECK(CloseHandle(p->read_end));
#else
    CHECK(close(p->read_end) == 0);
#endif
}

static void write_handle_text(const Pipe* p, char* out, size_t size) {
#ifdef _WIN32
    CHECK(snprintf(out, size, "%llu", (unsigned long long)(uintptr_t)p->write_end) > 0);
#else
    CHECK(snprintf(out, size, "%d", p->write_end) > 0);
#endif
}

static void child_write(const char* handle_text) {
#ifdef _WIN32
    HANDLE handle = (HANDLE)(uintptr_t)strtoull(handle_text, NULL, 10);
    DWORD written = 0;
    WriteFile(handle, "x", 1, &written, NULL);
#else
    int fd = (int)strtol(handle_text, NULL, 10);
    ssize_t written = write(fd, "x", 1);
    (void)written;
#endif
}

static int run_child(const char* mode, const char* handle) {
    if (!strcmp(mode, "ok")) return 0;
    if (!strcmp(mode, "start")) {
        child_write(handle);
        return 0;
    }
    if (!strcmp(mode, "sleep")) {
#ifdef _WIN32
        Sleep(30000);
#else
        sleep(30);
#endif
        child_write(handle);
        return 0;
    }
    return 2;
}

static void read_stream(FILE* out, char* text, size_t size) {
    long length;
    size_t got;
    fflush(out);
    CHECK(!fseek(out, 0, SEEK_END));
    length = ftell(out);
    CHECK(length >= 0 && (size_t)length < size);
    CHECK(!fseek(out, 0, SEEK_SET));
    got = fread(text, 1, size - 1, out);
    CHECK(got == (size_t)length);
    text[got] = 0;
}

static size_t pipe_bytes(Pipe* p) {
    char buf[64];
    size_t total = 0;
    for (;;) {
#ifdef _WIN32
        DWORD got = 0;
        if (!ReadFile(p->read_end, buf, (DWORD)sizeof buf, &got, NULL) || got == 0) break;
        total += (size_t)got;
#else
        ssize_t got = read(p->read_end, buf, sizeof buf);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        total += (size_t)got;
#endif
    }
    return total;
}

/* one fault: its result and error line, no byte from the child, then a clean stage */
static void run_fault(int fault, int expected_rc, int expected_result, const char* cause, const char* mode,
                      int wait_fault) {
    static const char stage[] = "Probe";
    Pipe p;
    const char* args[5];
    char handle[32], prefix[160], text[STREAM_SIZE];
    FILE* out;
    char *line, *end, *found;
    int rc = -1, child_result = -1;
    size_t bytes;
    p = make_pipe();
    write_handle_text(&p, handle, sizeof handle);
    args[0] = g_exe;
    args[1] = "--child";
    args[2] = mode;
    args[3] = handle;
    args[4] = NULL;
    out = tmpfile();
    CHECK(out != NULL);
    snx_progress_test_attach(out, SNX_PROGRESS_JSONL);
    snx_progress_stage_name(stage);
    snx_stage_test_fault(fault);
    rc = snx_run_stage(args, NULL, stage, &child_result);
    snx_progress_finish(rc);
    snx_progress_test_attach(NULL, SNX_PROGRESS_OFF);
    read_stream(out, text, sizeof text);
    fclose(out);
    CHECK(rc == expected_rc);
    CHECK(child_result == expected_result);
    snprintf(prefix, sizeof prefix, "{\"v\":1,\"stage\":\"%s\",\"event\":\"error\",\"message\":\"", stage);
    line = strstr(text, prefix);
    CHECK(line != NULL);
    end = strchr(line, '\n');
    CHECK(end != NULL);
    found = strstr(line, cause);
    CHECK(found != NULL && found < end);
    close_write(&p);
#ifndef _WIN32
    if (wait_fault) {
        int status = 0;
        pid_t child;
        do { child = waitpid(-1, &status, 0); } while (child < 0 && errno == EINTR);
        CHECK(child > 0);
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    }
#else
    (void)wait_fault;
#endif
    bytes = pipe_bytes(&p);
    CHECK(bytes == 0);
    close_read(&p);
    {
        const char* clean[5];
        int clean_rc, clean_result = -1;
        clean[0] = g_exe;
        clean[1] = "--child";
        clean[2] = "ok";
        clean[3] = "0";
        clean[4] = NULL;
        clean_rc = snx_run_stage(clean, NULL, stage, &clean_result);
        CHECK(clean_rc == 0);
        CHECK(clean_result == SNX_CHILD_EXITED_OK);
    }
}

int main(int argc, char** argv) {
    if (argc == 4 && !strcmp(argv[1], "--child")) return run_child(argv[2], argv[3]);
    g_exe = snx_executable(argv[0]);
    CHECK(g_exe != NULL);
    run_fault(SNX_STAGE_FAULT_SPAWN, SNX_EXIT_INTERNAL, SNX_CHILD_NOT_STARTED,
#ifdef _WIN32
              "Windows error 8)",
#else
              strerror(EAGAIN),
#endif
              "start", 0);
    run_fault(SNX_STAGE_FAULT_WAIT, SNX_EXIT_INTERNAL, SNX_CHILD_NOT_STARTED,
#ifdef _WIN32
              "Windows error 6)",
#else
              strerror(ECHILD),
#endif
              "sleep", 1);
#ifdef _WIN32
    run_fault(SNX_STAGE_FAULT_ASSIGN, SNX_EXIT_INTERNAL, SNX_CHILD_NOT_STARTED, "Windows error 5)", "start", 0);
    run_fault(SNX_STAGE_FAULT_RESUME, SNX_EXIT_INTERNAL, SNX_CHILD_NOT_STARTED, "Windows error 5)", "start", 0);
    run_fault(SNX_STAGE_FAULT_INTERRUPT, SNX_EXIT_INTERRUPT, SNX_CHILD_INTERRUPTED, "interrupted", "sleep", 0);
    {
        const char* missing[2] = {"snx-no-such-program-for-wait-fault", NULL};
        const char* clean[5];
        int rc, result = -1;
        snx_stage_test_fault(SNX_STAGE_FAULT_WAIT);
        rc = snx_run_stage(missing, NULL, "Probe", &result);
        CHECK(rc == SNX_EXIT_INTERNAL);
        CHECK(result == SNX_CHILD_NOT_STARTED);
        clean[0] = g_exe;
        clean[1] = "--child";
        clean[2] = "ok";
        clean[3] = "0";
        clean[4] = NULL;
        result = -1;
        rc = snx_run_stage(clean, NULL, "Probe", &result);
        CHECK(rc == 0);
        CHECK(result == SNX_CHILD_EXITED_OK);
    }
#endif
    free(g_exe);
    printf("Stage faults passed\n");
    return 0;
}
