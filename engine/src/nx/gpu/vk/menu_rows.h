// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The pure row model of the engine menu: row kinds, selection, actions and the
// geometry of a row, the slider and the dropdown popup. No ImGui, so the layout
// test links this file alone.

#pragma once

#include <cstdint>
#include <vector>

#include "nx/gpu/vk/imgui_settings.h"

namespace menu {

// The menu row sizes and gaps, in units at the current menu scale.
inline constexpr float kMenuRowPad = 16.0f;
inline constexpr float kMenuPartGap = 12.0f;
inline constexpr float kMenuInnerGap = 4.0f;
inline constexpr float kMenuMarkSize = 18.0f;
inline constexpr float kMenuSwitchW = 52.0f;
inline constexpr float kMenuSwitchH = 32.0f;
inline constexpr float kMenuIconSize = 24.0f;
inline constexpr float kMenuEditIconSize = 18.0f;
inline constexpr float kMenuTrackW = 200.0f;
inline constexpr float kMenuTrackH = 16.0f;
inline constexpr float kMenuTrackMinW = 40.0f;
inline constexpr float kMenuHandleW = 4.0f;
inline constexpr float kMenuHandleH = 32.0f;
inline constexpr float kMenuSliderValueMinW = 48.0f;
inline constexpr float kMenuEditFieldW = 240.0f;
inline constexpr float kMenuChipH = 32.0f;
inline constexpr float kMenuChipPad = 12.0f;
inline constexpr float kMenuPopupW = 220.0f;
inline constexpr float kMenuPopupGap = 4.0f;
inline constexpr float kMenuRightShare = 0.6f;
// The slot row: its box, thumbnail, gap and two text lines.
inline constexpr float kMenuSlotThumbW = 80.0f;
inline constexpr float kMenuSlotThumbH = 45.0f;
inline constexpr float kMenuSlotThumbInset = 8.0f;
inline constexpr float kMenuSlotThumbCorner = 8.0f;
inline constexpr float kMenuSlotTextGap = 12.0f;
inline constexpr float kMenuSlotLabelH = 24.0f;
inline constexpr float kMenuSlotValueH = 20.0f;
inline constexpr float kMenuRowMinHeight = 52.0f;
inline constexpr float kMenuSlotRowMinHeight = 61.0f;

enum class MenuRowKind {
    kSwitch,
    kDropdown,
    kSlider,
    kNumber,
    kText,
    kAction,
    kSlotUsed,
    kSlotEmpty,
    kSlotAuto,
    kKeyBinding,
    kPadBinding,
    kValue,
};

enum class MenuAction {
    kNone,
    kToggle,
    kOpen,
    kEdit,
    kRun,
    kLoad,
    kSave,
    kDelete,
    kBind,
    kUnbind,
    kDefault,
    kClear,
    kCancel,
    kResetAll,
};

// One bit for an action; kNone has no bit.
constexpr unsigned MenuActionBit(MenuAction action) {
    if (action == MenuAction::kNone) return 0u;
    return 1u << (static_cast<unsigned>(action) - 1u);
}

// The strings and setting belong to the page and live until the end of the
// frame. possible is a mask of the actions that the page can do now; only the
// slot and binding kinds use it.
struct MenuRow {
    const char* key = nullptr;
    const char* group = nullptr;
    const char* label = nullptr;
    MenuRowKind kind = MenuRowKind::kValue;
    bool enabled = true;
    bool waiting = false; // a binding row that waits for a key or a control
    bool restart = false;
    const char* value = nullptr;
    const ImguiSettingRow* setting = nullptr;
    int arg = 0;
    unsigned possible = 0;
    uint32_t icon = 0;
};

// A stable 32-bit FNV-1a hash of key; NULL or "" gives 0, and 0 becomes 1.
uint32_t MenuRowId(const char* key);

// State of the selected row for one page, owned by the caller.
struct MenuSelection {
    uint32_t id = 0;
    std::vector<uint32_t> order;
};

// Clears the selected row and the row order, as a page change does.
void MenuSelectionReset(MenuSelection& selection);

// Returns the selected row index, or -1. A frozen selection ignores nav_id.
int MenuSelectionResolve(MenuSelection& selection, const MenuRow* rows, int count, uint32_t nav_id,
                         bool frozen);

struct MenuRowAction {
    MenuAction action = MenuAction::kNone;
    bool possible = false;
};

enum MenuButton { kMenuButtonA, kMenuButtonX, kMenuButtonY, kMenuButtonCount };

struct MenuRowActions {
    MenuRowAction button[kMenuButtonCount];
};

// The three buttons of a row; a disabled row has no action on any button.
MenuRowActions MenuActionsOf(const MenuRow& row);

// The action of a button when it is possible, else kNone.
MenuAction MenuActionFor(const MenuRow& row, MenuButton button);

// True for the slot and binding kinds: their actions are buttons in the pane.
// The other kinds run their one action in the row itself.
bool MenuRowHasPaneButtons(MenuRowKind kind);

// True when the pane of row has a button that can be pressed now.
bool MenuRowCanEnterPane(const MenuRow& row);

// The one thing that a back press does: close or cancel the first owner in this order.
enum class MenuBackTarget { kPopup, kEdit, kCapture, kPane, kMenu };
MenuBackTarget MenuBackTargetOf(bool popup, bool edit, bool capture, bool pane);

// The bottom bar of the engine menu: the action labels and the hints of a row.
enum class MenuBarMode { kNormal, kPopup, kEdit, kPane, kCapture };
enum class MenuHintKey { kA, kX, kY, kAdjust, kActions, kB, kPage };
struct MenuHint {
    MenuHintKey key = MenuHintKey::kA;
    const char* label = nullptr;
};
inline constexpr int kMenuHintMax = 6;

// The label of an action in the bottom bar, NULL for kNone.
const char* MenuActionLabel(MenuAction action);

// The hints of the bottom bar in their order. A NULL row is a page without a row list.
int MenuBarHints(const MenuRow* row, MenuBarMode mode, MenuHint out[kMenuHintMax]);

struct MenuRect {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
};

struct MenuRowParts {
    MenuRect label;
    MenuRect value;
    MenuRect control;
    MenuRect icon;
    MenuRect thumb;
};

// The least height of a row of kind: 61 for the slot kinds, else 52.
float MenuRowMinHeight(MenuRowKind kind);

// Returns the parts of a row in pixels. A part without a place is empty at the
// right inner edge and the middle of the row. value_w is the measured value
// text width; it is rounded up to a whole pixel so the part is not narrower
// than the text. A scale that is not positive or not finite counts as 1; a
// negative or not finite value_w counts as 0.
MenuRowParts MenuRowLayout(MenuRowKind kind, const MenuRect& row, float value_w, bool restart,
                           float scale);

// True when x and y hit the track or the height of its handle.
bool MenuSliderHit(const MenuRect& track, float x, float y, float scale);

// Returns the track fraction at x, clamped to 0..1; no width or a NaN gives 0.
float MenuSliderFraction(const MenuRect& track, float x);

// Returns the integer at fraction, rounded to step and clamped to lo..hi.
int MenuSliderInt(float fraction, int lo, int hi, int step);

// Returns the float at fraction, clamped to lo..hi; fraction 1 gives hi.
float MenuSliderFloat(float fraction, float lo, float hi);

// Returns one step of value up (direction 1) or down (-1), clamped to lo..hi.
// A step below 1 counts as 1; the result cannot overflow.
int MenuStepInt(int value, int lo, int hi, int step, int direction);

// Returns value rounded to 0.01 and clamped to lo..hi.
float MenuRoundFloat(float value, float lo, float hi);

// Returns one step of value up (direction 1) or down (-1). The step is
// (hi - lo) / 100, at least 0.01; the result is rounded to 0.01 and clamped.
float MenuStepFloat(float value, float lo, float hi, int direction);

// Returns the popup rectangle inside the window, below or above the row.
MenuRect MenuPopupRect(const MenuRect& row, const MenuRect& window, float content_w,
                       float content_h, float scale);

} // namespace menu
