// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The Keyboard and Controllers pages of the engine menu and their key or
// gamepad capture (engine_menu_input.h). The model changes through
// imgui_keybind_set, imgui_keybind_capture, imgui_padmap_set and
// imgui_padmap_reset only; the pages read it with imgui_keybind_view and
// imgui_padmap_view.

#include "nx/gpu/vk/engine_menu_input.h"

#include <cstdio>
#include <cstring>

#include "nx/gpu/vk/menu_rows.h"

void EngineMenuPlayerItem(int index, const char* controller, char* out, size_t n) {
    if (out == nullptr || n == 0) return;
    if (index <= 0) {
        std::snprintf(out, n, "All players");
        return;
    }
    const char* name = controller != nullptr && controller[0] != 0 ? controller : "No controller";
    std::snprintf(out, n, "Player %d - %s", index, name);
}

int EngineMenuSwapIndex(int value) { return value < -1 ? 0 : value > 1 ? 2 : value + 1; }

int EngineMenuSwapValue(int index) { return index < 0 ? -1 : index > 2 ? 1 : index - 1; }

int EngineMenuRumbleSource(int value) { return value == -10 ? 0 : 1; }

int EngineMenuRumbleValue(int source, int value, int all_value) {
    if (source == 0) return -10;
    return value == -10 ? all_value : value;
}

int EngineMenuPlayerMapEdit(SnxPadMap* own, int* has_own, const SnxPadMap* shown, int swap_ab, int control, int bit) {
    if (own == nullptr || has_own == nullptr || shown == nullptr) return 0;
    SnxPadMap map = *shown;
    if (snx_pad_map_assign(&map, control, bit)) return 0;
    if (swap_ab) snx_pad_map_swap_ab(&map); // kept without the swap, which is applied over it
    *own = map;
    *has_own = 1;
    return 1;
}

bool EngineMenuCaptureFrame(EngineMenuCapture& capture) {
    const bool stop = capture.row != kEngineMenuCaptureNone && !capture.drawn;
    capture.drawn = false;
    return stop;
}

void EngineMenuCaptureStart(EngineMenuCapture& capture, int device, int row) {
    capture.device = device;
    capture.row = row;
    capture.unnamed = false;
    capture.drawn = true;
}

bool EngineMenuCaptureDrawn(EngineMenuCapture& capture, int device, bool page_open) {
    if (capture.device != device || capture.row == kEngineMenuCaptureNone) return false;
    if (page_open) {
        capture.drawn = true;
        return false;
    }
    return true;
}

void EngineMenuCaptureStop(EngineMenuCapture& capture) {
    capture.row = kEngineMenuCaptureNone;
    capture.device = ENGINE_MENU_CAPTURE_NONE;
}

void EngineMenuCaptureReset(EngineMenuCapture& capture) {
    capture.row = kEngineMenuCaptureNone;
    capture.device = ENGINE_MENU_CAPTURE_NONE;
    capture.drawn = false;
    capture.unnamed = false;
}

const char* EngineMenuPadChipText(const SnxPadMap* map, int bit) {
    if (map == nullptr) return "None";
    const int control = snx_pad_map_find(map, bit);
    switch (control) { // snx_pad_control_name has CP437 arrows, which the menu fonts do not have
        case SNX_PAD_UP: return "D-pad Up";
        case SNX_PAD_DOWN: return "D-pad Down";
        case SNX_PAD_LEFT: return "D-pad Left";
        case SNX_PAD_RIGHT: return "D-pad Right";
        default: return control < 0 ? "None" : snx_pad_control_name(control, nullptr);
    }
}

bool EngineMenuPadClearEnabled(const SnxPadMap* map, int bit) {
    return map != nullptr && snx_pad_map_find(map, bit) >= 0;
}

unsigned EngineMenuPadPossible(const SnxPadMap* map, int bit, bool menu_open) {
    if (map == nullptr || bit < 0 || bit >= SNX_PAD_BUTTONS) return 0u;
    unsigned possible = menu_open ? menu::MenuActionBit(menu::MenuAction::kBind) : 0u;
    if (EngineMenuPadClearEnabled(map, bit)) possible |= menu::MenuActionBit(menu::MenuAction::kClear);
    return possible;
}

unsigned EngineMenuKeyPossible(const ImguiKeybind* bind, bool menu_open) {
    if (bind == nullptr || bind->locked != 0) return 0u;
    unsigned possible = menu_open ? menu::MenuActionBit(menu::MenuAction::kBind) : 0u;
    if (std::strcmp(bind->keys, "None") != 0) possible |= menu::MenuActionBit(menu::MenuAction::kUnbind);
    if (bind->custom != 0) possible |= menu::MenuActionBit(menu::MenuAction::kDefault);
    return possible;
}

