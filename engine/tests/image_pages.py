# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the real storage image queue and shared page index with a small guest mapping."""
from pathlib import Path
import subprocess
import sys
import tempfile

tests = Path(__file__).resolve().parent
src = tests.parent / "src"
vk = src / "nx/gpu/vk"
render = (vk / "render.c").read_text()
renderer = (vk / "renderer.c").read_text()
fixture = (tests / "pending_pages.c").read_text()


def function(text, signature):
    start = text.index(signature)
    return text[start:text.index("\n}", start) + 2]


code = r'''
#include <assert.h>
#include <string.h>
#define SNX_LOG_H
#define LOG(...) ((void)0)
#define WARN_LIMIT(...) abort()
#define SNX_ZONE(...) ((void)0)
#define perf_handoff_image(...) ((void)0)
#define g_perf_probes 0
''' + fixture[fixture.index('#include "nx/gpu/vk/pending_pages.h"'):fixture.index("static int failures;")]
code += r'''
#include "nx/gpu/vk/pending_pages.c"
typedef struct { u64 gva; } Surf;
typedef void* VmaAllocation;
static int depth, translations, locks;
static void vk_lock(void) { depth++; locks++; }
static void vk_unlock(void) { assert(depth); depth--; }
u64 gmmu_translate(u64 gva) {
    assert(depth);
    translations++;
    u64 cpu;
    return gmmu_run(gva, 1, &cpu) ? cpu : 0;
}
'''
start = render.rindex("typedef struct {", 0, render.index("} GfxImageOut;"))
code += render[start:render.index("/* an entry whose copy's submit", start)]
code += "\nstatic void image_flush_at(size_t i) { assert(depth && g_img_landing); image_remove(i); }\n"
code += function(render, "void vk_gfx_image_mem_need(")
code += function(render, "int vk_gfx_image_pending(")
code += function(renderer, "static int vkr_mem_pending(")
# Report spans also cover unmapped images and must expire on remap and restore.
for name in ("vkr_mapping_end", "vkr_reset"):
    assert "__atomic_fetch_add(&g_mapping_changes" in function(renderer, "static void " + name + "(")
release = (vk / "release.c").read_text()
assert release.index("__atomic_store_n(&g_rperforming, g_rperforming + 1") < release.index(
    "pend_add(&g_rpages, r.gva, r.len, -1)")
code += "static u64 g_mapping_changes, head; static u64 vk_release_head(void) { return head; }\n"
code += function(renderer, "static u64 vkr_report_gen(")
code += r'''
int main(int argc, char** argv) {
    (void)argv;
    g_perf_pend_bitmap = argc > 1;
    g_pending_pages.check = 0;
    map(0x3000, 0x10000, 8192);
    map(0x5000, 0x10000, 4096); /* duplicate of the first page */
    map(0x6000, 0x19000, 4096); /* gap in the sorted backing pages */
    map(0x9000, 0x15000, 4096);
    Surf a = {0x3000}, b = {0x5000}, hole = {0xaff0}, missing = {0xd000};
    assert(!vkr_mem_pending(0x3000, 4));
    vk_lock();
    image_record(&a, NULL, 16384);
    image_record(&a, NULL, 16384);
    assert(g_img_count == 1 && !vk_gfx_image_has_unmapped());
    assert(g_img_pages.bitmap == g_perf_pend_bitmap && g_pend_any.bitmap == g_perf_pend_bitmap);
    assert(hit_pages(&g_img_pages, 0x10, 0x10, 0) && !hit_pages(&g_img_pages, 0x15, 0x15, 0));
    assert(g_img_pages.total == 3 && g_pend_any.total == 3 && g_img_pages.adds == 2);
    image_record(&b, NULL, 128);
    assert(g_img_pages.total == 4 && g_pend_any.total == 4);
    vk_unlock();
    map(0x8000, 0x10000, 4096); /* a new alias must gain both pending references */
    assert(vkr_mem_pending(0x5001, 1) && vkr_mem_pending(0x2fff, 2));
    assert(!vkr_mem_pending(0x3000, 0) && !vkr_mem_pending(0x2fff, 1));
    assert(vkr_mem_pending(0x8000, 4) && vkr_mem_pending(0x7fff, 2));
    assert(vkr_mem_pending(0x4000, 4) && vkr_mem_pending(0x6000, 4));
    translations = locks = 0;
    for (int i = 0; i < 25000; i++) assert(!vkr_mem_pending(0x9000 + i % 256, 16));
    assert(locks == 25000); /* no nested image lookup on mapped misses */
    assert(!vk_gfx_image_pending(0x9000, 4));
    vk_gfx_image_mem_need(0x9000, 4);
    assert(!depth && !translations && g_img_count == 2);
    vk_lock();
    image_remove(0);
    assert(g_img_pages.total == 1 && g_pend_any.total == 1);
    vk_unlock();
    assert(!vkr_mem_pending(0x4000, 4) && vk_gfx_image_pending(0x8000, 4));
    vk_gfx_image_mem_need(0x8000, 4);
    assert(!g_gfx_img_any && pend_empty(&g_img_pages) && pend_empty(&g_pend_any));

    map(0xa000, 0x20000, 4096);
    vk_lock();
    image_record(&hole, NULL, 32);
    image_record(&missing, NULL, 4);
    assert(vk_gfx_image_adds() == 4);
    u64 gen = vkr_report_gen();
    assert(gen == g_pend_any.adds + 4);
    head++;
    assert(vkr_report_gen() == gen + 1);
    g_mapping_changes++;
    assert(vkr_report_gen() == gen + 2);
    assert(g_img_unmapped == 2 && g_img_pages.total == 1);
    vk_unlock();
    assert(vkr_mem_pending(0xb000, 1) && !vkr_mem_pending(0xb010, 1));
    vk_gfx_image_mem_need(0xb000, 1);
    assert(g_img_unmapped == 1 && pend_empty(&g_img_pages));
    assert(vkr_mem_pending(0xd000, 4) && !vkr_mem_pending(0xe000, 4));
    vk_gfx_image_mem_need(0xd000, 4);
    assert(!g_img_unmapped && !g_gfx_img_any && !depth && pend_empty(&g_pend_any));
    unmap(0x8000, 4096);
    pend_add_pages(&g_pend_any, 0x15, 0x15, 1);
    assert(vkr_mem_pending(0x9000, 1) && !vk_gfx_image_pending(0x9000, 1));
    pend_add_pages(&g_pend_any, 0x15, 0x15, -1);
    assert(pend_empty(&g_pend_any));
    free(g_img_out);
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "image_pages.c"
    source.write_text(code)
    exe = source.with_suffix(".exe")
    subprocess.run((sys.argv[1:] or ["cc"]) + ["-I", str(src), str(source), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
    subprocess.run([exe, "--bitmap"], check=True)
print("image_pages PASS")
