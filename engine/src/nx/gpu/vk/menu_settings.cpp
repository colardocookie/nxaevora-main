// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The engine menu's settings pages read these rules (menu_settings.h). A row of
// the settings model picks its widget from the model alone, so the pages show
// every row the model has.

#include "nx/gpu/vk/menu_settings.h"
// arceus_graphics.h holds C functions and has no extern "C" guard: a C++ unit needs the block.
extern "C" {
#include "nx/runtime/arceus_graphics.h"
}

#include <cmath>
#include <cstddef>
#include <cstring>

// The facts list every upscaler value (ARCEUS_UPSCALER_OFF to ARCEUS_UPSCALER_SPATIAL).
static_assert(ARCEUS_UPSCALER_SPATIAL + 1 == menu::kMenuUpscalerValueCount,
              "the upscaler facts list every value");

namespace {

constexpr int kSliderMaxSteps = 64;
constexpr float kShadowFloatTolerance = 0.005f;

struct ShadowPreset {
    const char* name;
    float distance;
    float sharp_range;
    int resolution;
};

// The shadow quality presets in menu order: name, draw distance, sharp range and resolution choice.
constexpr ShadowPreset kShadowPresets[] = {
    {"Original", 1.0f, 1.0f, 0},
    {"Medium", 2.0f, 1.0f, 1},
    {"High", 2.0f, 1.0f, 2},
    {"Ultra", 3.0f, 1.5f, 2},
    {"Max", 4.0f, 1.5f, 2},
};
constexpr int kShadowPresetCount = static_cast<int>(sizeof kShadowPresets / sizeof kShadowPresets[0]);

// The value of the word wanted in a row's words, from its lo and step: true when the row has it.
bool WordValue(const ImguiSettingRow* row, const char* wanted, int* value) {
    if (row == nullptr || row->words == nullptr || wanted == nullptr || value == nullptr) return false;
    const int step = row->step > 0 ? row->step : 1;
    const std::size_t wanted_length = std::strlen(wanted);
    int index = 0;
    for (const char* at = row->words; *at; ++index) {
        const char* end = std::strchr(at, '|');
        const std::size_t length = end != nullptr ? static_cast<std::size_t>(end - at) : std::strlen(at);
        if (length == wanted_length && std::strncmp(at, wanted, length) == 0) {
            *value = static_cast<int>(row->lo) + index * step;
            return true;
        }
        if (end == nullptr) break;
        at = end + 1;
    }
    return false;
}

} // namespace

extern "C" int menu_settings_widget(const ImguiSettingRow* row) {
    if (row == nullptr) return MENU_WIDGET_UNSUPPORTED;
    if (row->presets > 0) return MENU_WIDGET_COMBO;
    // An int from 0 to 1 whose two words are Off and On is the switch, before the words' combo rule.
    if (row->type == IMGUI_SETTING_INT && row->lo == 0.0 && row->hi == 1.0 && row->has_words &&
        row->words != nullptr && std::strcmp(row->words, "Off|On") == 0)
        return MENU_WIDGET_SWITCH;
    if (row->has_words && (row->type == IMGUI_SETTING_INT || row->type == IMGUI_SETTING_TEXT))
        return MENU_WIDGET_COMBO;
    if (row->type == IMGUI_SETTING_INT && row->lo == 0.0 && row->hi == 1.0) return MENU_WIDGET_SWITCH;
    if (row->type == IMGUI_SETTING_FLOAT) {
        // A float whose range is real takes the float slider; presets and a single value have their own widget above.
        if (std::isfinite(row->lo) && std::isfinite(row->hi) && row->lo < row->hi) return MENU_WIDGET_SLIDER_FLOAT;
        return MENU_WIDGET_UNSUPPORTED;
    }
    if (row->type == IMGUI_SETTING_INT) {
        // A step of 0 or less has no slider: the number field takes the value.
        if (row->lo <= row->hi && row->step > 0) {
            const double steps = (row->hi - row->lo) / static_cast<double>(row->step);
            if (steps <= static_cast<double>(kSliderMaxSteps)) return MENU_WIDGET_SLIDER;
        }
        return MENU_WIDGET_NUMBER;
    }
    if (row->type == IMGUI_SETTING_TEXT) return MENU_WIDGET_TEXT_FIELD;
    return MENU_WIDGET_UNSUPPORTED;
}

extern "C" int menu_settings_row_shown(const ImguiSettingRow* row, const ImguiSettingRow* anti_aliasing,
                                       const ImguiSettingRow* upscaler) {
    if (row == nullptr || row->key == nullptr) return 1;
    const bool upscaler_row = std::strcmp(row->key, "upscaler") == 0;
    const bool quality_row = std::strcmp(row->key, "upscaling_quality") == 0;
    const bool preset_row = std::strcmp(row->key, "dlss_preset") == 0;
    if (!upscaler_row && !quality_row && !preset_row) return 1;
    int taa = 0;
    if (anti_aliasing == nullptr || !WordValue(anti_aliasing, "TAA", &taa) || anti_aliasing->ivalue != taa)
        return 0;
    if (upscaler_row) return 1;
    if (preset_row) return upscaler != nullptr && upscaler->ivalue == ARCEUS_UPSCALER_DLSS;
    return upscaler != nullptr && arceus_graphics_upscaler_active(upscaler->ivalue);
}