#ifndef ENGINE_MENU_PURE_TEST

#include "imgui.h"
#include "nx/gpu/vk/engine_menu_game.h"
#include "nx/gpu/vk/md3/md3_theme.h"
#include "nx/gpu/vk/md3/md3_widgets.h"

// The runtime's per-player map, its name and the lock: the map is up to 165 bytes, over the settings queue's 64, so the
// page reads and writes it under ui_lock, as the legacy page did.
extern "C" {
const char* gamepad_player_name(int player);
void gamepad_player_map_view(int player, SnxPadMap* shown, int* has_own, int* swap_ab);
void gamepad_player_map_store(int player, const SnxPadMap* own, int has_own);
void backend_pad_capture(int on);
int backend_pad_captured(int* control);
void ui_lock(void);
void ui_unlock(void);
}

namespace {

constexpr int kKeyNameMax = 64;
constexpr int kKeyRowKeyMax = 16;
constexpr int kKeyPaneTitleMax = 64;
constexpr int kKeyPaneFactCount = 2;
constexpr int kCaptureCancelled = -1; // imgui_keybind_captured: Esc or a loss of the focus

constexpr int kPadRowKeyMax = 16;
constexpr int kPadPaneTitleMax = 64;
constexpr int kPadPaneFactCount = 2;
constexpr int kPadPaneRangeMax = 32;
constexpr int kSettingKeyMax = 32;
constexpr int kSettingValueMax = 8;
constexpr int kOwnMapLineMax = 48;
constexpr int kPlayerAll = 0;
constexpr int kPlayerItemMax = 64;
constexpr int kSwapChoiceCount = 3;
constexpr int kRumbleSourceChoiceCount = 2;
constexpr int kRumbleMin = 0;
constexpr int kRumbleMax = 100;
constexpr int kRumbleStep = 10;
constexpr int kRumbleDefault = 100;

constexpr const char* kKeyboardGroup = "Key bindings";
constexpr const char* kKeyWaitingValue = "Press a key...";
constexpr const char* kKeyPaneTitleFormat = "Console button: %s";
constexpr const char* kKeyPaneHelp = "The key that sends this button.";
constexpr const char* kKeyPaneWaitingHelp = "Press a key. Esc or a click cancels.";
constexpr const char* kKeyFactName = "Key";
constexpr const char* kKeyFactDefault = "Default";
constexpr const char* kKeyNoName = "That key has no name that can be saved, so it cannot be bound.";
constexpr const char* kKeyReservedNote = "F1 to F12, Pause and Alt cannot be bound.";
constexpr const char* kKeyResetLabel = "Reset all to the defaults";
constexpr const char* kPadCaptureHint = "Press a button...";
constexpr const char* kPadCaptureHelp = "Press a gamepad button. Esc or a click cancels.";
constexpr const char* kKeyboardLocked = "keyboard_map is set on the command line for this run.";
constexpr const char* kGamepadLocked = "gamepad_map is set on the command line for this run.";

constexpr const char* kPlayerGroup = "Player";
constexpr const char* kSettingsGroup = "Settings";
constexpr const char* kButtonMapGroup = "Button map";
constexpr const char* kPlayerRowKey = "controller-player";
constexpr const char* kSwapRowKey = "controller-swap";
constexpr const char* kRumbleSourceRowKey = "controller-rumble-source";
constexpr const char* kRumbleRowKey = "controller-rumble";
constexpr const char* kPadRowKeyFormat = "pad-%d";
constexpr const char* kControllersModelPage = "Controllers";
constexpr const char* kPlayerRowLabel = "Settings for";
constexpr const char* kPlayerPaneHelp =
    "Whose settings and button map this page shows. A player without their own values uses those of All players.";
constexpr const char* kSwapRowLabel = "Swap A and B";
constexpr const char* kSwapPaneHelp = "Swaps A and B for this player. As All uses the setting of All players.";
constexpr const char* kRumbleSourceRowLabel = "Rumble source";
constexpr const char* kRumbleSourcePaneHelp =
    "As All uses the rumble strength of All players. Own gives this player its own strength.";
constexpr const char* kRumbleRowLabel = "Rumble";
constexpr const char* kRumblePaneHelp = "How strongly the controllers of this player vibrate.";
constexpr const char* kPadPaneTitleFormat = "Console button: %s";
constexpr const char* kPadPaneHelp =
    "The control that sends this button. If another button uses the new control, the two swap.";
constexpr const char* kPadFactControl = "Control";
constexpr const char* kPadFactDefault = "Default";
constexpr const char* kPadResetLabel = "Reset to the console's layout";
constexpr const char* kPadUseAllLabel = "Use the All map";

const char* const kSwapItems[kSwapChoiceCount] = {"As All", "Off", "On"};
const char* const kRumbleSourceItems[kRumbleSourceChoiceCount] = {"As All", "Own"};

EngineMenuCapture g_capture{kEngineMenuCaptureNone, ENGINE_MENU_CAPTURE_NONE, false, false};
// The frame's key view and the strings of its rows and pane, alive until the end of the frame.
ImguiKeybind g_key_view[IMGUI_KEYBIND_COUNT];
char g_key_row_keys[IMGUI_KEYBIND_COUNT][kKeyRowKeyMax];
char g_key_pane_title[kKeyPaneTitleMax];
menu::MenuPaneFact g_key_pane_facts[kKeyPaneFactCount];
menu::MenuPaneButton g_key_reset_button;

// The Controllers page's frame data, alive until the end of the frame.
SnxPadMap g_shown_map;
int g_player_has_own = 0;
bool g_map_locked = false;
bool g_map_custom = false;
char g_player_items[ENGINE_MENU_PLAYER_ITEMS][kPlayerItemMax];
const char* g_player_item_ptrs[ENGINE_MENU_PLAYER_ITEMS];
char g_pad_row_keys[SNX_PAD_BUTTONS][kPadRowKeyMax];
ImguiSettingRow g_swap_setting{};
ImguiSettingRow g_rumble_setting{};
int g_swap_index = 0;
int g_rumble_source = 0;
int g_rumble_own_value = 0;
int g_rumble_all_value = kRumbleDefault;
char g_rumble_value_text[kSettingValueMax];
char g_pad_pane_title[kPadPaneTitleMax];
menu::MenuPaneFact g_pad_pane_facts[kPadPaneFactCount];
char g_own_map_line[kOwnMapLineMax];
char g_pane_range[kPadPaneRangeMax];
menu::MenuPaneButton g_pad_page_button;

void CaptureStop() {
    if (g_capture.row == kEngineMenuCaptureNone) return;
    if (g_capture.device == ENGINE_MENU_CAPTURE_KEYBOARD)
        imgui_keybind_capture(0);
    else if (g_capture.device == ENGINE_MENU_CAPTURE_GAMEPAD)
        backend_pad_capture(0);
    EngineMenuCaptureStop(g_capture);
}

void CaptureStart(int device, int row) {
    EngineMenuCaptureStart(g_capture, device, row);
    if (device == ENGINE_MENU_CAPTURE_KEYBOARD)
        imgui_keybind_capture(1);
    else if (device == ENGINE_MENU_CAPTURE_GAMEPAD)
        backend_pad_capture(1);
}

// The key that the capture took goes to the row that asked for it; a cancel or
// an unnamed key ends the wait.
void CaptureTake() {
    if (g_capture.device != ENGINE_MENU_CAPTURE_KEYBOARD || g_capture.row == kEngineMenuCaptureNone) return;
    char key[kKeyNameMax];
    const int result = imgui_keybind_captured(key, sizeof key);
    if (result == 0) return;
    if (g_capture.row >= 0 && g_capture.row < IMGUI_KEYBIND_COUNT) {
        const char* button = g_key_view[g_capture.row].button;
        if (result > 0 && button != nullptr) imgui_keybind_set(button, key);
    }
    g_capture.unnamed = result < 0 && result != kCaptureCancelled;
    EngineMenuCaptureStop(g_capture);
}

bool KeyboardRowWaiting(int row) {
    return g_capture.device == ENGINE_MENU_CAPTURE_KEYBOARD && g_capture.row == row;
}

// The control that the gamepad capture took: -1 while it waits, -2 when Esc or a
// click cancelled it, else the control.
int PadCaptureTake() {
    if (g_capture.device != ENGINE_MENU_CAPTURE_GAMEPAD || g_capture.row == kEngineMenuCaptureNone) return -1;
    int control = -1;
    const int result = backend_pad_captured(&control);
    if (result == 0) return -1;
    EngineMenuCaptureStop(g_capture);
    return result > 0 ? control : -2;
}

constexpr const char* kUseAllDialogId = "controllers_use_all_dialog";
constexpr const char* kUseAllTitle = "Use the All map?";
constexpr const char* kUseAllFormat = "Player %d will use the map of All players. Its own map is deleted.";
constexpr float kUseAllDialogWidthPx = 360.0f;
constexpr const char* kDeadzoneLine = "Deadzone applies to all players.";
constexpr const char* kUsesAllMapLine = "Uses the map of All players.";
constexpr const char* kOwnMapFormat = "Player %d has its own map.";

int g_player = kPlayerAll; // 0 every player's, 1 to ENGINE_MENU_PLAYERS a player's
bool g_use_all_requested = false;
int g_use_all_player = 0;

void PlayerKey(int player, const char* suffix, char* out, size_t n) {
    std::snprintf(out, n, "gamepad_p%d_%s", player, suffix);
}

bool ReadPlayerRow(const char* key, ImguiSettingRow* row) { return key != nullptr && imgui_settings_row_key(key, row); }

// The map as pad_map.h sees it: the view's bits, IMGUI_PADMAP_NONE (-1) for none.
SnxPadMap PadMapFromView(const ImguiPadMap& view) {
    SnxPadMap map{};
    for (int control = 0; control < SNX_PAD_CONTROLS; ++control)
        map.bit[control] = static_cast<signed char>(view.bit[control]);
    return map;
}

// The write path of a player's map: the view read, edited and stored under one
// ui_lock, so an .ini reload between them is not overwritten. No ImGui call in
// the lock. Nothing is stored when the change cannot be applied.
bool ApplyPlayerPadChange(int player, int control, int bit) {
    SnxPadMap shown{};
    SnxPadMap own{};
    int has_own = 0, swap_ab = 0;
    ui_lock();
    gamepad_player_map_view(player - 1, &shown, &has_own, &swap_ab);
    int own_flag = has_own;
    const int changed = EngineMenuPlayerMapEdit(&own, &own_flag, &shown, swap_ab, control, bit);
    if (changed) gamepad_player_map_store(player - 1, &own, 1);
    ui_unlock();
    return changed != 0;
}

// The Clear of a player's map: the control that sends the button and its write
// are found and made under one ui_lock, so an .ini reload between the menu's
// read and this call cannot clear another control. No ImGui call in the lock.
bool ClearPlayerPadButton(int player, int bit) {
    SnxPadMap shown{};
    SnxPadMap own{};
    int has_own = 0, swap_ab = 0;
    ui_lock();
    gamepad_player_map_view(player - 1, &shown, &has_own, &swap_ab);
    const int control = snx_pad_map_find(&shown, bit);
    int changed = 0;
    if (control >= 0) {
        int own_flag = has_own;
        changed = EngineMenuPlayerMapEdit(&own, &own_flag, &shown, swap_ab, control, SNX_PAD_NONE);
        if (changed) gamepad_player_map_store(player - 1, &own, 1);
    }
    ui_unlock();
    return changed != 0;
}

void AddPlayerRow() {
    ui_lock();
    for (int i = 0; i < ENGINE_MENU_PLAYER_ITEMS; ++i) {
        EngineMenuPlayerItem(i, i == kPlayerAll ? nullptr : gamepad_player_name(i - 1), g_player_items[i],
                             sizeof g_player_items[i]);
        g_player_item_ptrs[i] = g_player_items[i];
    }
    ui_unlock();
    menu::MenuRow row{};
    row.key = kPlayerRowKey;
    row.group = kPlayerGroup;
    row.label = kPlayerRowLabel;
    row.kind = menu::MenuRowKind::kDropdown;
    row.value = g_player_item_ptrs[g_player];
    EngineMenuAddRow(row, menu::MenuControl{});
}

void AddOnePlayerSettingRows() {
    char swap_key[kSettingKeyMax];
    PlayerKey(g_player, "swap_ab", swap_key, sizeof swap_key);
    const bool has_swap = ReadPlayerRow(swap_key, &g_swap_setting);
    char rumble_key[kSettingKeyMax];
    PlayerKey(g_player, "rumble", rumble_key, sizeof rumble_key);
    const bool has_rumble = ReadPlayerRow(rumble_key, &g_rumble_setting);
    ImguiSettingRow shared{};
    g_rumble_all_value = ReadPlayerRow("gamepad_rumble", &shared) ? shared.ivalue : kRumbleDefault;
    bool first = true;
    if (has_swap) {
        const bool locked = (g_swap_setting.flags & IMGUI_SETTING_LOCKED) != 0;
        g_swap_index = EngineMenuSwapIndex(g_swap_setting.ivalue);
        menu::MenuRow row{};
        row.key = kSwapRowKey;
        row.group = kSettingsGroup;
        row.label = kSwapRowLabel;
        row.kind = menu::MenuRowKind::kDropdown;
        row.enabled = !locked;
        row.value = kSwapItems[g_swap_index];
        EngineMenuAddRow(row, menu::MenuControl{});
        first = false;
    }
    if (!has_rumble) return;
    const bool locked = (g_rumble_setting.flags & IMGUI_SETTING_LOCKED) != 0;
    const int value = g_rumble_setting.ivalue;
    g_rumble_source = EngineMenuRumbleSource(value);
    g_rumble_own_value = EngineMenuRumbleValue(1, value, g_rumble_all_value);
    menu::MenuRow source{};
    source.key = kRumbleSourceRowKey;
    source.group = first ? kSettingsGroup : nullptr;
    source.label = kRumbleSourceRowLabel;
    source.kind = menu::MenuRowKind::kDropdown;
    source.enabled = !locked;
    source.value = kRumbleSourceItems[g_rumble_source];
    EngineMenuAddRow(source, menu::MenuControl{});
    first = false;
    if (g_rumble_source == 0) return;
    menu::MenuRow row{};
    menu::MenuControl control{};
    row.key = kRumbleRowKey;
    row.group = first ? kSettingsGroup : nullptr;
    row.label = kRumbleRowLabel;
    row.kind = menu::MenuRowKind::kSlider;
    row.enabled = !locked;
    std::snprintf(g_rumble_value_text, sizeof g_rumble_value_text, "%d", g_rumble_own_value);
    row.value = g_rumble_value_text;
    control.ivalue = g_rumble_own_value;
    control.lo = kRumbleMin;
    control.hi = kRumbleMax;
    control.step = kRumbleStep;
    EngineMenuAddRow(row, control);
}

void AddPadMapRows(bool menu_open) {
    for (int bit = 0; bit < SNX_PAD_BUTTONS; ++bit) {
        const bool waiting = g_capture.device == ENGINE_MENU_CAPTURE_GAMEPAD && g_capture.row == bit;
        menu::MenuRow row{};
        std::snprintf(g_pad_row_keys[bit], sizeof g_pad_row_keys[bit], kPadRowKeyFormat, bit);
        row.key = g_pad_row_keys[bit];
        row.group = bit == 0 ? kButtonMapGroup : nullptr;
        row.label = imgui_padmap_button_name(bit);
        row.kind = menu::MenuRowKind::kPadBinding;
        row.enabled = g_player != kPlayerAll || !g_map_locked;
        row.waiting = waiting;
        row.arg = bit;
        row.value = waiting ? kPadCaptureHint : EngineMenuPadChipText(&g_shown_map, bit);
        row.possible = EngineMenuPadPossible(&g_shown_map, bit, menu_open);
        EngineMenuAddRow(row, menu::MenuControl{});
    }
}

// The confirm dialog of "Use the All map", with the focus on Cancel. Use All deletes the player's own map.
void DrawUseAllDialog() {
    if (g_use_all_requested) {
        g_use_all_requested = false;
        md3::DialogOpen(kUseAllDialogId);
    }
    const float s = md3::CurrentTheme().scale;
    const bool open = md3::DialogBegin(kUseAllDialogId, kUseAllTitle, kUseAllDialogWidthPx * s);
    if (open) {
        char body[128];
        std::snprintf(body, sizeof body, kUseAllFormat, g_use_all_player);
        md3::BodyText(body);
        ImGui::Spacing();
        if (md3::Button("##player_map_cancel", "Cancel", md3::ButtonKind::Text)) md3::DialogClose();
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (md3::Button("##player_map_use_all_confirm", "Use All", md3::ButtonKind::Filled)) {
            ui_lock();
            gamepad_player_map_store(g_use_all_player - 1, nullptr, 0);
            ui_unlock();
            md3::DialogClose();
        }
    }
    md3::DialogEnd(open);
}

} // namespace

