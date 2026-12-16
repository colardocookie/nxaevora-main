/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The engine menu's font source rule (gpu/vk/menu_fonts.c): a file in the data folder wins, else the compiled-in copy,
   else no font; each compiled-in copy has bytes; the Medium instance and the icon subset have the expected tables and
   glyphs. The icon code points come from the pinned .codepoints file, not from md3_widgets.h. */
#include "nx/gpu/vk/menu_fonts.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const unsigned char snx_font_latin[], snx_font_japanese[], snx_font_icons[], snx_font_latin_medium[];
extern const size_t snx_font_latin_size, snx_font_japanese_size, snx_font_icons_size, snx_font_latin_medium_size;

static unsigned checks;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        ++checks;                                                                                                      \
        if (!(x)) {                                                                                                    \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                                    \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)

typedef struct {
    uint32_t offset;
    uint32_t size;
} SfntTable;

static uint16_t ReadU16(const unsigned char* font, size_t size, size_t offset) {
    CHECK(offset <= size && size - offset >= 2);
    return (uint16_t)((font[offset] << 8) | font[offset + 1]);
}

static uint32_t ReadU32(const unsigned char* font, size_t size, size_t offset) {
    CHECK(offset <= size && size - offset >= 4);
    return ((uint32_t)font[offset] << 24) | ((uint32_t)font[offset + 1] << 16) |
           ((uint32_t)font[offset + 2] << 8) | (uint32_t)font[offset + 3];
}

static int FindTable(const unsigned char* font, size_t size, const char* tag, SfntTable* table) {
    uint16_t count, i;
    CHECK(size >= 12);
    count = ReadU16(font, size, 4);
    CHECK((size_t)count <= (size - 12) / 16);
    for (i = 0; i < count; ++i) {
        const size_t record = 12 + (size_t)i * 16;
        if (memcmp(font + record, tag, 4) != 0) continue;
        table->offset = ReadU32(font, size, record + 8);
        table->size = ReadU32(font, size, record + 12);
        CHECK((size_t)table->offset <= size && (size_t)table->size <= size - (size_t)table->offset);
        return 1;
    }
    return 0;
}

static uint32_t GlyphInFormat4(const unsigned char* font, size_t size, size_t subtable, uint32_t codepoint) {
    uint16_t seg_count_x2, seg_count, i;
    const uint16_t length = ReadU16(font, size, subtable + 2);
    if (codepoint > 0xFFFF) return 0;
    CHECK((size_t)length <= size - subtable);
    seg_count_x2 = ReadU16(font, size, subtable + 6);
    CHECK(seg_count_x2 >= 2 && (seg_count_x2 & 1) == 0);
    seg_count = seg_count_x2 / 2;
    CHECK(length >= 16 && (size_t)length >= 16 + (size_t)seg_count * 8);
    for (i = 0; i < seg_count; ++i) {
        const uint16_t end = ReadU16(font, size, subtable + 14 + (size_t)i * 2);
        const size_t start_at = subtable + 16 + (size_t)seg_count * 2;
        const size_t delta_at = subtable + 16 + (size_t)seg_count * 4;
        const size_t range_at = subtable + 16 + (size_t)seg_count * 6;
        uint16_t start, delta, range;
        if (codepoint > end) continue;
        start = ReadU16(font, size, start_at + (size_t)i * 2);
        if (codepoint < start) return 0;
        delta = ReadU16(font, size, delta_at + (size_t)i * 2);
        range = ReadU16(font, size, range_at + (size_t)i * 2);
        if (range == 0) return (codepoint + delta) & 0xFFFF;
        {
            const size_t glyph_at = range_at + (size_t)i * 2 + range + 2 * (size_t)(codepoint - start);
            const uint16_t glyph = ReadU16(font, size, glyph_at);
            return glyph == 0 ? 0 : (glyph + delta) & 0xFFFF;
        }
    }
    return 0;
}

