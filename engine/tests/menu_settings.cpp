// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The engine menu's settings pages' pure rules (src/nx/gpu/vk/menu_settings.cpp):
// the widget of a row, the rows that an anti-aliasing and upscaler value hide,
// the two groups of the Performance page. Every expected value comes from the
// decisions: presets before the Off|On switch before the other words before the
// slider before the number field, 64 slider steps and not 65, the five main
// keys in their order and the other rows in model order.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "nx/gpu/vk/menu_settings.h"

extern "C" {
#include "nx/runtime/arceus_graphics.h"
}

namespace {

void Check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::exit(1);
}

ImguiSettingRow Row(int type, double lo, double hi, int step, int has_words, int presets,
                    const char* words = nullptr) {
    ImguiSettingRow row{};
    row.key = "key";
    row.name = "Key";
    row.help = "";
    row.type = type;
    row.lo = lo;
    row.hi = hi;
    row.step = step;
    row.has_words = has_words;
    row.words = words;
    row.presets = presets;
    return row;
}

void CheckWidget(const ImguiSettingRow& row, int expected, const char* what) {
    Check(menu_settings_widget(&row) == expected, what);
}

void CheckChoice(const char* key, int value, const menu::MenuChoiceFacts& facts, bool expected,
                 const char* what) {
    Check(menu::MenuChoiceDisabled(key, value, facts) == expected, what);
}

void CheckRowDisabled(const char* key, const menu::MenuChoiceFacts& facts, bool expected, const char* what) {
    Check(menu::MenuRowDisabled(key, facts) == expected, what);
}

void CheckKind(const ImguiSettingRow& row, bool ok, menu::MenuRowKind expected, const char* what) {
    menu::MenuRowKind kind = menu::MenuRowKind::kValue;
    Check(menu::MenuRowKindOfSetting(&row, &kind) == ok, what);
    if (ok) Check(kind == expected, what);
}

bool GroupIs(const menu::MenuModelRow& row, const char* expected) {
    if (expected == nullptr) return row.group == nullptr;
    return row.group != nullptr && std::strcmp(row.group, expected) == 0;
}

void CheckShadowPreset(int index, const char* name, float distance, float sharp_range, int resolution,
                       const char* what) {
    const char* got_name = nullptr;
    float got_distance = 0.0f;
    float got_sharp_range = 0.0f;
    int got_resolution = 0;
    Check(menu_shadow_preset_get(index, &got_name, &got_distance, &got_sharp_range, &got_resolution) != 0, what);
    Check(std::strcmp(got_name, name) == 0, what);
    Check(got_distance == distance && got_sharp_range == sharp_range && got_resolution == resolution, what);
    Check(menu_shadow_preset_index(distance, sharp_range, resolution) == index, what);
}

} // namespace