void EngineMenuKeyboardBuildRows(bool menu_open) {
    if (md3::AnyPopupOpen()) CaptureStop();
    if (EngineMenuCaptureDrawn(g_capture, ENGINE_MENU_CAPTURE_KEYBOARD, menu_open)) CaptureStop();
    CaptureTake();
    imgui_keybind_view(g_key_view);
    for (int i = 0; i < IMGUI_KEYBIND_COUNT; ++i) {
        const bool waiting = KeyboardRowWaiting(i);
        menu::MenuRow row{};
        std::snprintf(g_key_row_keys[i], sizeof g_key_row_keys[i], "key-%d", i);
        row.key = g_key_row_keys[i];
        row.group = i == 0 ? kKeyboardGroup : nullptr;
        row.label = g_key_view[i].button;
        row.kind = menu::MenuRowKind::kKeyBinding;
        row.enabled = g_key_view[i].locked == 0;
        row.waiting = waiting;
        row.arg = i;
        row.value = waiting ? kKeyWaitingValue : g_key_view[i].keys;
        row.possible = EngineMenuKeyPossible(&g_key_view[i], menu_open);
        EngineMenuAddRow(row, menu::MenuControl{});
    }
}

void EngineMenuKeyboardRunAction(const menu::MenuRow& row, menu::MenuAction action) {
    if (action == menu::MenuAction::kNone) return;
    if (action == menu::MenuAction::kCancel) {
        CaptureStop();
        return;
    }
    if (action == menu::MenuAction::kResetAll) {
        imgui_keybind_set(nullptr, nullptr);
        return;
    }
    if (row.arg < 0 || row.arg >= IMGUI_KEYBIND_COUNT) return;
    if (action == menu::MenuAction::kBind) {
        if (!row.enabled || (row.possible & menu::MenuActionBit(menu::MenuAction::kBind)) == 0) return;
        CaptureStart(ENGINE_MENU_CAPTURE_KEYBOARD, row.arg);
        return;
    }
    if (action != menu::MenuAction::kUnbind && action != menu::MenuAction::kDefault) return;
    const char* button = g_key_view[row.arg].button;
    if (button == nullptr) return;
    if (action == menu::MenuAction::kUnbind)
        imgui_keybind_set(button, "None");
    else
        imgui_keybind_set(button, nullptr);
}

