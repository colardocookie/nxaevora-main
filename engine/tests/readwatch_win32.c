/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The read probe on real Windows pages (vk/readwatch.c with its real handler, arm and step): the write watch over
   a guarded page, a read inside a watch, a runtime memcpy over three pages, and the shared single step. */
#include "nx/gpu/vk/readwatch.h"
#include "nx/runtime/platform/log.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

/* the guest memory the test gives to the real backend and handler */
unsigned char* g_readwatch_test_mem;
uint64_t g_readwatch_test_size;
__thread int g_readwatch_test_guest;

#define TEST_GUEST_PAGES 16u
#define TEST_GUEST_SIZE (TEST_GUEST_PAGES * READWATCH_PAGE_SIZE)

#define CAPTURE_SIZE 16384u
static char g_capture[CAPTURE_SIZE];
static size_t g_capture_len;

void logf_(int level, const char* fmt, ...) {
    (void)level;
    va_list ap;
    va_start(ap, fmt);
    if (g_capture_len < CAPTURE_SIZE - 1) {
        const int n = vsnprintf(g_capture + g_capture_len, CAPTURE_SIZE - g_capture_len, fmt, ap);
        if (n > 0) {
            const size_t add = (size_t)n;
            const size_t room = CAPTURE_SIZE - 1 - g_capture_len;
            g_capture_len += add < room ? add : room;
        }
    }
    va_end(ap);
}
void fatal(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    exit(2);
}

static int failures;
static void check(int ok, const char* what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}
static ReadWatchCounts get_counts(void) {
    ReadWatchCounts c;
    readwatch_counts(&c);
    return c;
}
static void capture_reset(void) {
    g_capture[0] = 0;
    g_capture_len = 0;
}
static int page_guarded(const void* addr) {
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(addr, &mbi, sizeof mbi) != sizeof mbi) return 0;
    return (mbi.Protect & PAGE_GUARD) != 0;
}
static ULONG_PTR scan_writes(void** pages, ULONG_PTR cap) {
    ULONG_PTR n = cap;
    ULONG gran = READWATCH_PAGE_SIZE;
    if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, g_readwatch_test_mem, (SIZE_T)g_readwatch_test_size, pages, &n, &gran) !=
        0)
        return (ULONG_PTR)-1;
    return n;
}
static uint64_t read_eflags(void) {
    uint64_t flags = 0;
    __asm__ volatile("pushfq\n\tpopq %0" : "=r"(flags));
    return flags;
}
static void module_base_name(char* out, size_t cap) {
    char path[1024];
    const DWORD n = GetModuleFileNameA(NULL, path, (DWORD)(sizeof path / sizeof path[0]));
    if (!n || cap < 1) {
        if (cap) out[0] = 0;
        return;
    }
    DWORD i = n;
    while (i > 0 && path[i - 1] != '\\' && path[i - 1] != '/') i--;
    size_t len = strlen(path + i);
    if (len >= cap) len = cap - 1;
    memcpy(out, path + i, len);
    out[len] = 0;
}

typedef struct ReadJob {
    const unsigned char* src;
    unsigned char* dst;
    size_t size;
} ReadJob;
static DWORD WINAPI runtime_reader(LPVOID arg) {
    ReadJob* const job = (ReadJob*)arg;
    g_readwatch_test_guest = 0;
    memcpy(job->dst, job->src, job->size);
    return 0;
}
static DWORD WINAPI runtime_writer(LPVOID arg) {
    ReadJob* const job = (ReadJob*)arg;
    g_readwatch_test_guest = 0;
    memcpy(job->dst, job->src, job->size);
    return 0;
}
static int in_main_image(uint64_t rip) {
    HMODULE module = GetModuleHandleW(NULL);
    if (!module) return 0;
    const unsigned char* base = (const unsigned char*)(uintptr_t)module;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return 0;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    const uint64_t start = (uint64_t)(uintptr_t)base;
    return rip >= start && rip < start + nt->OptionalHeader.SizeOfImage;
}

