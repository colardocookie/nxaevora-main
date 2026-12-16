// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The supporting pane of the engine menu: draws the content of the selected
// row in its box. The page gives the strings; they live until the end of the frame.

#pragma once

#include <cstdint>

#include "imgui.h"
#include "imgui_internal.h"

namespace menu {

// The content of the pane. The strings live until the end of the frame. NULL or "" leaves a part out.
struct MenuPaneContent {
    uint32_t row_id = 0;                // MenuRowId of the row: a change scrolls the pane to the top
    const char* title = nullptr;
    const char* help = nullptr;
    const char* range_text = nullptr;   // "0 to 100"
    const char* default_text = nullptr;
    const char* notice = nullptr;       // a fact on the row that does not disable it
    const char* note = nullptr;         // the last line: when a change applies, or why it cannot change
};

// Draws the pane in box (screen pixels) as a child window of the current window.
void MenuPaneDraw(const MenuPaneContent& content, const ImRect& box);

} // namespace menu
