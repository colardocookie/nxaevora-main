/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */

/* Invoke the production native handlers with the same guest ABI as the NVN selftest. */
#define ATLAS_CALL(name, ...)                                                                                          \
    do {                                                                                                               \
        GuestFn handler = nvn_native_handler("nvn" #name);                                                             \
        CHECK(handler);                                                                                                \
        u64 args[] = {__VA_ARGS__};                                                                                    \
        memcpy(c.x, args, sizeof args);                                                                                \
        handler(&c, 0);                                                                                                \
    } while (0)

enum {
    FRESH_WRITE,
    WRITE,
    WRITE_FLUSH,
    STRIDED,
    INSIDE,
    NOTICE,
    UNRELATED,
    UNCHANGED,
    REJECT,
    READ_ONLY,
    FLUSH_ONLY,
    MAPPED_TEXTURE,
    MAPPED_POOL,
    MAPPED_NONE,
    SAME_PRESENT,
    MAPPED_BUFFER,
    CASES
};
static int check_nvn_atlas(void) {
    const char* names[] = {"fresh",      "write",          "write-flush", "strided-flush", "inside",
                           "notice",     "unrelated",      "unchanged",   "reject",        "read-only",
                           "flush-only", "mapped-texture", "mapped-pool", "mapped-none",   "same-present",
                           "mapped-buffer"};
    /* Only for differential runs against the parent without writer notices. */
    const bool baseline = getenv("SNX_TEST_NVN_EXPECT_STALE") != NULL;
    Surf* neighbor = NULL;
    u32 neighbor_gen = 0, neighbor_tic[8];
    u64 neighbor_gva = 0;
    const u64 storage = HEAP_BASE + 0x200000, pool_bytes = 0x200000;
    const u64 pb = HEAP_BASE + 0x10000, pool = pb + 0x1000, tb = pb + 0x2000, descriptors = pb + 0x3000;
    const u64 region = pb + 0x4000, src = pb + 0x5000, dst = pb + 0x6000, table = pb + 0x7000;
    const u64 bb = pb + 0x20000, buffer = bb + 0x1000;
    CPU c = {0};
    /* Supply one synthetic R8 UNORM record in place of the guest format table. */
    CHECK(mem_map(0xe030000, 0x10000, MS_NORMAL, PERM_RW) == 0);
    gw64(0xe03fd40, table);
    gw32(table + 0x30 + 0x24, 0x1d | 2u << 7 | 2u << 19);
    *GP(table + 0x30 + 0x11) = 1;
    ATLAS_CALL(MemoryPoolBuilderSetDefaults, pb);
    ATLAS_CALL(MemoryPoolBuilderSetFlags, pb, 0x24);
    ATLAS_CALL(MemoryPoolBuilderSetStorage, pb, storage, pool_bytes);
    ATLAS_CALL(MemoryPoolInitialize, pool, pb);
    CHECK(c.x[0]);
    ATLAS_CALL(MemoryPoolMap, pool);
    CHECK(c.x[0] == storage);
    const u64 mapped = c.x[0];
    ATLAS_CALL(MemoryPoolGetBufferAddress, pool);
    const u64 pitch = c.x[0];
    ATLAS_CALL(TexturePoolInitialize, descriptors, pool, 0, 512);
    CHECK(c.x[0]);
    for (int kind = 0; kind < CASES; kind++) {
        const u64 tex = pb + 0x8000 + kind * 0x1000, off = (kind + 1) * ATLAS_SIZE, cpu = storage + off;
        const u32 xy = kind == INSIDE ? 0 : 8;
        const bool zero = kind == REJECT || kind == READ_ONLY || kind == FLUSH_ONLY;
        const bool unrelated = kind == UNRELATED || kind == MAPPED_NONE;
        const bool delayed = unrelated || (baseline && !zero && kind != INSIDE && kind != NOTICE && kind != UNCHANGED);
        const bool changed = !zero && kind != UNCHANGED;
        memset(GP(cpu), 0, ATLAS_SIZE);
        ATLAS_CALL(TextureBuilderSetDefaults, tb);
        ATLAS_CALL(TextureBuilderSetTarget, tb, 1);
        ATLAS_CALL(TextureBuilderSetSize2D, tb, ATLAS_SIDE, ATLAS_SIDE);
        ATLAS_CALL(TextureBuilderSetLevels, tb, 1);
        ATLAS_CALL(TextureBuilderSetFormat, tb, 1);
        ATLAS_CALL(TextureBuilderSetSwizzle, tb, 1, 1, 1, 2);
        ATLAS_CALL(TextureBuilderSetStorage, tb, pool, off);
        ATLAS_CALL(TextureInitialize, tex, tb);
        CHECK(c.x[0]);
        ATLAS_CALL(TextureGetTextureAddress, tex);
        const u64 gva = c.x[0];
        CHECK(gva == pitch + pool_bytes + off && gmmu_translate(gva) == cpu && gmmu_translate(pitch + off) == cpu);
        ATLAS_CALL(TexturePoolRegisterTexture, descriptors, 256 + kind, tex, 0);
        u32 tic[8];
        memcpy(tic, GP(storage + (256 + kind) * 32), sizeof tic);
        CHECK((((u64)(tic[2] & 0xffff) << 32) | tic[1]) == gva);
        const u32 bh = tic[3] >> 3 & 7;
        printf("nvn-atlas %s gva=%llx bh=%u tic0=%08x\n", names[kind], (unsigned long long)gva, bh, tic[0]);
        const u32 rect[] = {xy, xy, 0, PATCH_SIDE, PATCH_SIDE, 1};
        memcpy(GP(region), rect, sizeof rect);
        for (u32 i = 0; i < PATCH_PIXELS; i++) GP(src)[(i / 8) * (kind == STRIDED ? 16 : 8) + i % 8] = atlas_value(i);
        if (kind == FRESH_WRITE || kind == UNCHANGED) ATLAS_CALL(TextureWriteTexels, tex, 0, region, src);
        vk_lock();
        const u8* host = gmem_host(gva, ATLAS_SIZE);
        CHECK(host && vk_written_since(host, ATLAS_SIZE, 0) < 0);
        Surf* t = vk_tex_from_tic(tic);
        CHECK(t && t->upload_valid && t->f.vk == VK_FORMAT_R8_UNORM && t->size == ATLAS_SIZE && t->bl);
        if (kind == FRESH_WRITE) {
            CHECK(!atlas_observe(t, tic, xy, xy, true, names[kind]));
            neighbor = t;
            memcpy(neighbor_tic, tic, sizeof tic);
            neighbor_gen = t->wgen;
            neighbor_gva = gva;
            vk_unlock();
            continue;
        }
        const u32 gen = t->wgen;
        for (int j = 0; j < 40; j++) CHECK(atlas_next(tic) == t && t->wgen == gen);
        CHECK(t->stable >= 40 && t->tfull == g_vk_present);
        const u64 sample = vk_sample_hash(gva, ATLAS_SIZE), full = vk_hash(host, ATLAS_SIZE), gw = t->gw;
        u64 u0, b0, u1, b1;
        vk_tex_stats(&u0, &b0);
        vk_unlock();
        const u64 before = gpu_mem_generation();
        if (kind == MAPPED_TEXTURE || kind == MAPPED_POOL || kind == MAPPED_BUFFER || unrelated) {
            for (u32 i = 0; i < PATCH_PIXELS; i++) {
                const u64 at = bl_offset(xy + i % 8, xy + i / 8, 0, ATLAS_SIDE, ATLAS_SIDE, bh, 0);
                CHECK(at < 4096);
                GP(mapped + off)[at] = atlas_value(i);
            }
        } else if (kind == STRIDED || kind == REJECT) {
            ATLAS_CALL(TextureWriteTexelsStrided, tex, 0, region, src, kind == STRIDED ? 16 : 7, 0);
        } else if (kind != FLUSH_ONLY && kind != READ_ONLY) {
            ATLAS_CALL(TextureWriteTexels, tex, 0, region, src);
        }
        if (kind == WRITE_FLUSH || kind == STRIDED || kind == FLUSH_ONLY || kind == MAPPED_TEXTURE)
            ATLAS_CALL(TextureFlushTexels, tex, 0, region);
        if (kind == MAPPED_POOL || kind == UNRELATED)
            ATLAS_CALL(MemoryPoolFlushMappedRange, pool, kind == UNRELATED ? off + ATLAS_SIZE : off, 4096);
        if (kind == MAPPED_BUFFER) {
            ATLAS_CALL(BufferBuilderSetDefaults, bb);
            ATLAS_CALL(BufferBuilderSetStorage, bb, pool, off - 4096, 8192);
            ATLAS_CALL(BufferInitialize, buffer, bb);
            CHECK(c.x[0]);
            ATLAS_CALL(BufferFlushMappedRange, buffer, 0, 0);
            ATLAS_CALL(BufferFlushMappedRange, buffer, 8191, 2);
            ATLAS_CALL(BufferFlushMappedRange, buffer, UINT64_MAX, 8);
            CHECK(gpu_mem_generation() == before);
            ATLAS_CALL(BufferFlushMappedRange, buffer, 4096, 4096);
        }
        if (kind == REJECT) {
            ATLAS_CALL(MemoryPoolFlushMappedRange, pool, off, 0);
            ATLAS_CALL(MemoryPoolFlushMappedRange, pool, pool_bytes - 1, 2);
            ATLAS_CALL(MemoryPoolFlushMappedRange, pool, UINT64_MAX, 8);
        }
        memset(GP(dst), 0xff, PATCH_PIXELS);
        ATLAS_CALL(TextureReadTexels, tex, 0, region, dst);
        for (int i = 0; i < PATCH_PIXELS; i++) CHECK(GP(dst)[i] == (zero ? 0 : atlas_value(i)));
        const u64 notices = gpu_mem_generation() - before;
        const bool publishes = !baseline && kind != READ_ONLY && kind != REJECT && kind != MAPPED_NONE;
        CHECK(notices == (publishes ? 1u + (kind == WRITE_FLUSH || kind == STRIDED) : 0u));
        if (kind == NOTICE) gpu_mem_written_cpu(cpu, ATLAS_SIZE);
        vk_lock();
        const bool dirty = gpu_mem_dirty_since(gw, gva, ATLAS_SIZE);
        CHECK(dirty == (kind == NOTICE || (publishes && !unrelated)));
        if (kind == MAPPED_POOL || kind == MAPPED_BUFFER) CHECK(!gpu_mem_dirty_since(gw, gva + 4096, ATLAS_SIZE - 4096));
        CHECK(!gpu_mem_dirty_since(neighbor->gw, neighbor_gva, ATLAS_SIZE));
        CHECK(vk_tex_recheck(neighbor) == neighbor && neighbor->wgen == neighbor_gen);
        CHECK(gpu_mem_dirty_since(gw, pitch + off, ATLAS_SIZE) == dirty);
        CHECK((vk_sample_hash(gva, ATLAS_SIZE) != sample) == (kind == INSIDE));
        CHECK((vk_hash(host, ATLAS_SIZE) != full) == (!zero && kind != UNCHANGED));
        const u32 start = g_vk_present;
        CHECK((kind == SAME_PRESENT ? vk_tex_recheck(t) : atlas_next(tic)) == t);
        vk_tex_stats(&u1, &b1);
        printf("nvn-atlas %s cpu0=%02x dirty=%d notices=%llu uploads=%llu bytes=%llu\n", names[kind], *GP(dst), dirty,
               (unsigned long long)notices, (unsigned long long)(u1 - u0), (unsigned long long)(b1 - b0));
        CHECK(u1 - u0 == (changed && !delayed) && b1 - b0 == (u1 - u0) * ATLAS_SIZE);
        CHECK((t->wgen != gen) == (changed && !delayed));
        CHECK(vk_tex_recheck(t) == t);
        u64 u2, b2;
        vk_tex_stats(&u2, &b2);
        CHECK(u2 == u1 && b2 == b1);
        CHECK(!atlas_observe(t, tic, xy, xy, !zero && !delayed, names[kind]));
        if (delayed && kind != SAME_PRESENT) {
            while (g_vk_present - start < 120) CHECK(atlas_next(tic) == t && t->wgen == gen);
            CHECK(!atlas_observe(t, tic, xy, xy, false, "nvn-120"));
            CHECK(atlas_next(tic) == t && t->wgen != gen);
            CHECK(!atlas_observe(t, tic, xy, xy, true, "nvn-121"));
        }
        vk_unlock();
    }
    vk_lock();
    CHECK(!atlas_observe(neighbor, neighbor_tic, 8, 8, true, "neighbor"));
    vk_unlock();
    /* The same pool handle can name a new allocation. The old buffer must not dirty it. */
    ATLAS_CALL(MemoryPoolFinalize, pool);
    ATLAS_CALL(MemoryPoolInitialize, pool, pb);
    CHECK(c.x[0]);
    const u64 generation = gpu_mem_generation();
    ATLAS_CALL(BufferFlushMappedRange, buffer, 4096, 4096);
    CHECK(gpu_mem_generation() == generation);
    ATLAS_CALL(MemoryPoolFinalize, pool);
    return 0;
}
#undef ATLAS_CALL