void EngineMenuKeyboardPane(const menu::MenuRow& row, menu::MenuPaneContent& content) {
    content.buttons = nullptr;
    content.button_count = 0;
    if (row.kind != menu::MenuRowKind::kKeyBinding || row.arg < 0 || row.arg >= IMGUI_KEYBIND_COUNT)
        return;
    const ImguiKeybind& bind = g_key_view[row.arg];
    std::snprintf(g_key_pane_title, sizeof g_key_pane_title, kKeyPaneTitleFormat,
                  row.label != nullptr ? row.label : "");
    content.title = g_key_pane_title;
    content.help = row.waiting ? kKeyPaneWaitingHelp : kKeyPaneHelp;
    g_key_pane_facts[0].name = kKeyFactName;
    g_key_pane_facts[0].value = bind.keys;
    g_key_pane_facts[1].name = kKeyFactDefault;
    g_key_pane_facts[1].value = bind.defaults;
    content.facts = g_key_pane_facts;
    content.fact_count = kKeyPaneFactCount;
    if (bind.locked != 0)
        content.note = kKeyboardLocked;
    else if (g_capture.unnamed)
        content.note = kKeyNoName;
    else
        content.note = kKeyReservedNote;
    bool any_custom = false;
    bool locked = false;
    for (int i = 0; i < IMGUI_KEYBIND_COUNT; ++i) {
        if (g_key_view[i].custom != 0) any_custom = true;
        if (g_key_view[i].locked != 0) locked = true;
    }
    g_key_reset_button = {};
    g_key_reset_button.action = menu::MenuAction::kResetAll;
    g_key_reset_button.label = kKeyResetLabel;
    g_key_reset_button.kind = md3::ButtonKind::Outlined;
    g_key_reset_button.enabled = any_custom && !locked && !EngineMenuCaptureActive();
    g_key_reset_button.own_line = true;
    content.buttons = &g_key_reset_button;
    content.button_count = 1;
}

