# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the startup setting and the submission at the end of a deferred dispatch."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

src = Path(__file__).resolve().parents[1] / "src/nx"
main = (src / "runtime/main.c").read_text()
compute = (src / "gpu/vk/compute.c").read_text()
start = main.index('        const char* compute_submit = getenv("SNX_ARCEUS_PERF_COMPUTE_SUBMIT")')
reader = main[start:main.index("\n", main.index("g_perf_compute_submit =", start))]
start = compute.index("        g_vk_dispatches++;", compute.index("        vk_buf_writable_commit();"))
finish = compute[start:compute.index("\n    }", start)]
start = compute.index("    VkBufferCreateInfo bci =", compute.index("static int arena_fit("))
arena = compute[start:compute.index("    VmaAllocationCreateInfo aci", start)]
program = """
#include <assert.h>
#include <stdlib.h>
#include <string.h>
enum { SW_COMPUTE = 1, VK_NULL_HANDLE = 0 };
static int g_perf_compute_submit, g_vk_dispatches, reasons, submits;
static void perf_submit_why(int reason) {
    assert(reason == SW_COMPUTE);
    reasons++;
}
static void vk_submit(int wait, int stage, int signal) {
    assert(!wait && !stage && !signal && reasons == submits + 1);
    submits++;
}
static void dispatch(void) {
""" + finish + """
}
/* Blits can read pending compute outputs directly from the batch arena. */
enum { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, VK_SHARING_MODE_CONCURRENT, VK_SHARING_MODE_EXCLUSIVE,
       VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
       VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT, VK_BUFFER_USAGE_TRANSFER_SRC_BIT = 64 };
typedef struct { unsigned sType, size, usage, sharingMode, queueFamilyIndexCount, *pQueueFamilyIndices; } VkBufferCreateInfo;
int main(int argc, char** argv) {
    unsigned cap = 4096, fam[2] = {0, 1};
""" + arena + """
    assert(bci.usage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    assert(argc == 2);
    const int expected = atoi(argv[1]);
""" + reader + """
    for (int i = 0; i < 8; i++) dispatch();
    assert(g_vk_dispatches == 8);
    assert(reasons == expected && submits == expected);
    return 0;
}
"""

with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "compute.c"
    source.write_text(program)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + [str(source), "-o", str(exe)], check=True)
    key = "SNX_ARCEUS_PERF_COMPUTE_SUBMIT"
    env = os.environ.copy()
    env.pop(key, None)
    for value in (None, "0", "1", "", "2", "01", "1x", "-1"):
        if value is not None:
            env[key] = value
        subprocess.run([str(exe), "8" if value == "1" else "0"], env=env, check=True)
print("compute_submit PASS")