int main() {
    // Decision 5: presets first, then words, then the 0/1 switch, then the slider, then the number field.
    CheckWidget(Row(IMGUI_SETTING_INT, 10, 1000, 1, 0, 7), MENU_WIDGET_COMBO, "a row with presets is a combo");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 3, 1, 1, 0), MENU_WIDGET_COMBO, "an int with words is a combo");
    CheckWidget(Row(IMGUI_SETTING_TEXT, 0, 0, 1, 1, 0), MENU_WIDGET_COMBO, "a text with words is a combo");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 1, 1, 0, 0), MENU_WIDGET_SWITCH, "an int from 0 to 1 is a switch");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 1, 1, 1, 0, "Off|On"), MENU_WIDGET_SWITCH,
                "an int from 0 to 1 with the words Off|On is a switch");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 1, 1, 1, 3, "Off|On"), MENU_WIDGET_COMBO,
                "an int from 0 to 1 with Off|On and presets stays a combo");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 1, 1, 1, 0, "Low|High"), MENU_WIDGET_COMBO,
                "an int from 0 to 1 with other two words stays a combo");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 2, 1, 1, 0, "Off|On"), MENU_WIDGET_COMBO,
                "an int from 0 to 2 with words stays a combo");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 10, 1, 0, 0), MENU_WIDGET_SLIDER, "a short int range is a slider");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 100, 1, 0, 0), MENU_WIDGET_NUMBER, "a long int range is a number field");
    CheckWidget(Row(IMGUI_SETTING_FLOAT, 0, 1, 1, 0, 0), MENU_WIDGET_SLIDER_FLOAT, "a float with a range is a slider");
    CheckWidget(Row(IMGUI_SETTING_TEXT, 0, 0, 1, 0, 0), MENU_WIDGET_TEXT_FIELD, "a text with no words is a text field");
    CheckWidget(Row(IMGUI_SETTING_TEXT, 0, 0, 1, 1, 0), MENU_WIDGET_COMBO, "a text with words stays a combo");
    Check(menu_settings_widget(nullptr) == MENU_WIDGET_UNSUPPORTED, "a null row has no widget");

    // A float row: a real range is the slider, presets keep the combo, and no range has no widget.
    CheckWidget(Row(IMGUI_SETTING_FLOAT, 0.0, 2.0, 1, 0, 0), MENU_WIDGET_SLIDER_FLOAT, "a float 0 to 2 is a slider");
    CheckWidget(Row(IMGUI_SETTING_FLOAT, 0.1, 5.0, 1, 0, 0), MENU_WIDGET_SLIDER_FLOAT, "a float 0.1 to 5 is a slider");
    CheckWidget(Row(IMGUI_SETTING_FLOAT, 0, 2, 1, 0, 3), MENU_WIDGET_COMBO, "a float with presets is a combo");
    CheckWidget(Row(IMGUI_SETTING_FLOAT, 1, 1, 1, 0, 0), MENU_WIDGET_UNSUPPORTED,
                "a float without a range has no widget");
    CheckWidget(Row(IMGUI_SETTING_FLOAT, 2, 1, 1, 0, 0), MENU_WIDGET_UNSUPPORTED,
                "a turned float range has no widget");
    CheckWidget(Row(IMGUI_SETTING_FLOAT, 0, HUGE_VAL, 1, 0, 0), MENU_WIDGET_UNSUPPORTED,
                "an endless float range has no widget");
    CheckWidget(Row(IMGUI_SETTING_FLOAT, -HUGE_VAL, 1, 1, 0, 0), MENU_WIDGET_UNSUPPORTED,
                "a float from -inf has no widget");

    // The edge of the slider: 64 steps is a slider, 65 is a number field. A step of 0 does not divide.
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 640, 10, 0, 0), MENU_WIDGET_SLIDER, "64 steps is a slider");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 650, 10, 0, 0), MENU_WIDGET_NUMBER, "65 steps is a number field");
    CheckWidget(Row(IMGUI_SETTING_INT, 0, 10, 0, 0, 0), MENU_WIDGET_NUMBER, "a step of 0 is a number field");

    // Decision 5 of the task: the upscaler rows show only for TAA, and the quality row only while the upscaler is not Off.
    {
        ImguiSettingRow anti_aliasing = Row(IMGUI_SETTING_INT, 0, 3, 1, 1, 0, "Off|FXAA|SMAA|TAA");
        anti_aliasing.key = "anti_aliasing";
        ImguiSettingRow upscaler = Row(IMGUI_SETTING_INT, 0, 4, 1, 1, 0, "Off|DLSS|FSR|XeSS|Spatial");
        upscaler.key = "upscaler";
        ImguiSettingRow upscaler_row = upscaler;
        upscaler_row.key = "upscaler";
        ImguiSettingRow quality_row = upscaler;
        quality_row.key = "upscaling_quality";
        ImguiSettingRow preset_row = upscaler;
        preset_row.key = "dlss_preset";
        for (int aa = 0; aa < 4; ++aa) {
            anti_aliasing.ivalue = aa;
            for (int up = 0; up < 5; ++up) {
                upscaler.ivalue = up;
                const bool taa = aa == 3;
                Check((menu_settings_row_shown(&upscaler_row, &anti_aliasing, &upscaler) != 0) == taa,
                      "the upscaler row shows only for TAA");
                Check((menu_settings_row_shown(&quality_row, &anti_aliasing, &upscaler) != 0) == (taa && up != 0),
                      "the quality row shows only for TAA and an upscaler that is not Off");
                Check((menu_settings_row_shown(&preset_row, &anti_aliasing, &upscaler) != 0) == (taa && up == 1),
                      "the preset row shows only for TAA and DLSS");
            }
        }
        Check(menu_settings_row_shown(&anti_aliasing, &anti_aliasing, &upscaler) != 0,
              "another row of the page shows");
        anti_aliasing.ivalue = 3;
        Check(menu_settings_row_shown(&preset_row, &anti_aliasing, nullptr) == 0,
              "the preset row does not show without an upscaler row");
    }

    // Disabled choices: each expected value is the result of the rule that engine_menu.cpp held.
    {
        menu::MenuChoiceFacts facts{};
        for (int value = 0; value < menu::kMenuUpscalerValueCount; ++value) facts.upscaler_library[value] = true;
        facts.render_resolution = 1;

        // Old rule (BuildIntWordsChoices): the upscaler row's choice is disabled when !UpscalerLibraryBesideProgram.
        facts.upscaler_library[ARCEUS_UPSCALER_DLSS] = false;
        CheckChoice("upscaler", ARCEUS_UPSCALER_DLSS, facts, true,
                    "an upscaler choice with no library beside the program is disabled");
        facts.upscaler_library[ARCEUS_UPSCALER_DLSS] = true;
        CheckChoice("upscaler", ARCEUS_UPSCALER_DLSS, facts, false,
                    "an upscaler choice with its library beside the program is not disabled");

        // Old rule (BuildIntWordsChoices): a quality choice is disabled when !arceus_graphics_quality_usable(value, 2).
        facts.render_resolution = 2;
        CheckChoice("upscaling_quality", ARCEUS_UPSCALING_QUALITY_ULTRA_PERFORMANCE, facts, true,
                    "an unusable upscaling quality is disabled");
        facts.render_resolution = 0;
        CheckChoice("upscaling_quality", ARCEUS_UPSCALING_QUALITY_QUALITY, facts, false,
                    "a usable upscaling quality is not disabled");

        facts.upscaler_library[ARCEUS_UPSCALER_DLSS] = false;
        CheckChoice("dlss_preset", ARCEUS_DLSS_PRESET_K, facts, false,
                    "a dlss_preset choice has no choice rule");

        CheckChoice("fps_limit", 60, facts, false, "a key with no choice rule is not disabled");
        CheckChoice(nullptr, 0, facts, false, "a NULL key is not a disabled choice");

        // Old rule (BuildSettingMenuItem): a dlss_preset row is disabled when !UpscalerLibraryBesideProgram(DLSS).
        CheckRowDisabled("dlss_preset", facts, true, "a dlss_preset row with no DLSS library is disabled");
        facts.upscaler_library[ARCEUS_UPSCALER_DLSS] = true;
        CheckRowDisabled("dlss_preset", facts, false, "a dlss_preset row with the DLSS library is not disabled");
        CheckRowDisabled("fps_limit", facts, false, "a key with no row rule is not disabled");
        CheckRowDisabled(nullptr, facts, false, "a NULL key is not a disabled row");
    }

    // Card 2 of the change: rows in sequence with the same group title, a row with no group, and hidden rows.
    {
        int starts[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
        const char* a = "A";
        const char* b = "B";
        const char* run[4] = {a, a, nullptr, b};
        ImguiSettingRow run_rows[4]{};
        for (int i = 0; i < 4; ++i) run_rows[i].group = run[i];
        const int shown_run[4] = {1, 1, 1, 1};
        Check(menu_settings_cards(run_rows, shown_run, 4, starts, 8) == 2,
              "a row with no group joins the card of the row before it");
        Check(starts[0] == 0 && starts[1] == 3, "a new group starts a card");

        const char* hidden_first_groups[3] = {a, a, b};
        ImguiSettingRow hidden_first[3]{};
        for (int i = 0; i < 3; ++i) hidden_first[i].group = hidden_first_groups[i];
        const int shown_hidden_first[3] = {0, 1, 1};
        Check(menu_settings_cards(hidden_first, shown_hidden_first, 3, starts, 8) == 2,
              "a hidden first row of a group starts no card");
        Check(starts[0] == 1 && starts[1] == 2, "the card starts at the first shown row of the group");

        const char* middle_hidden_groups[3] = {a, b, a};
        ImguiSettingRow middle_hidden[3]{};
        for (int i = 0; i < 3; ++i) middle_hidden[i].group = middle_hidden_groups[i];
        const int shown_middle_hidden[3] = {1, 0, 1};
        Check(menu_settings_cards(middle_hidden, shown_middle_hidden, 3, starts, 8) == 1 && starts[0] == 0,
              "a hidden row ends no card");

        ImguiSettingRow plain[3]{};
        const int shown_plain[3] = {1, 1, 1};
        Check(menu_settings_cards(plain, shown_plain, 3, starts, 8) == 1 && starts[0] == 0,
              "a page with no group has one card");
        Check(menu_settings_cards(nullptr, shown_plain, 3, starts, 8) == 0, "no rows give no card");

        const char* hidden_groups[3] = {a, b, a};
        ImguiSettingRow all_hidden[3]{};
        for (int i = 0; i < 3; ++i) all_hidden[i].group = hidden_groups[i];
        const int shown_none[3] = {0, 0, 0};
        Check(menu_settings_cards(all_hidden, shown_none, 3, starts, 8) == 0, "all rows hidden give no card");

        int small[3] = {-1, -1, -1};
        const int shown_all[3] = {1, 1, 1};
        Check(menu_settings_cards(all_hidden, shown_all, 3, small, 2) == 3,
              "a max below the card count gives the full count");
        Check(small[0] == 0 && small[1] == 1 && small[2] == -1, "only max starts are written");
    }

    // Decision 1: the 5 shadow quality presets, their names, their 3 values and their indexes.
    Check(menu_shadow_preset_count() == 5, "five shadow quality presets");
    CheckShadowPreset(0, "Original", 1.0f, 1.0f, 0, "Original");
    CheckShadowPreset(1, "Medium", 2.0f, 1.0f, 1, "Medium");
    CheckShadowPreset(2, "High", 2.0f, 1.0f, 2, "High");
    CheckShadowPreset(3, "Ultra", 3.0f, 1.5f, 2, "Ultra");
    CheckShadowPreset(4, "Max", 4.0f, 1.5f, 2, "Max");

    // One changed value of each preset, one at a time, gives no match.
    Check(menu_shadow_preset_index(1.5f, 1.0f, 0) == -1, "Original with another distance");
    Check(menu_shadow_preset_index(1.0f, 1.25f, 0) == -1, "Original with another sharp range");
    Check(menu_shadow_preset_index(1.0f, 1.0f, 1) == -1, "Original with another resolution");
    Check(menu_shadow_preset_index(2.5f, 1.0f, 1) == -1, "Medium with another distance");
    Check(menu_shadow_preset_index(2.0f, 1.25f, 1) == -1, "Medium with another sharp range");
    Check(menu_shadow_preset_index(2.0f, 1.0f, 0) == -1, "Medium with another resolution");
    Check(menu_shadow_preset_index(2.5f, 1.0f, 2) == -1, "High with another distance");
    Check(menu_shadow_preset_index(2.0f, 1.25f, 2) == -1, "High with another sharp range");
    Check(menu_shadow_preset_index(2.0f, 1.0f, 0) == -1, "High with another resolution");
    Check(menu_shadow_preset_index(3.5f, 1.5f, 2) == -1, "Ultra with another distance");
    Check(menu_shadow_preset_index(3.0f, 1.25f, 2) == -1, "Ultra with another sharp range");
    Check(menu_shadow_preset_index(3.0f, 1.5f, 1) == -1, "Ultra with another resolution");
    Check(menu_shadow_preset_index(3.5f, 1.5f, 2) == -1, "Max with another distance");
    Check(menu_shadow_preset_index(4.0f, 1.25f, 2) == -1, "Max with another sharp range");
    Check(menu_shadow_preset_index(4.0f, 1.5f, 1) == -1, "Max with another resolution");

    // Medium and High differ in the resolution only: each gives its own index.
    Check(menu_shadow_preset_index(2.0f, 1.0f, 1) == 1, "Medium from its resolution");
    Check(menu_shadow_preset_index(2.0f, 1.0f, 2) == 2, "High from its resolution");

    // A difference of 0.004 matches; 0.006 does not, on both floats and in both directions.
    Check(menu_shadow_preset_index(1.004f, 1.0f, 0) == 0, "distance 0.004 above Original");
    Check(menu_shadow_preset_index(0.996f, 1.0f, 0) == 0, "distance 0.004 below Original");
    Check(menu_shadow_preset_index(1.006f, 1.0f, 0) == -1, "distance 0.006 above Original");
    Check(menu_shadow_preset_index(0.994f, 1.0f, 0) == -1, "distance 0.006 below Original");
    Check(menu_shadow_preset_index(1.0f, 1.004f, 0) == 0, "sharp range 0.004 above Original");
    Check(menu_shadow_preset_index(1.0f, 0.996f, 0) == 0, "sharp range 0.004 below Original");
    Check(menu_shadow_preset_index(1.0f, 1.006f, 0) == -1, "sharp range 0.006 above Original");
    Check(menu_shadow_preset_index(1.0f, 0.994f, 0) == -1, "sharp range 0.006 below Original");

    // NaN and infinity give no match.
    Check(menu_shadow_preset_index(NAN, 1.0f, 0) == -1, "a NaN distance");
    Check(menu_shadow_preset_index(1.0f, NAN, 0) == -1, "a NaN sharp range");
    Check(menu_shadow_preset_index(INFINITY, 1.0f, 0) == -1, "an endless distance");
    Check(menu_shadow_preset_index(1.0f, -INFINITY, 0) == -1, "a negative endless sharp range");

    // An index out of range or a NULL output gives 0 and writes no output.
    {
        const char* name = "same";
        float distance = 7.0f;
        float sharp_range = 8.0f;
        int resolution = 9;
        Check(menu_shadow_preset_get(-1, &name, &distance, &sharp_range, &resolution) == 0, "index -1");
        Check(menu_shadow_preset_get(5, &name, &distance, &sharp_range, &resolution) == 0, "index 5");
        Check(std::strcmp(name, "same") == 0 && distance == 7.0f && sharp_range == 8.0f && resolution == 9,
              "an index out of range writes no output");
        Check(menu_shadow_preset_get(0, nullptr, &distance, &sharp_range, &resolution) == 0, "a NULL name");
        Check(menu_shadow_preset_get(0, &name, nullptr, &sharp_range, &resolution) == 0, "a NULL distance");
        Check(menu_shadow_preset_get(0, &name, &distance, nullptr, &resolution) == 0, "a NULL sharp range");
        Check(menu_shadow_preset_get(0, &name, &distance, &sharp_range, nullptr) == 0, "a NULL resolution");
        Check(std::strcmp(name, "same") == 0 && distance == 7.0f && sharp_range == 8.0f && resolution == 9,
              "a NULL output writes no output");
    }

    // Row kinds of the settings widgets.
    {
        CheckKind(Row(IMGUI_SETTING_INT, 10, 1000, 1, 0, 7), true, menu::MenuRowKind::kDropdown,
                  "presets row is a dropdown");
        CheckKind(Row(IMGUI_SETTING_INT, 0, 3, 1, 1, 0), true, menu::MenuRowKind::kDropdown,
                  "int words row is a dropdown");
        CheckKind(Row(IMGUI_SETTING_INT, 0, 1, 1, 0, 0), true, menu::MenuRowKind::kSwitch,
                  "int 0..1 row is a switch");
        CheckKind(Row(IMGUI_SETTING_INT, 0, 10, 1, 0, 0), true, menu::MenuRowKind::kSlider,
                  "short int row is a slider");
        CheckKind(Row(IMGUI_SETTING_FLOAT, 0, 2, 1, 0, 0), true, menu::MenuRowKind::kSlider,
                  "float range row is a slider");
        CheckKind(Row(IMGUI_SETTING_INT, 0, 100, 1, 0, 0), true, menu::MenuRowKind::kNumber,
                  "long int row is a number");
        CheckKind(Row(IMGUI_SETTING_TEXT, 0, 0, 1, 0, 0), true, menu::MenuRowKind::kText,
                  "text row is a text row");
        CheckKind(Row(IMGUI_SETTING_FLOAT, 1, 1, 1, 0, 0), false, menu::MenuRowKind::kValue,
                  "unsupported row has no kind");
        menu::MenuRowKind kind = menu::MenuRowKind::kValue;
        Check(!menu::MenuRowKindOfSetting(nullptr, &kind), "NULL row has no kind");
    }

    // Model row order, groups and custom rows.
    {
        const char* a = "A";
        const char* b = "B";
        const char* groups[4] = {a, a, nullptr, b};
        ImguiSettingRow rows[4];
        for (int i = 0; i < 4; ++i) {
            rows[i] = Row(IMGUI_SETTING_INT, 0, 10, 1, 0, 0);
            rows[i].group = groups[i];
        }
        const int all[4] = {1, 1, 1, 1};
        menu::MenuModelRow out[8] = {};
        Check(menu::MenuModelRows(rows, all, nullptr, 4, out, 8) == 4, "four shown rows give four entries");
        Check(out[0].index == 0 && !out[0].custom && GroupIs(out[0], "A"), "first group title is A");
        Check(out[1].index == 1 && !out[1].custom && GroupIs(out[1], nullptr), "same title has no title");
        Check(out[2].index == 2 && !out[2].custom && GroupIs(out[2], nullptr), "no group joins previous");
        Check(out[3].index == 3 && !out[3].custom && GroupIs(out[3], "B"), "group B starts with B");

        const int hidden_first[4] = {0, 1, 1, 1};
        Check(menu::MenuModelRows(rows, hidden_first, nullptr, 4, out, 8) == 3,
              "a hidden first row gives three entries");
        Check(out[0].index == 1 && GroupIs(out[0], "A"), "hidden first row: second row has title A");
        Check(out[1].index == 2 && GroupIs(out[1], nullptr), "hidden first row: no group row has no title");
        Check(out[2].index == 3 && GroupIs(out[2], "B"), "hidden first row: B keeps its title");

        ImguiSettingRow first_plain[2] = {rows[0], rows[0]};
        first_plain[0].group = nullptr;
        first_plain[1].group = a;
        const int two[2] = {1, 1};
        Check(menu::MenuModelRows(first_plain, two, nullptr, 2, out, 8) == 2,
              "no group then A gives two entries");
        Check(GroupIs(out[0], nullptr) && GroupIs(out[1], "A"), "no group then A has titles NULL, A");

        const int second_custom[4] = {0, 1, 0, 0};
        Check(menu::MenuModelRows(rows, all, second_custom, 4, out, 8) == 5,
              "custom on the second row adds one entry");
        Check(out[1].index == 1 && !out[1].custom, "second row entry stays before its custom entry");
        Check(out[2].index == 1 && out[2].custom && GroupIs(out[2], nullptr),
              "custom entry follows with same index and no group");
        Check(out[3].index == 2 && GroupIs(out[3], nullptr), "entries after custom row keep their order");

        const int last_custom[2] = {0, 1};
        menu::MenuModelRow last_out[4] = {};
        Check(menu::MenuModelRows(first_plain, two, last_custom, 2, last_out, 4) == 3,
              "custom on the last row is still there");
        Check(last_out[2].index == 1 && last_out[2].custom && GroupIs(last_out[2], nullptr),
              "last custom entry has its row index");

        const int hidden_second[2] = {1, 0};
        const int hidden_custom[2] = {0, 1};
        Check(menu::MenuModelRows(first_plain, hidden_second, hidden_custom, 2, out, 8) == 1,
              "hidden row with a custom flag gives no entry");
        Check(out[0].index == 0 && !out[0].custom, "only the shown row is written");

        ImguiSettingRow with_unsupported[3] = {
            Row(IMGUI_SETTING_INT, 0, 10, 1, 0, 0),
            Row(IMGUI_SETTING_FLOAT, 1, 1, 1, 0, 0),
            Row(IMGUI_SETTING_INT, 0, 10, 1, 0, 0),
        };
        for (int i = 0; i < 3; ++i) with_unsupported[i].group = a;
        const int three[3] = {1, 1, 1};
        Check(menu::MenuModelRows(with_unsupported, three, nullptr, 3, out, 8) == 2,
              "unsupported row between two rows of A gives two entries");
        Check(out[0].index == 0 && GroupIs(out[0], "A"), "first A row has title A");
        Check(out[1].index == 2 && GroupIs(out[1], nullptr), "second A row has no second title A");

        for (int i = 0; i < 4; ++i) {
            out[i].index = -99;
            out[i].custom = true;
            out[i].group = b;
        }
        Check(menu::MenuModelRows(rows, all, nullptr, 4, out, 2) == 2, "max 2 gives two entries");
        Check(out[0].index == 0 && out[1].index == 1, "max 2 writes the first two entries");
        Check(out[2].index == -99 && out[2].custom && out[2].group == b,
              "max 2 writes nothing behind the entries");
        Check(menu::MenuModelRows(nullptr, all, nullptr, 4, out, 8) == 0, "NULL rows give 0");
        Check(menu::MenuModelRows(rows, nullptr, nullptr, 4, out, 8) == 0, "NULL shown gives 0");
        Check(menu::MenuModelRows(rows, all, nullptr, 4, nullptr, 8) == 0, "NULL out gives 0");
    }

    // Dropped model rows: a shown row with no widget leaves the rows and reports its key to the caller.
    {
        ImguiSettingRow two_rows[2] = {
            Row(IMGUI_SETTING_INT, 0, 10, 1, 0, 0),
            Row(IMGUI_SETTING_FLOAT, 1, 1, 1, 0, 0),
        };
        two_rows[0].key = "kept";
        two_rows[1].key = "dropped";
        const int both_shown[2] = {1, 1};
        menu::MenuModelRow out[4] = {};
        const char* keys[4] = {nullptr, nullptr, nullptr, nullptr};
        menu::MenuModelDrops drops{keys, 4, 0};
        Check(menu::MenuModelRows(two_rows, both_shown, nullptr, 2, out, 4, &drops) == 1,
              "a shown row with no widget is not in the model rows");
        Check(out[0].index == 0, "the row with a widget stays in the model rows");
        Check(drops.count == 1 && keys[0] != nullptr && std::strcmp(keys[0], "dropped") == 0,
              "the key of the dropped row is reported");
        Check(keys[1] == nullptr, "one dropped row reports one key");

        menu::MenuModelDrops kept{keys, 4, 0};
        Check(menu::MenuModelRows(two_rows, both_shown, nullptr, 1, out, 4, &kept) == 1 && kept.count == 0,
              "a row with a widget is not reported");

        const int second_hidden[2] = {1, 0};
        menu::MenuModelDrops hidden{keys, 4, 0};
        Check(menu::MenuModelRows(two_rows, second_hidden, nullptr, 2, out, 4, &hidden) == 1 && hidden.count == 0,
              "a hidden row with no widget is not reported");

        const char* one_key[4] = {nullptr, nullptr, nullptr, nullptr};
        menu::MenuModelDrops small{one_key, 1, 0};
        Check(menu::MenuModelRows(two_rows, both_shown, nullptr, 2, out, 4, &small) == 1 && small.count == 1,
              "a drop list below the dropped count still counts the dropped row");
    }

    // The pane note: locked, then blocked, then restart, then startup, else at once; a NULL row only follows blocked.
    {
        ImguiSettingRow row = Row(IMGUI_SETTING_INT, 0, 1, 1, 0, 0);
        Check(menu::MenuPaneNoteOf(&row, false) == menu::MenuPaneNote::kAtOnce, "no flag gives at once");
        Check(menu::MenuPaneNoteOf(&row, true) == menu::MenuPaneNote::kBlocked, "blocked gives blocked");
        row.flags = IMGUI_SETTING_STARTUP;
        Check(menu::MenuPaneNoteOf(&row, false) == menu::MenuPaneNote::kAfterRestart,
              "startup gives after restart");
        row.flags = IMGUI_SETTING_STARTUP | IMGUI_SETTING_RESTART;
        Check(menu::MenuPaneNoteOf(&row, false) == menu::MenuPaneNote::kSavedAfterRestart,
              "startup and restart give saved after restart");
        row.flags = IMGUI_SETTING_LOCKED | IMGUI_SETTING_STARTUP | IMGUI_SETTING_RESTART;
        Check(menu::MenuPaneNoteOf(&row, true) == menu::MenuPaneNote::kHeld,
              "locked gives held before blocked");
        row.flags = IMGUI_SETTING_RESTART;
        Check(menu::MenuPaneNoteOf(&row, true) == menu::MenuPaneNote::kBlocked,
              "blocked gives blocked before restart");
        Check(menu::MenuPaneNoteOf(nullptr, false) == menu::MenuPaneNote::kAtOnce,
              "NULL row not blocked gives at once");
        Check(menu::MenuPaneNoteOf(nullptr, true) == menu::MenuPaneNote::kBlocked,
              "NULL row blocked gives blocked");
    }

    std::puts("menu_settings: ok");
    return 0;
}