void EngineMenuControllersBuildRows(bool menu_open) {
    if (md3::AnyPopupOpen()) CaptureStop();
    if (EngineMenuCaptureDrawn(g_capture, ENGINE_MENU_CAPTURE_GAMEPAD, menu_open)) CaptureStop();
    if (g_capture.device == ENGINE_MENU_CAPTURE_GAMEPAD && g_capture.row != kEngineMenuCaptureNone) {
        const int bit = g_capture.row;
        const int control = PadCaptureTake();
        if (control >= 0 && bit >= 0 && bit < SNX_PAD_BUTTONS) {
            if (g_player == kPlayerAll)
                imgui_padmap_set(control, bit);
            else
                ApplyPlayerPadChange(g_player, control, bit);
        }
    }
    if (g_player == kPlayerAll) {
        ImguiPadMap view;
        imgui_padmap_view(&view);
        g_shown_map = PadMapFromView(view);
        g_map_locked = view.locked != 0;
        g_map_custom = view.custom != 0;
        g_player_has_own = 0;
    } else {
        int swap_ab = 0;
        ui_lock();
        gamepad_player_map_view(g_player - 1, &g_shown_map, &g_player_has_own, &swap_ab);
        ui_unlock();
        g_map_locked = false;
        g_map_custom = false;
    }
    AddPlayerRow();
    if (g_player == kPlayerAll)
        EngineMenuAddModelRows(kControllersModelPage, kSettingsGroup);
    else
        AddOnePlayerSettingRows();
    AddPadMapRows(menu_open);
}

