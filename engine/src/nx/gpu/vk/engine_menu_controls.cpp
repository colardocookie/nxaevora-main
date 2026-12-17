// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The On-screen controls page of the engine menu (engine_menu_controls.h). The page reads its settings rows from the
// settings model by key. "All" and the 17 shown switches write through vpad_ini and vpad_store_shown under ui_lock:
// the backend's change queue holds 16 entries and one change of All writes 17.

#include "nx/gpu/vk/engine_menu_controls.h"

#include <cstring>

namespace {

// A control shown or hidden, in VPAD_CONTROLS' order (settings.txt's list controls).
constexpr const char* const kShownKeys[ENGINE_MENU_CONTROL_COUNT] = {
    "controls_l_shown",       "controls_r_shown",        "controls_zl_shown",     "controls_zr_shown",
    "controls_minus_shown",   "controls_plus_shown",     "controls_capture_shown", "controls_home_shown",
    "controls_l3_shown",      "controls_r3_shown",       "controls_dpad_shown",   "controls_stick_l_shown",
    "controls_stick_r_shown", "controls_a_shown",        "controls_b_shown",      "controls_x_shown",
    "controls_y_shown",
};

} // namespace

bool EngineMenuControlsAllShown(const bool shown[ENGINE_MENU_CONTROL_COUNT]) {
    if (shown == nullptr) return false;
    for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control)
        if (!shown[control]) return false;
    return true;
}

void EngineMenuControlsSetAll(bool shown[ENGINE_MENU_CONTROL_COUNT], bool value) {
    if (shown == nullptr) return;
    for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control) shown[control] = value;
}

bool EngineMenuOnScreenControlsTakesAction(const char* key) {
    if (key == nullptr) return false;
    for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control)
        if (std::strcmp(kShownKeys[control], key) == 0) return true;
    return false;
}

#ifndef ENGINE_MENU_PURE_TEST

#include <cstdio>

#include "imgui.h"
#include "nx/gpu/vk/engine_menu.h"
#include "nx/gpu/vk/engine_menu_game.h"
#include "nx/gpu/vk/md3/md3_theme.h"
#include "nx/gpu/vk/md3/md3_widgets.h"
// The runtime's headers hold C functions and have no extern "C" guard, and ui.h is C only (its cpu.h): a C++ unit
// declares the calls that it needs. The game's menu holds ui_lock while it changes the controls, and this page keeps
// the same rule.
extern "C" {
#include "nx/runtime/platform/log.h"
int vpad_ini(const char* key, const char* value);
void vpad_store_shown(int control);
void ui_lock(void);
void ui_unlock(void);
void vpad_edit(int on);
void vpad_reset_layout(void);
int prepare_screen_shown(void);
}

namespace {

constexpr const char* kControlsGroup = "On-screen controls";
constexpr const char* kLayoutGroup = "Layout";
constexpr const char* kButtonsGroup = "Buttons";

constexpr const char* kEditKey = "controls-edit-layout";
constexpr const char* kEditLabel = "Edit layout";
constexpr const char* kEditHelp = "Closes the menu. Drag a control to move it, or tap it to resize it.";
constexpr const char* kResetKey = "controls-reset-layout";
constexpr const char* kResetLabel = "Reset layout";
constexpr const char* kResetHelp = "Puts every control back to its default place and size, and shows it.";
constexpr const char* kResetDialogId = "controls_reset_dialog";
constexpr const char* kResetTitle = "Reset the layout?";
constexpr const char* kResetBody = "All controls go back to their default place and size, and all are shown.";
constexpr float kResetDialogWidthPx = 340.0f;

constexpr const char* kAllKey = "controls-all";
constexpr const char* kAllLabel = "All";
constexpr const char* kAllHelp = "Shows or hides every control.";

constexpr int kControlsLogMax = 1;

// The settings of the first group, in the page's order.
constexpr const char* const kControlsKeys[] = {
    "controls",       "touch",        "controls_scale",   "controls_opacity",
    "controls_rel_center", "controls_dpad_slide", "controls_haptics",
};
constexpr int kControlsKeyCount = static_cast<int>(sizeof kControlsKeys / sizeof kControlsKeys[0]);

// The frame's shown values of the 17 controls and which settings rows exist.
bool g_shown[ENGINE_MENU_CONTROL_COUNT];
bool g_present[ENGINE_MENU_CONTROL_COUNT];
bool g_reset_requested = false;

// The row of a settings key; a key that no table has writes one log line and gives false.
bool ReadRow(const char* key, ImguiSettingRow* row) {
    if (key == nullptr || row == nullptr) return false;
    if (imgui_settings_row_key(key, row)) return true;
    LOG_LIMIT(kControlsLogMax, "engine menu: the settings have no %s row\n", key);
    return false;
}

void AddSettingsKeys(const char* const* keys, int count, const char* group) {
    bool first = true;
    for (int i = 0; i < count; ++i) {
        ImguiSettingRow row{};
        if (!ReadRow(keys[i], &row)) continue;
        EngineMenuAddSettingRow(row, first ? group : nullptr);
        first = false;
    }
}

void AddLayoutGroup() {
    {
        menu::MenuRow row{};
        row.key = kEditKey;
        row.label = kEditLabel;
        row.kind = menu::MenuRowKind::kAction;
        row.icon = md3::icon::kOpenWith;
        row.group = kLayoutGroup;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    ImguiSettingRow snap{};
    if (ReadRow("controls_snap", &snap)) EngineMenuAddSettingRow(snap, nullptr);
    {
        menu::MenuRow row{};
        row.key = kResetKey;
        row.label = kResetLabel;
        row.kind = menu::MenuRowKind::kAction;
        row.icon = md3::icon::kRestartAlt;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
}

void AddButtonsGroup() {
    ImguiSettingRow rows[ENGINE_MENU_CONTROL_COUNT]{};
    for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control) {
        g_present[control] = ReadRow(kShownKeys[control], &rows[control]);
        g_shown[control] = g_present[control] && rows[control].ivalue != 0;
    }
    menu::MenuRow all{};
    menu::MenuControl all_control{};
    all.key = kAllKey;
    all.label = kAllLabel;
    all.group = kButtonsGroup;
    all.kind = menu::MenuRowKind::kSwitch;
    all_control.on = EngineMenuControlsAllShown(g_shown);
    EngineMenuAddRow(all, all_control);
    for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control)
        if (g_present[control]) EngineMenuAddSettingRow(rows[control], nullptr);
}

} // namespace

