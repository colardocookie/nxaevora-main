// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The list of a page of the engine menu: draws the groups and rows and runs the
// input of a row. The strings of the rows live until the end of the frame.

#pragma once

#include <cstddef>

#include "imgui.h"
#include "imgui_internal.h"
#include "nx/gpu/vk/menu_rows.h"

namespace menu {

// The live value of a row's control. Only the fields of the row's kind are used.
struct MenuControl {
    bool on = false;                                    // kSwitch
    int ivalue = 0, lo = 0, hi = 0, step = 1;           // kNumber, and kSlider of an int
    bool is_float = false;                              // kSlider of a float
    float fvalue = 0.0f, flo = 0.0f, fhi = 0.0f;
    char* text = nullptr;                               // kText: the buffer that the field edits
    size_t text_size = 0;
};

// The choices of a dropdown. The strings live until the end of the frame.
struct MenuChoices {
    const char* const* items = nullptr;
    int count = 0;
    int index = 0;
    const int* disabled = nullptr;
    int disabled_count = 0;
};

// Gives the choices of row; the list calls it only for the row whose dropdown is open.
using MenuChoicesFn = MenuChoices (*)(int row);

enum class MenuEventType { kNone, kAction, kChoice, kInt, kFloat, kText, kEnterPane };

struct MenuEvent {
    MenuEventType type = MenuEventType::kNone;
    int row = -1;
    MenuAction action = MenuAction::kNone;  // kAction: kToggle of a switch, kRun of an action row
    int ivalue = 0;                         // kChoice: the index, kInt: the value
    float fvalue = 0.0f;                    // kFloat
};

// Focus and scroll facts of the last drawn list, in screen pixels.
struct MenuListFocus {
    ImGuiID id = 0;       // the row with the nav focus, 0 for none
    ImRect box;
    bool first = false;
    bool last = false;
};

// True while a dropdown or an edit of the list is open or starts in the next frame.
bool MenuListBusy();

// Drops the open edit and the drag, as a page change or a menu close does.
void MenuListReset();

// Resolves the selection from the nav focus of the current window, then draws all rows. focus_selected moves the nav focus to the selected row.
// selected gets the index of the selected row, or -1.
MenuEvent MenuListDraw(MenuSelection& selection, const MenuRow* rows, const MenuControl* controls, int count,
                       float width_px, bool frozen, bool focus_selected, bool nav_cursor, MenuChoicesFn choices,
                       int* selected, MenuListFocus* focus);

} // namespace menu