void EngineMenuControllersRunAction(const menu::MenuRow& row, menu::MenuAction action) {
    if (action == menu::MenuAction::kNone) return;
    if (action == menu::MenuAction::kCancel) {
        CaptureStop();
        return;
    }
    if (action == menu::MenuAction::kResetAll) {
        if (g_player == kPlayerAll) {
            imgui_padmap_reset();
        } else {
            g_use_all_requested = true;
            g_use_all_player = g_player;
        }
        return;
    }
    if (row.kind != menu::MenuRowKind::kPadBinding || row.arg < 0 || row.arg >= SNX_PAD_BUTTONS) return;
    if (action == menu::MenuAction::kBind) {
        if (!row.enabled || (row.possible & menu::MenuActionBit(menu::MenuAction::kBind)) == 0) return;
        CaptureStart(ENGINE_MENU_CAPTURE_GAMEPAD, row.arg);
        return;
    }
    if (action != menu::MenuAction::kClear) return;
    if (!row.enabled || (row.possible & menu::MenuActionBit(menu::MenuAction::kClear)) == 0) return;
    if (g_player == kPlayerAll) {
        const int control = snx_pad_map_find(&g_shown_map, row.arg);
        if (control >= 0) imgui_padmap_set(control, SNX_PAD_NONE);
    } else {
        ClearPlayerPadButton(g_player, row.arg);
    }
}

