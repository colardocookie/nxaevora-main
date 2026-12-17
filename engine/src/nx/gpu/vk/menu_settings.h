// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The rules of the engine menu's settings pages: which MD3 widget draws a row of
// the settings model (imgui_settings.h). No ImGui, so a test links this file
// alone.

#pragma once

#include "nx/gpu/vk/imgui_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MENU_WIDGET_COMBO = 0,    /* a choice of words or presets */
    MENU_WIDGET_NUMBER,       /* a number field */
    MENU_WIDGET_SWITCH,       /* an int from 0 to 1 */
    MENU_WIDGET_SLIDER,       /* an int whose range is at most 64 steps */
    MENU_WIDGET_SLIDER_FLOAT, /* a float whose range is real: the ImGui float slider */
    MENU_WIDGET_TEXT_FIELD,   /* a text with no words: the field edits the line */
    MENU_WIDGET_TEXT_ONLY,    /* a text with no words and no field: the supporting line alone */
    MENU_WIDGET_UNSUPPORTED   /* a row that no widget of these pages draws */
};

/* The widget of a row, from its type, flags, range, step, words and presets. A NULL row has no widget. */
int menu_settings_widget(const ImguiSettingRow* row);

/* 1 when row is drawn, 0 when it is hidden. The upscaler row shows only while anti_aliasing has the word TAA; the
   upscaling quality row only then while upscaler is not the word Off; the DLSS preset row only then while upscaler is
   the word DLSS. A row that is none of these shows; a NULL row shows. */
int menu_settings_row_shown(const ImguiSettingRow* row, const ImguiSettingRow* anti_aliasing,
                            const ImguiSettingRow* upscaler);

/* The card starts of a settings page: out gets the index of the first shown row of each card, up to max, and
   the count is returned. Rows in sequence with the same group title form one card; a row with no group joins
   the card of the row before it; a row whose shown flag is 0 starts and ends no card. A NULL row list has no
   card. */
int menu_settings_cards(const ImguiSettingRow* rows, const int* shown, int count, int* out, int max);

/* The number of shadow quality presets. */
int menu_shadow_preset_count(void);

/* Preset i: its name and its 3 values. 1, or 0 for an index out of range or a NULL output. */
int menu_shadow_preset_get(int i, const char** name, float* distance, float* sharp_range, int* resolution);

/* The index of the preset that the 3 values match, or -1 when none matches. A float matches when its difference
   is less than 0.005; a value that is not finite matches nothing. The resolution must be equal. */
int menu_shadow_preset_index(float distance, float sharp_range, int resolution);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#include "nx/gpu/vk/menu_rows.h"

namespace menu {

/* The row kind of a settings row, from its widget; false for an unsupported or NULL row. */
bool MenuRowKindOfSetting(const ImguiSettingRow* row, MenuRowKind* kind);

/* The upscaler values (ARCEUS_UPSCALER_*): Off, DLSS, FSR, XeSS and Spatial. */
inline constexpr int kMenuUpscalerValueCount = 5;

/* The facts that a choice disabled rule reads, filled by the caller from the runtime: for each upscaler value,
   1 when its library is beside the program, and the render_resolution row value. */
struct MenuChoiceFacts {
    bool upscaler_library[kMenuUpscalerValueCount] = {};
    int render_resolution = 1;
};

/* The disabled state of choice value of the row with key key: an upscaler choice whose library is not beside
   the program, or an upscaling quality choice not usable at render_resolution. A key with no choice rule or a
   NULL key is not disabled. */
bool MenuChoiceDisabled(const char* key, int value, const MenuChoiceFacts& facts);

/* The disabled state of the whole row with key key: a dlss_preset row whose DLSS library is not beside the
   program. A key with no row rule or a NULL key is not disabled. */
bool MenuRowDisabled(const char* key, const MenuChoiceFacts& facts);

/* One entry of the models' row order: a row of the model, or its custom row after it. */
struct MenuModelRow {
    int index;
    bool custom;
    const char* group;
};

/* The keys of the shown rows that MenuModelRows dropped because no widget draws them. keys is the caller's
   array of at least max entries; count is the count of dropped rows, even above max. */
struct MenuModelDrops {
    const char** keys = nullptr;
    int max = 0;
    int count = 0;
};

/* The shown and supported rows in their order, each followed by its custom entry when its custom flag
   is set; group is set only on the first entry of a group. Returns the written count (at most max). A shown
   row with no widget is not in the rows and its key goes to drops when drops is not NULL. */
int MenuModelRows(const ImguiSettingRow* rows, const int* shown, const int* custom, int count,
                  MenuModelRow* out, int max, MenuModelDrops* drops = nullptr);

/* The note line of a supporting pane for a row: locked, then blocked, then restart, then startup, else at once. A NULL row
   is blocked only when blocked is set. */
enum class MenuPaneNote { kAtOnce, kAfterRestart, kSavedAfterRestart, kHeld, kBlocked };
MenuPaneNote MenuPaneNoteOf(const ImguiSettingRow* row, bool blocked);

} // namespace menu
#endif