static uint32_t GlyphInFormat12(const unsigned char* font, size_t size, size_t subtable, uint32_t codepoint) {
    const uint32_t length = ReadU32(font, size, subtable + 4);
    const uint32_t group_count = ReadU32(font, size, subtable + 12);
    uint32_t i;
    CHECK(length >= 16 && (size_t)length <= size - subtable);
    CHECK((size_t)group_count <= ((size_t)length - 16) / 12);
    for (i = 0; i < group_count; ++i) {
        const size_t group = subtable + 16 + (size_t)i * 12;
        const uint32_t start = ReadU32(font, size, group);
        const uint32_t end = ReadU32(font, size, group + 4);
        const uint32_t glyph = ReadU32(font, size, group + 8);
        if (codepoint < start || codepoint > end) continue;
        return glyph + (codepoint - start);
    }
    return 0;
}

static uint32_t CmapGlyph(const unsigned char* font, size_t size, uint32_t codepoint) {
    SfntTable cmap;
    uint16_t count, i;
    CHECK(FindTable(font, size, "cmap", &cmap));
    CHECK(cmap.size >= 4);
    count = ReadU16(font, size, cmap.offset + 2);
    CHECK((size_t)count <= ((size_t)cmap.size - 4) / 8);
    for (i = 0; i < count; ++i) {
        const size_t record = (size_t)cmap.offset + 4 + (size_t)i * 8;
        const size_t subtable = (size_t)cmap.offset + ReadU32(font, size, record + 4);
        const uint16_t format = ReadU16(font, size, subtable);
        if (format == 4) return GlyphInFormat4(font, size, subtable, codepoint);
        if (format == 12) return GlyphInFormat12(font, size, subtable, codepoint);
    }
    return 0;
}

int main(void) {
    static const char kPath[] = "fonts/Roboto-Variable.ttf";
    static const unsigned char kBlock[] = {0x00, 0x01, 0x00, 0x00};
    static const uint32_t kIconCodepoints[] = {
        0xEA28, 0xE30C, 0xE40A, 0xE9E4, 0xE323, 0xE312, 0xE30F, 0xE913, 0xE868, 0xE88E, 0xE5CD,
        0xF8CD, 0xE5D5, 0xE5C5, 0xE5C7, 0xE5CF, 0xE5CE, 0xE8F4, 0xE8F5, 0xE14A, 0xE5CB, 0xE5CC, 0xF097,
        0xE9BA, 0xE14D, 0xE2C8, 0xE89F, 0xF053, 0xE3F4, 0xF116, 0xE145, 0xE668,
    };
    SfntTable table;
    ImguiGlueFont font;
    size_t i;

    font = snx_menu_font_source(kPath, 1, kBlock, sizeof kBlock);
    CHECK(font.path == kPath && font.data == NULL && font.size == 0);

    font = snx_menu_font_source(kPath, 0, kBlock, sizeof kBlock);
    CHECK(font.path == NULL && font.data == kBlock && font.size == sizeof kBlock);

    font = snx_menu_font_source(kPath, 0, NULL, 0);
    CHECK(font.path == NULL && font.data == NULL && font.size == 0);

    font = snx_menu_font_source(NULL, 1, kBlock, sizeof kBlock);
    CHECK(font.path == NULL && font.data == kBlock && font.size == sizeof kBlock);

    font = snx_menu_font_source(kPath, 0, kBlock, 0);
    CHECK(font.path == NULL && font.data == NULL && font.size == 0);

    CHECK(snx_font_latin_size > 0);
    CHECK(snx_font_japanese_size > 0);
    CHECK(snx_font_icons_size > 0);
    CHECK(snx_font_latin_medium_size > 0);

    CHECK(!FindTable(snx_font_latin_medium, snx_font_latin_medium_size, "fvar", &table));
    CHECK(FindTable(snx_font_latin_medium, snx_font_latin_medium_size, "OS/2", &table));
    CHECK(table.size >= 6);
    CHECK(ReadU16(snx_font_latin_medium, snx_font_latin_medium_size, (size_t)table.offset + 4) == 500);
    CHECK(FindTable(snx_font_latin, snx_font_latin_size, "fvar", &table));

    for (i = 0; i < sizeof kIconCodepoints / sizeof kIconCodepoints[0]; ++i)
        CHECK(CmapGlyph(snx_font_icons, snx_font_icons_size, kIconCodepoints[i]) != 0);
    CHECK(CmapGlyph(snx_font_icons, snx_font_icons_size, 0x0041) == 0);

    printf("Menu fonts: %u checks passed\n", checks);
    return 0;
}