menu::MenuChoices EngineMenuControllersChoices(const menu::MenuRow& row) {
    menu::MenuChoices result{};
    if (row.key == nullptr) return result;
    if (std::strcmp(row.key, kPlayerRowKey) == 0) {
        result.items = g_player_item_ptrs;
        result.count = ENGINE_MENU_PLAYER_ITEMS;
        result.index = g_player;
        return result;
    }
    if (g_player == kPlayerAll) return result;
    if (std::strcmp(row.key, kSwapRowKey) == 0) {
        result.items = kSwapItems;
        result.count = kSwapChoiceCount;
        result.index = g_swap_index;
    } else if (std::strcmp(row.key, kRumbleSourceRowKey) == 0) {
        result.items = kRumbleSourceItems;
        result.count = kRumbleSourceChoiceCount;
        result.index = g_rumble_source;
    }
    return result;
}

void EngineMenuControllersChoice(const menu::MenuRow& row, int index) {
    if (row.key == nullptr) return;
    if (std::strcmp(row.key, kPlayerRowKey) == 0) {
        if (index < 0 || index >= ENGINE_MENU_PLAYER_ITEMS) return;
        if (index != g_player) {
            CaptureStop();
            g_player = index;
        }
        return;
    }
    if (g_player == kPlayerAll) return;
    char key[kSettingKeyMax];
    char value[kSettingValueMax];
    if (std::strcmp(row.key, kSwapRowKey) == 0) {
        if (index < 0 || index >= kSwapChoiceCount) return;
        PlayerKey(g_player, "swap_ab", key, sizeof key);
        std::snprintf(value, sizeof value, "%d", EngineMenuSwapValue(index));
        imgui_settings_set(key, value);
        return;
    }
    if (std::strcmp(row.key, kRumbleSourceRowKey) != 0) return;
    if (index < 0 || index >= kRumbleSourceChoiceCount) return;
    PlayerKey(g_player, "rumble", key, sizeof key);
    std::snprintf(value, sizeof value, "%d",
                  EngineMenuRumbleValue(index, g_rumble_setting.ivalue, g_rumble_all_value));
    imgui_settings_set(key, value);
}

void EngineMenuControllersInt(const menu::MenuRow& row, int value) {
    if (g_player == kPlayerAll || row.key == nullptr) return;
    if (std::strcmp(row.key, kRumbleRowKey) != 0) return;
    if (value < kRumbleMin || value > kRumbleMax || value == g_rumble_own_value) return;
    char key[kSettingKeyMax];
    PlayerKey(g_player, "rumble", key, sizeof key);
    char text[kSettingValueMax];
    std::snprintf(text, sizeof text, "%d", value);
    imgui_settings_set(key, text);
}

