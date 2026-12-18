/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* memory/own.c for tests of services that hand guest memory to the kernel (bsd.c, fs.c): nothing is GPU-owned here */
#include "nx/memory/own.h"
#include "nx/gpu/vk/readwatch.h"

int g_own_any;
void own_acquire(u64 addr, u64 size) {
    (void)addr;
    (void)size;
}
int readwatch_host_begin(uint64_t addr, uint64_t size, int is_write, const char* site) {
    (void)addr;
    (void)size;
    (void)is_write;
    (void)site;
    return 0;
}
void readwatch_host_end(int token) { (void)token; }
void readwatch_copy_begin(uint64_t addr, uint64_t size, int is_write, const char* site) {
    (void)addr;
    (void)size;
    (void)is_write;
    (void)site;
}
void readwatch_runtime_end(uint64_t addr, uint64_t size) {
    (void)addr;
    (void)size;
}