void EngineMenuOnScreenControlsBuildRows(void) {
    AddSettingsKeys(kControlsKeys, kControlsKeyCount, kControlsGroup);
    AddLayoutGroup();
    AddButtonsGroup();
}

void EngineMenuOnScreenControlsRunAction(const menu::MenuRow& row, menu::MenuAction action) {
    if (row.key == nullptr || action == menu::MenuAction::kNone) return;
    if (EngineMenuOnScreenControlsTakesAction(row.key)) {
        if (action != menu::MenuAction::kToggle || row.setting == nullptr) return;
        for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control) {
            if (std::strcmp(kShownKeys[control], row.key) != 0) continue;
            const bool value = row.setting->ivalue == 0;
            ui_lock();
            if (!vpad_ini(row.key, value ? "1" : "0"))
                LOG_LIMIT(kControlsLogMax, "engine menu: the .ini has no %s row\n", row.key);
            else
                vpad_store_shown(control);
            ui_unlock();
            return;
        }
        return;
    }
    if (std::strcmp(row.key, kAllKey) == 0) {
        if (action != menu::MenuAction::kToggle) return;
        bool next[ENGINE_MENU_CONTROL_COUNT];
        for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control) next[control] = g_shown[control];
        EngineMenuControlsSetAll(next, !EngineMenuControlsAllShown(g_shown));
        ui_lock();
        for (int control = 0; control < ENGINE_MENU_CONTROL_COUNT; ++control) {
            if (!g_present[control] || next[control] == g_shown[control]) continue;
            if (!vpad_ini(kShownKeys[control], next[control] ? "1" : "0")) {
                LOG_LIMIT(kControlsLogMax, "engine menu: the .ini has no %s row\n", kShownKeys[control]);
                continue;
            }
            vpad_store_shown(control);
        }
        ui_unlock();
        return;
    }
    if (action != menu::MenuAction::kRun) return;
    if (std::strcmp(row.key, kEditKey) == 0) {
        if (prepare_screen_shown()) {
            LOG_LIMIT(kControlsLogMax, "engine menu: the layout cannot change under the loading screen\n");
            return;
        }
        engine_menu_close();
        ui_lock();
        vpad_edit(1);
        ui_unlock();
        return;
    }
    if (std::strcmp(row.key, kResetKey) == 0) g_reset_requested = true;
}

void EngineMenuOnScreenControlsPane(const menu::MenuRow& row, menu::MenuPaneContent& content) {
    if (row.setting != nullptr) return;
    content.note = nullptr;
    if (row.key == nullptr) return;
    if (std::strcmp(row.key, kAllKey) == 0)
        content.help = kAllHelp;
    else if (std::strcmp(row.key, kEditKey) == 0)
        content.help = kEditHelp;
    else if (std::strcmp(row.key, kResetKey) == 0)
        content.help = kResetHelp;
}

// Clears the open request of the Reset layout dialog.
void EngineMenuOnScreenControlsResetDialogs(void) { g_reset_requested = false; }

// The confirm dialog of "Reset layout", with the focus on Cancel. Reset puts every place, size and shown value back.
void EngineMenuOnScreenControlsDrawDialogs(void) {
    if (g_reset_requested) {
        g_reset_requested = false;
        md3::DialogOpen(kResetDialogId);
    }
    const float s = md3::CurrentTheme().scale;
    const bool open = md3::DialogBegin(kResetDialogId, kResetTitle, kResetDialogWidthPx * s);
    if (open) {
        md3::BodyText(kResetBody);
        ImGui::Spacing();
        if (md3::Button("##controls_reset_cancel", "Cancel", md3::ButtonKind::Text)) md3::DialogClose();
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (md3::Button("##controls_reset_confirm", "Reset", md3::ButtonKind::Filled)) {
            ui_lock();
            vpad_reset_layout();
            ui_unlock();
            md3::DialogClose();
        }
    }
    md3::DialogEnd(open);
}

#endif // ENGINE_MENU_PURE_TEST