int main(void) {
    g_readwatch_test_guest = 1;
    g_readwatch_test_size = TEST_GUEST_SIZE;
    unsigned char* const base = (unsigned char*)VirtualAlloc(NULL, TEST_GUEST_SIZE,
                                                              MEM_RESERVE | MEM_WRITE_WATCH, PAGE_NOACCESS);
    check(base != NULL, "W: the guest reservation exists");
    if (!base) return 1;
    if (VirtualAlloc(base, TEST_GUEST_SIZE, MEM_COMMIT, PAGE_READWRITE) != base) {
        check(0, "W: the guest pages commit");
        return 1;
    }
    g_readwatch_test_mem = base;
    readwatch_start(1);
    check(g_readwatch_on == 1, "W: the probe is on");

    /* W1: a write to a guarded page arrives and GetWriteWatch reports it; arming and disarming reports nothing */
    {
        void* pages[64];
        readwatch_reset();
        capture_reset();
        (void)scan_writes(pages, 64);
        ReadWatchSpan s = {0x0000ull, 0x1000ull};
        readwatch_hold(&s, 1);
        check(page_guarded(base), "W1: the first page has PAGE_GUARD");
        volatile unsigned char* const p = base + 0x100;
        *p = 0x5A;
        check(base[0x100] == 0x5A, "W1: the written value arrives");
        ULONG_PTR n = scan_writes(pages, 64);
        int reported = 0;
        for (ULONG_PTR i = 0; i < n && i < 64; i++)
            if ((uintptr_t)pages[i] == (uintptr_t)base) reported = 1;
        check(n != (ULONG_PTR)-1 && reported, "W1: GetWriteWatch reports the written guarded page");
        readwatch_unmap(NULL, 0);
        (void)scan_writes(pages, 64);
        ReadWatchSpan s1 = {0x1000ull, 0x1000ull};
        readwatch_hold(&s1, 1);
        check(page_guarded(base + 0x1000), "W1: the second page is guarded");
        readwatch_unmap(NULL, 0);
        check(!page_guarded(base + 0x1000), "W1: the second page is unguarded without a write");
        n = scan_writes(pages, 64);
        check(n == 0, "W1: arm and unguard with no write is not reported");
    }

    /* W1b: a watch on part of a page; a write outside the watch steps and re-guards the page, and is reported */
    {
        void* pages[64];
        readwatch_reset();
        capture_reset();
        (void)scan_writes(pages, 64);
        ReadWatchSpan s = {0x1000ull, 0x100ull};
        readwatch_hold(&s, 1);
        check(page_guarded(base + 0x1000), "W1b: the page with a part watch is guarded");
        volatile unsigned char* const p = base + 0x1800;
        *p = 0xA5;
        check(base[0x1800] == 0xA5, "W1b: the write outside the watch arrives");
        check(page_guarded(base + 0x1000), "W1b: the step guards the page again");
        ULONG_PTR n = scan_writes(pages, 64);
        int reported = 0;
        for (ULONG_PTR i = 0; i < n && i < 64; i++)
            if ((uintptr_t)pages[i] == (uintptr_t)(base + 0x1000)) reported = 1;
        check(n != (ULONG_PTR)-1 && reported, "W1b: GetWriteWatch reports the page written outside the watch");
        readwatch_unmap(NULL, 0);
    }

    /* W1c: a write to an open page is still reported after a later hold guards the page */
    {
        void* pages[64];
        readwatch_reset();
        capture_reset();
        (void)scan_writes(pages, 64);
        ReadWatchSpan s = {0x3000ull, 0x1000ull};
        volatile unsigned char* const p = base + 0x3000;
        *p = 0x3C;
        check(base[0x3000] == 0x3C, "W1c: the write to the open page arrives");
        readwatch_hold(&s, 1);
        check(page_guarded(base + 0x3000), "W1c: the hold guards the page");
        ULONG_PTR n = scan_writes(pages, 64);
        int reported = 0;
        for (ULONG_PTR i = 0; i < n && i < 64; i++)
            if ((uintptr_t)pages[i] == (uintptr_t)(base + 0x3000)) reported = 1;
        check(n != (ULONG_PTR)-1 && reported, "W1c: GetWriteWatch reports the page after the later hold");
        readwatch_unmap(NULL, 0);
    }

    /* W2: a read in a watch gives the correct value, counts r HELD = 1 and names this test program */
    {
        readwatch_reset();
        capture_reset();
        *(volatile unsigned char*)(base + 0x2100) = 0x7E;
        ReadWatchSpan s = {0x2000ull, 0x1000ull};
        readwatch_hold(&s, 1);
        const volatile unsigned char v = *(const volatile unsigned char*)(base + 0x2100);
        check(v == 0x7E, "W2: a read in the watch gives the correct value");
        const ReadWatchCounts c = get_counts();
        check(c.r_held == 1 && c.r_stale == 0, "W2: r HELD = 1");
        readwatch_exit();
        char exe[260];
        module_base_name(exe, sizeof exe);
        check(strstr(g_capture, "perf-read:") != NULL, "W2: the exit prints the perf-read line");
        check(strstr(g_capture, "perf-read-site:") != NULL, "W2: the exit prints a site line");
        check(strstr(g_capture, "r=1/0") != NULL, "W2: the line shows r HELD = 1");
        check(exe[0] && strstr(g_capture, exe) != NULL, "W2: the site names this test program");
        readwatch_unmap(NULL, 0);
    }

    /* W3: memcpy of three guarded pages from a runtime thread copies the bytes and counts rt */
    {
        readwatch_reset();
        unsigned char expected[3 * READWATCH_PAGE_SIZE];
        for (size_t i = 0; i < sizeof expected; i++) {
            expected[i] = (unsigned char)(i * 37u + 11u);
            base[0x4000u + i] = expected[i];
        }
        ReadWatchSpan s = {0x4000ull, 3ull * READWATCH_PAGE_SIZE};
        readwatch_hold(&s, 1);
        check(page_guarded(base + 0x4000) && page_guarded(base + 0x5000) && page_guarded(base + 0x6000),
              "W3: three pages are guarded");
        unsigned char got[3 * READWATCH_PAGE_SIZE];
        memset(got, 0, sizeof got);
        ReadJob job = {base + 0x4000, got, sizeof got};
        HANDLE th = CreateThread(NULL, 0, runtime_reader, &job, 0, NULL);
        check(th != NULL, "W3: the runtime thread starts");
        if (th) {
            const DWORD wait = WaitForSingleObject(th, 5000);
            DWORD code = 1;
            GetExitCodeThread(th, &code);
            CloseHandle(th);
            check(wait == WAIT_OBJECT_0 && code == 0, "W3: the runtime thread completes");
            check(memcmp(got, expected, sizeof got) == 0, "W3: memcpy gives the correct bytes");
        }
        const ReadWatchCounts c = get_counts();
        check(c.rt >= 1, "W3: the runtime faults count rt");
        check(c.r_held == 0 && c.w_held == 0, "W3: runtime faults count no r or w");
        readwatch_unmap(NULL, 0);
    }

    /* R-b: a runtime write fault through memcpy gives an RT blind site at a rip in this test program */
    {
        readwatch_reset();
        unsigned char src[READWATCH_PAGE_SIZE];
        for (size_t i = 0; i < sizeof src; i++) src[i] = (unsigned char)(i * 13u + 5u);
        memset(base + 0x4000, 0, sizeof src);
        ReadWatchSpan s = {0x4000ull, READWATCH_PAGE_SIZE};
        readwatch_hold(&s, 1);
        check(page_guarded(base + 0x4000), "R-b: the guest page is guarded");
        ReadJob job = {src, base + 0x4000, sizeof src};
        HANDLE th = CreateThread(NULL, 0, runtime_writer, &job, 0, NULL);
        check(th != NULL, "R-b: the runtime writer starts");
        if (th) {
            const DWORD wait = WaitForSingleObject(th, 5000);
            DWORD code = 1;
            GetExitCodeThread(th, &code);
            CloseHandle(th);
            check(wait == WAIT_OBJECT_0 && code == 0, "R-b: the runtime writer completes");
            check(memcmp(base + 0x4000, src, sizeof src) == 0, "R-b: memcpy gives the written bytes");
        }
        ReadWatchBlindSite blinds[READWATCH_BLIND_SITES];
        const unsigned n = readwatch_blind_sites(blinds, READWATCH_BLIND_SITES);
        check(n == 1 && blinds[0].cause == READWATCH_BLIND_RT && blinds[0].is_write == 1 &&
                  blinds[0].site == NULL && blinds[0].count >= 1 && in_main_image(blinds[0].rip),
              "R-b: a runtime write fault through memcpy gives an RT blind site in this test program");
        readwatch_unmap(NULL, 0);
    }

    /* W4: a shared access steps, re-guards the page and clears the trap flag */
    {
        readwatch_reset();
        ReadWatchSpan s = {0x7100ull, 0x100ull};
        readwatch_hold(&s, 1);
        check(page_guarded(base + 0x7000), "W4: the page is guarded");
        const volatile unsigned char v = *(const volatile unsigned char*)(base + 0x7000);
        (void)v;
        check(page_guarded(base + 0x7000), "W4: a shared access re-guards the page");
        check((read_eflags() & 0x100ull) == 0, "W4: the trap flag is off after the step");
        const ReadWatchCounts c = get_counts();
        check(c.shared == 1 && c.r_held == 0, "W4: the shared access counts shared, not r");
        readwatch_unmap(NULL, 0);
    }

    /* W: ReadFile into a watched page between host begin and end, with a hold of the page after begin */
    {
        readwatch_reset();
        char dir[MAX_PATH], path[MAX_PATH];
        path[0] = 0;
        HANDLE f = INVALID_HANDLE_VALUE;
        const DWORD nbytes = 128;
        unsigned char buf[128];
        for (DWORD i = 0; i < nbytes; i++) buf[i] = (unsigned char)(i * 7u + 3u);
        if (GetTempPathA(sizeof dir, dir) && GetTempFileNameA(dir, "rw", 0, path)) {
            f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD wrote = 0;
                check(WriteFile(f, buf, nbytes, &wrote, NULL) && wrote == nbytes, "W: temp file write");
                check(SetFilePointer(f, 0, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER, "W: temp file rewind");
            }
        }
        check(f != INVALID_HANDLE_VALUE, "W: temp file opens");
        ReadWatchSpan s = {0x8000ull, 0x1000ull};
        ReadWatchSpan t = {0x9900ull, 0x100ull};
        readwatch_hold(&s, 1);
        readwatch_hold(&t, 1);
        check(page_guarded(base + 0x8000), "W: watched page is guarded before ReadFile");
        const int token = readwatch_host_begin(0x8000ull, 0x1800ull, 1, "readfile");
        readwatch_hold(&s, 1); /* a hold while the host span is active must not arm the page */
        check(!page_guarded(base + 0x8000), "W: the page has no guard after begin and hold");
        check(VirtualFree(base + 0x9000, READWATCH_PAGE_SIZE, MEM_DECOMMIT) != 0,
              "W: the second watched page is decommitted so its arm sets GetLastError");
        DWORD got = 0;
        const BOOL ok = f != INVALID_HANDLE_VALUE && ReadFile(f, base + 0x8000, nbytes, &got, NULL);
        SetLastError(0x1234ABCDu);
        readwatch_host_end(token);
        check(GetLastError() == 0x1234ABCDu, "W: end restores GetLastError");
        check(ok && got == nbytes, "W: ReadFile into the watched page succeeds");
        check(page_guarded(base + 0x8000), "W: the page has PAGE_GUARD after end");
        check(memcmp(base + 0x8000, buf, nbytes) == 0, "W: ReadFile fills the guest page");
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (path[0]) DeleteFileA(path);
        readwatch_unmap(NULL, 0);
    }

    /* W5 (T-g): level 2: 20 shared reads of one page step with no blind, then a read inside the watch counts r */
    {
        readwatch_start(2);
        check(g_readwatch_on == 2, "W5: level 2 is on");
        base[0xA100] = 0x24;
        base[0xA800] = 0x42;
        ReadWatchSpan s = {0xA100ull, 0x100ull};
        readwatch_hold(&s, 1);
        check(page_guarded(base + 0xA000), "W5: the page is guarded");
        for (unsigned i = 0; i < 20u; i++) {
            const volatile unsigned char v = *(const volatile unsigned char*)(base + 0xA800);
            check(v == 0x42, "W5: a shared read gives the correct value");
        }
        ReadWatchCounts c = get_counts();
        check(c.shared == 20 && c.blind == 0 && c.blind_step == 0 && c.blind_pool == 0,
              "W5: 20 shared reads at level 2 count no blind");
        const volatile unsigned char in = *(const volatile unsigned char*)(base + 0xA100);
        check(in == 0x24, "W5: the in-watch read gives the correct value");
        c = get_counts();
        check(c.r_held == 1 && c.blind == 0, "W5: the in-watch read counts r");
        readwatch_unmap(NULL, 0);
    }

    /* R-a: a second start does not register the handler again; one shared read counts shared = 1 */
    {
        readwatch_start(1);
        readwatch_start(2);
        check(g_readwatch_on == 2, "R-a: the level is set after the second start");
        check(readwatch_test_veh_adds() == 1, "R-a: the handler is registered one time");
        base[0xB100] = 0x24;
        base[0xB800] = 0x42;
        ReadWatchSpan s = {0xB100ull, 0x100ull};
        readwatch_hold(&s, 1);
        const volatile unsigned char v = *(const volatile unsigned char*)(base + 0xB800);
        check(v == 0x42, "R-a: the shared read gives the correct value");
        const ReadWatchCounts c = get_counts();
        check(c.shared == 1, "R-a: one shared read counts shared = 1");
        readwatch_unmap(NULL, 0);
    }

    readwatch_unmap(NULL, 0);
    g_readwatch_on = 0;
    VirtualFree(base, 0, MEM_RELEASE);
    if (failures) return 1;
    printf("readwatch_win32: write watch, reads, runtime faults and the shared step\n");
    return 0;
}
