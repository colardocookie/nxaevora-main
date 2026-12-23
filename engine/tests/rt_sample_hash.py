# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the actual surface hash without a guest memory wait path."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src"
surface = (src / "nx/gpu/vk/surface.c").read_text()
main = (src / "nx/runtime/main.c").read_text()
body = surface[surface.index("int g_perf_rt_sample_hash;"):surface.index("/* Pitch-linear color targets drawn since")]
parse = main[main.index("        int rt_sample_bad;"):main.index("\n", main.index("        if (rt_sample_bad)"))]

code = r'''
#include "nx/gpu/vk/rt_sample_hash.h"
#include <assert.h>
#include <string.h>
typedef uint64_t u64;
typedef struct { u64 gva, size; } Surf;
#define rt_bytes(s) ((s)->size)
static unsigned char mem[0x20000];
#define GP(cpu) (mem + (cpu))
static u64 mapping = 0x3000, owner, bytes, reads, start, length;
static u64 gmmu_translate(u64 a) {
    if (a / 4096 == 2) return mapping ? mapping + a % 4096 : 0;
    return a + 4096;
}
static u64 snx_fnv_step(u64 h, u64 value) { return (h ^ value) * 1099511628211ull; }
static int own_hash(u64 cpu, u64 n, u64* h) {
    if (!owner || cpu != 0x2000) return 0;
    assert(n == 32);
    *h = snx_fnv_step(*h, owner);
    return 1;
}
static void readwatch_runtime_begin(u64 cpu, u64 n) {
    assert(!length && cpu && cpu + n <= sizeof(mem));
    start = cpu;
    length = n;
}
static u64 vk_hash(const unsigned char* p, u64 n) {
    assert(p == GP(start) && length == n);
    bytes += n;
    reads++;
    u64 h = 0;
    for (u64 i = 0; i < n; ++i) h = snx_fnv_step(h, p[i]);
    return h;
}
static void readwatch_runtime_end(u64 cpu, u64 n) {
    assert(start == cpu && length == n);
    length = 0;
}
''' + body + r'''
static const char* env;
static int warned;
#define getenv(k) (assert(!strcmp(k, "SNX_ARCEUS_PERF_RT_SAMPLE_HASH")), env)
#define WARN(...) (++warned)
static void configure(const char* value, int expected, int bad) {
    env = value;
    warned = 0;
''' + parse + r'''
    assert(warned == bad && g_perf_rt_sample_hash == expected);
}
static u64 check(Surf s, u64 count, u64 total) {
    reads = bytes = 0;
    u64 h = rt_mem_hash(&s);
    assert(!length && reads == count && bytes == total);
    return h;
}
int main(void) {
    Surf s = {0x1000, 65536};
    configure(NULL, 0, 0);
    u64 full = check(s, 1, s.size);
    assert(full == snx_fnv_step(1469598103934665603ull, 0));
    configure("1", 1, 0);
    configure("0", 0, 0);
    mem[0x2064]++;
    assert(check(s, 1, s.size) != full);
    configure("", 0, 1);
    configure("01", 0, 1);
    configure("2", 0, 1);
    configure("1 ", 0, 1);
    configure("1", 1, 0);
    check((Surf){s.gva, 65535}, 1, 65535);
    u64 sample = check(s, 64, 2048);
    mem[0x2064]--;
    assert(check(s, 64, 2048) == sample);
    mem[0x2000]++;
    assert(check(s, 64, 2048) != sample);
    mem[0x2000]--;
    mem[0x11fff]++;
    assert(check(s, 64, 2048) != sample);
    owner = 1;
    u64 owned = check(s, 63, 2016);
    owner++;
    assert(check(s, 63, 2016) != owned);
    owner = 0;
    s.gva = 0x1ff8;
    mapping = 0x18000;
    u64 split = check(s, 65, 2048);
    mem[mapping]++;
    assert(check(s, 65, 2048) != split);
    mapping = 0;
    assert(check(s, 61, 2048 - 24 - 3 * 32) != split);
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "hash.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
print("rt_sample_hash PASS")
