// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The pure column rules of the engine menu. No ImGui, so the layout test links
// this file alone.

#pragma once

namespace menu {

// The columns of the menu frame, in units at the current menu scale.
struct MenuColumns {
    bool wide;
    float canvas;
    float rail;
    float list_x;
    float list_w;
    float pane_x;
    float pane_w;
};

// Computes the columns of the frame for a window width and menu scale. A scale
// that is not positive counts as 1; a negative window width counts as 0.
MenuColumns ComputeMenuColumns(int window_w, float scale);

} // namespace menu
