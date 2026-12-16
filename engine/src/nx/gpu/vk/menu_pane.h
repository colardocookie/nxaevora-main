// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The supporting pane of the engine menu: draws the content of the selected
// row in its box. The page gives the strings; they live until the end of the frame.

#pragma once

#include <cstdint>

#include "imgui.h"
#include "imgui_internal.h"
#include "nx/gpu/vk/md3/md3_widgets.h"
#include "nx/gpu/vk/menu_rows.h"

namespace menu {

struct MenuPaneFact {
    const char* name = nullptr;
    const char* value = nullptr;
};

// One choice of a dropdown that has choice texts: its label as the dropdown shows it, its text (NULL for none),
// and whether it is the active choice.
struct MenuPaneChoice {
    const char* label = nullptr;
    const char* text = nullptr;
    bool active = false;
};

struct MenuPaneButton {
    MenuAction action = MenuAction::kNone;
    const char* label = nullptr;
    md3::ButtonKind kind = md3::ButtonKind::Text;
    bool enabled = true;
    bool own_line = false; // starts a new line before this button
};

// The content of the pane. The strings live until the end of the frame. NULL or "" leaves a part out.
struct MenuPaneContent {
    uint32_t row_id = 0;                // MenuRowId of the row: a change scrolls the pane to the top
    const char* title = nullptr;
    const char* help = nullptr;
    const char* range_text = nullptr;   // "0 to 100"
    const char* default_text = nullptr;
    const MenuPaneFact* facts = nullptr;
    int fact_count = 0;
    const MenuPaneChoice* choices = nullptr; // a dropdown's choices, after the divider when it has any choice text
    int choice_count = 0;
    ImTextureRef logo;                  // square 96, corner 24, above the title; no texture keeps no space
    const float* frame_ms = nullptr;    // frame graph samples
    int frame_count = 0;
    float frame_target_ms = 0.0f;
    bool picture = false;
    ImTextureRef texture;
    ImVec2 uv0 = ImVec2(0.0f, 0.0f);
    ImVec2 uv1 = ImVec2(1.0f, 1.0f);
    bool picture_empty = false;
    const char* notice = nullptr;       // a fact on the row that does not disable it
    const char* note = nullptr;         // the last line: when a change applies, or why it cannot change
    const MenuPaneButton* buttons = nullptr;
    int button_count = 0;               // at most 4
};

// Draws the pane in box (screen pixels) as a child window of the current window.
// Returns the action of the pressed button, else kNone.
MenuAction MenuPaneDraw(const MenuPaneContent& content, const ImRect& box);

// The focus of the pane buttons, set only by Right on a slot or binding row.
bool MenuPaneFocused();
void MenuPaneEnter();
void MenuPaneLeave();

} // namespace menu