extern "C" int menu_settings_cards(const ImguiSettingRow* rows, const int* shown, int count, int* out, int max) {
    if (rows == nullptr || count <= 0) return 0;
    int cards = 0;
    const char* card_group = nullptr;
    bool have_card = false;
    for (int i = 0; i < count; ++i) {
        if (shown != nullptr && !shown[i]) continue;
        const char* group = rows[i].group;
        const bool new_card =
            !have_card || (group != nullptr && (card_group == nullptr || std::strcmp(group, card_group) != 0));
        if (!new_card) continue;
        if (out != nullptr && cards < max) out[cards] = i;
        ++cards;
        card_group = group;
        have_card = true;
    }
    return cards;
}

extern "C" int menu_shadow_preset_count(void) { return kShadowPresetCount; }

extern "C" int menu_shadow_preset_get(int i, const char** name, float* distance, float* sharp_range,
                                      int* resolution) {
    if (i < 0 || i >= kShadowPresetCount || name == nullptr || distance == nullptr || sharp_range == nullptr ||
        resolution == nullptr)
        return 0;
    *name = kShadowPresets[i].name;
    *distance = kShadowPresets[i].distance;
    *sharp_range = kShadowPresets[i].sharp_range;
    *resolution = kShadowPresets[i].resolution;
    return 1;
}

extern "C" int menu_shadow_preset_index(float distance, float sharp_range, int resolution) {
    if (!std::isfinite(distance) || !std::isfinite(sharp_range)) return -1;
    for (int i = 0; i < kShadowPresetCount; ++i) {
        if (std::fabs(distance - kShadowPresets[i].distance) >= kShadowFloatTolerance) continue;
        if (std::fabs(sharp_range - kShadowPresets[i].sharp_range) >= kShadowFloatTolerance) continue;
        if (resolution != kShadowPresets[i].resolution) continue;
        return i;
    }
    return -1;
}

namespace menu {

bool MenuChoiceDisabled(const char* key, int value, const MenuChoiceFacts& facts) {
    if (key == nullptr) return false;
    if (std::strcmp(key, "upscaler") == 0)
        return value >= 0 && value < kMenuUpscalerValueCount && !facts.upscaler_library[value];
    if (std::strcmp(key, "upscaling_quality") == 0)
        return arceus_graphics_quality_usable(value, facts.render_resolution) == 0;
    return false;
}

bool MenuRowDisabled(const char* key, const MenuChoiceFacts& facts) {
    if (key == nullptr) return false;
    if (std::strcmp(key, "dlss_preset") == 0) return !facts.upscaler_library[ARCEUS_UPSCALER_DLSS];
    return false;
}

bool MenuRowKindOfSetting(const ImguiSettingRow* row, MenuRowKind* kind) {
    if (row == nullptr || kind == nullptr) return false;
    switch (menu_settings_widget(row)) {
        case MENU_WIDGET_SWITCH: *kind = MenuRowKind::kSwitch; return true;
        case MENU_WIDGET_COMBO: *kind = MenuRowKind::kDropdown; return true;
        case MENU_WIDGET_SLIDER:
        case MENU_WIDGET_SLIDER_FLOAT: *kind = MenuRowKind::kSlider; return true;
        case MENU_WIDGET_NUMBER: *kind = MenuRowKind::kNumber; return true;
        case MENU_WIDGET_TEXT_FIELD: *kind = MenuRowKind::kText; return true;
        case MENU_WIDGET_TEXT_ONLY: *kind = MenuRowKind::kValue; return true;
        case MENU_WIDGET_UNSUPPORTED: return false;
    }
    return false;
}

int MenuModelRows(const ImguiSettingRow* rows, const int* shown, const int* custom, int count,
                  MenuModelRow* out, int max, MenuModelDrops* drops) {
    if (drops != nullptr) drops->count = 0;
    if (rows == nullptr || shown == nullptr || out == nullptr || count <= 0 || max <= 0) return 0;
    int written = 0;
    const char* group = nullptr;
    for (int i = 0; i < count && written < max; ++i) {
        if (!shown[i]) continue;
        MenuRowKind kind = MenuRowKind::kValue;
        if (!MenuRowKindOfSetting(&rows[i], &kind)) {
            if (drops != nullptr) {
                if (drops->keys != nullptr && drops->count < drops->max) drops->keys[drops->count] = rows[i].key;
                ++drops->count;
            }
            continue;
        }
        const char* title = rows[i].group;
        if (title != nullptr) {
            if (group == nullptr || std::strcmp(title, group) != 0) {
                out[written].index = i;
                out[written].custom = false;
                out[written].group = title;
                ++written;
                group = title;
                if (written >= max) break;
            } else {
                out[written].index = i;
                out[written].custom = false;
                out[written].group = nullptr;
                ++written;
            }
        } else {
            out[written].index = i;
            out[written].custom = false;
            out[written].group = nullptr;
            ++written;
        }
        if (written >= max) break;
        if (custom != nullptr && custom[i]) {
            out[written].index = i;
            out[written].custom = true;
            out[written].group = nullptr;
            ++written;
        }
    }
    return written;
}

MenuPaneNote MenuPaneNoteOf(const ImguiSettingRow* row, bool blocked) {
    if (row == nullptr) return blocked ? MenuPaneNote::kBlocked : MenuPaneNote::kAtOnce;
    if ((row->flags & IMGUI_SETTING_LOCKED) != 0) return MenuPaneNote::kHeld;
    if (blocked) return MenuPaneNote::kBlocked;
    if ((row->flags & IMGUI_SETTING_RESTART) != 0) return MenuPaneNote::kSavedAfterRestart;
    if ((row->flags & IMGUI_SETTING_STARTUP) != 0) return MenuPaneNote::kAfterRestart;
    return MenuPaneNote::kAtOnce;
}

} // namespace menu
