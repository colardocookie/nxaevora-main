/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/runtime/platform/profile_calc.h"
#include <string.h>
#include <stdlib.h>

int prof_kind(uint64_t pc, int game, ProfRange image, const ProfRange* waits, uint32_t nwaits) {
    if (game) return PROF_GAME;
    for (uint32_t i = 0; i < nwaits; i++)
        if (pc >= waits[i].lo && pc < waits[i].hi) return PROF_WAIT;
    return pc >= image.lo && pc < image.hi ? PROF_RUNTIME : PROF_HOST;
}

void prof_count(ProfTable* t, uint16_t slot, uint16_t gen, uint64_t key) {
    if (!key) key = 16; /* 0 marks a free bucket */
    uint32_t i = (uint32_t)(((key >> 4) ^ ((uint64_t)slot << 20) ^ ((uint64_t)gen << 36)) * 0x9E3779B1u) &
                 (PROF_BUCKETS - 1);
    for (uint32_t probe = 0; probe < 64; probe++, i = (i + 1) & (PROF_BUCKETS - 1)) {
        ProfBucket* b = &t->buckets[i];
        if (!b->key) *b = (ProfBucket){key, 0, slot, gen};
        if (b->key == key && b->slot == slot && b->gen == gen) {
            b->count++;
            return;
        }
    }
    t->unplaced++;
}

uint32_t prof_top(const ProfTable* t, uint16_t slot, uint16_t gen, ProfBucket* out, uint32_t n) {
    uint32_t found = 0;
    if (!n) return 0;
    for (uint32_t i = 0; i < PROF_BUCKETS; i++) {
        const ProfBucket* b = &t->buckets[i];
        if (!b->key || b->slot != slot || b->gen != gen) continue;
        if (found == n && b->count <= out[n - 1].count) continue;
        uint32_t at = found < n ? found++ : n - 1;
        while (at && out[at - 1].count < b->count) {
            out[at] = out[at - 1];
            at--;
        }
        out[at] = *b;
    }
    return found;
}

void prof_clear(ProfTable* t) { memset(t, 0, sizeof *t); }

static uint32_t rva_word(const void* table, uint32_t stride, uint32_t i, uint32_t at) {
    uint32_t v;
    memcpy(&v, (const unsigned char*)table + (size_t)i * stride + at, sizeof v);
    return v;
}
int prof_function_at(const void* table, uint32_t count, uint32_t stride, uint32_t rva, uint32_t* begin) {
    uint32_t lo = 0, hi = count;
    if (!table || stride < 8) return 0;
    while (lo < hi) { /* the first entry that begins past rva */
        const uint32_t mid = lo + (hi - lo) / 2;
        if (rva_word(table, stride, mid, 0) <= rva)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (!lo || rva >= rva_word(table, stride, lo - 1, 4)) return 0;
    *begin = rva_word(table, stride, lo - 1, 0);
    return 1;
}

/* The runtime samples are already grouped by x64 unwind begin RVA. Never
   guess from a preceding symbol or attribute a rounded leaf bin to it. */
static uint32_t exact_start(const void* table, uint32_t count, uint32_t stride, uint32_t rva) {
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t i = lo + (hi - lo) / 2;
        const uint32_t start = rva_word(table, stride, i, 0);
        if (start == rva) return i;
        if (start < rva) lo = i + 1;
        else hi = i;
    }
    return count;
}

const char* prof_runtime_name(const ProfName* names, const void* pdata, uint32_t count, uint32_t stride, uint32_t rva) {
    if (!names || !pdata || stride < 8) return NULL;
    const uint32_t i = exact_start(pdata, count, stride, rva);
    if (i == count || !names[i].name[0]) return NULL;
    /* A 64-byte aligned short function could share its bucket with a leaf. */
    if (!(rva & 63) && rva_word(pdata, stride, i, 4) - rva < 64) return NULL;
    return names[i].name;
}

/* LLVM-MinGW keeps static and external function symbols in the file, outside
   the loaded image. Standard PE COFF records are 18 bytes, little endian.
   Only used at profiler startup, before the first SuspendThread. */
ProfName* prof_coff_names(FILE* exe, uint32_t offset, uint32_t symbols, const ProfRange* sections,
                          uint32_t nsections, const void* pdata, uint32_t count, uint32_t stride) {
    if (!exe || !offset || !symbols || symbols > (1u << 21) || !pdata || !count || count > (1u << 18) ||
        !sections || stride < 8 || offset > INT32_MAX - symbols * 18u || fseek(exe, (long)offset, SEEK_SET)) return NULL;
    const size_t bytes = (size_t)symbols * 18;
    unsigned char* records = malloc(bytes);
    char* strings = NULL;
    ProfName* names = NULL;
    uint32_t size;
    if (!records || fread(records, 1, bytes, exe) != bytes || fread(&size, 4, 1, exe) != 1 ||
        size < 4 || size > (1u << 26)) goto done;
    strings = malloc(size);
    if (!strings || fread(strings + 4, 1, size - 4, exe) != size - 4) goto done;
    names = calloc(count, sizeof *names);
    if (!names) goto done;
    for (uint32_t i = 0; i < symbols;) {
        const unsigned char* sym = records + 18u*i;
        i += 1u + sym[17]; /* auxiliary records are never independent symbols */
        if (i > symbols) { free(names); names = NULL; break; }
        const unsigned section = sym[12] | (unsigned)sym[13] << 8;
        if (!section || section > nsections || sym[14] != 0x20 || sym[15] ||
            (sym[16] != 2 && sym[16] != 3)) continue;
        const ProfRange range = sections[section - 1];
        const uint64_t rva = range.lo + rva_word(sym, 0, 0, 8);
        if (rva < range.lo || rva >= range.hi || rva > UINT32_MAX) continue;
        const uint32_t index = exact_start(pdata, count, stride, (uint32_t)rva);
        if (index == count) continue;
        char short_name[9] = {0};
        const char* name;
        if (rva_word(sym, 0, 0, 0)) {
            memcpy(short_name, sym, 8);
            name = short_name;
        } else {
            const uint32_t pos = rva_word(sym, 0, 0, 4);
            if (pos < 4 || pos >= size || !memchr(strings + pos, 0, size - pos < sizeof *names ?
                                                 size - pos : sizeof *names)) continue;
            name = strings + pos;
        }
        if (!*name || strpbrk(name, "\r\n\t")) continue;
        ProfName* dst = &names[index];
        if (dst->name[0] && strcmp(dst->name, name)) name = "[aliases]";
        memcpy(dst->name, name, strlen(name) + 1);
    }
done:
    free(records);
    free(strings);
    return names;
}