void EngineMenuControllersPane(const menu::MenuRow& row, menu::MenuPaneContent& content) {
    content.buttons = nullptr;
    content.button_count = 0;
    if (row.setting != nullptr || row.key == nullptr) return;
    if (std::strcmp(row.key, kPlayerRowKey) == 0) {
        content.help = kPlayerPaneHelp;
        content.note = g_player == kPlayerAll ? nullptr : kDeadzoneLine;
        return;
    }
    if (std::strcmp(row.key, kSwapRowKey) == 0) {
        content.help = kSwapPaneHelp;
        content.note = EngineMenuPaneNoteText(&g_swap_setting);
        return;
    }
    if (std::strcmp(row.key, kRumbleSourceRowKey) == 0) {
        content.help = kRumbleSourcePaneHelp;
        content.note = EngineMenuPaneNoteText(&g_rumble_setting);
        return;
    }
    if (std::strcmp(row.key, kRumbleRowKey) == 0) {
        content.help = kRumblePaneHelp;
        std::snprintf(g_pane_range, sizeof g_pane_range, "%d to %d", kRumbleMin, kRumbleMax);
        content.range_text = g_pane_range;
        content.note = EngineMenuPaneNoteText(&g_rumble_setting);
        return;
    }
    if (row.kind != menu::MenuRowKind::kPadBinding || row.arg < 0 || row.arg >= SNX_PAD_BUTTONS) return;
    const int bit = row.arg;
    std::snprintf(g_pad_pane_title, sizeof g_pad_pane_title, kPadPaneTitleFormat,
                  row.label != nullptr ? row.label : "");
    content.title = g_pad_pane_title;
    content.help = row.waiting ? kPadCaptureHelp : kPadPaneHelp;
    g_pad_pane_facts[0].name = kPadFactControl;
    g_pad_pane_facts[0].value = EngineMenuPadChipText(&g_shown_map, bit);
    SnxPadMap position{};
    snx_pad_map_position(&position);
    g_pad_pane_facts[1].name = kPadFactDefault;
    g_pad_pane_facts[1].value = EngineMenuPadChipText(&position, bit);
    content.facts = g_pad_pane_facts;
    content.fact_count = kPadPaneFactCount;
    if (g_player == kPlayerAll) {
        content.note = g_map_locked ? kGamepadLocked : nullptr;
    } else if (g_player_has_own != 0) {
        std::snprintf(g_own_map_line, sizeof g_own_map_line, kOwnMapFormat, g_player);
        content.note = g_own_map_line;
    } else {
        content.note = kUsesAllMapLine;
    }
    g_pad_page_button = {};
    g_pad_page_button.action = menu::MenuAction::kResetAll;
    g_pad_page_button.label = g_player == kPlayerAll ? kPadResetLabel : kPadUseAllLabel;
    g_pad_page_button.kind = md3::ButtonKind::Outlined;
    g_pad_page_button.enabled =
        g_player == kPlayerAll ? (g_map_custom && !g_map_locked && !EngineMenuCaptureActive())
                               : (g_player_has_own != 0 && !EngineMenuCaptureActive());
    g_pad_page_button.own_line = true;
    content.buttons = &g_pad_page_button;
    content.button_count = 1;
}

void EngineMenuControllersDrawDialogs() { DrawUseAllDialog(); }

// Clears the open request and the player of the All-map dialog.
void EngineMenuControllersResetDialogs() {
    g_use_all_requested = false;
    g_use_all_player = 0;
}

bool EngineMenuCaptureActive() { return g_capture.row != kEngineMenuCaptureNone; }

void EngineMenuCaptureCancel() { CaptureStop(); }

void EngineMenuInputPage(bool keyboard_drawn, bool controllers_drawn) {
    if (g_capture.device == ENGINE_MENU_CAPTURE_KEYBOARD && !keyboard_drawn) CaptureStop();
    if (g_capture.device == ENGINE_MENU_CAPTURE_GAMEPAD && !controllers_drawn) CaptureStop();
}

void EngineMenuInputFrameBegin() {
    if (EngineMenuCaptureFrame(g_capture)) CaptureStop();
}

void EngineMenuInputReset() {
    if (g_capture.device == ENGINE_MENU_CAPTURE_KEYBOARD)
        imgui_keybind_capture(0);
    else if (g_capture.device == ENGINE_MENU_CAPTURE_GAMEPAD)
        backend_pad_capture(0);
    EngineMenuCaptureReset(g_capture);
}

#endif // ENGINE_MENU_PURE_TEST
