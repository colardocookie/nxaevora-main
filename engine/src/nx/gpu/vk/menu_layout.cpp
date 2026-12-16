// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The pure column rules of the engine menu (menu_layout.h).

#include "nx/gpu/vk/menu_layout.h"

#include <algorithm>
#include <cmath>

namespace menu {
namespace {

constexpr float kGap = 24.0f;
constexpr float kGapCount = 3.0f;
constexpr float kWideMinCanvas = 1152.0f;
constexpr float kRailWide = 232.0f;
constexpr float kRailMedium = 80.0f;
constexpr float kListMin = 240.0f;
constexpr float kListCompressMax = 604.0f;
constexpr float kPaneMinWide = 320.0f;
constexpr float kPaneMinMedium = 296.0f;
constexpr float kAvailSplit = 976.0f;
constexpr float kListMax = 720.0f;
constexpr float kListWideBase = 604.0f;
constexpr float kListWideGrowthDivisor = 2.0f;
constexpr float kPaneMax = 480.0f;

} // namespace

MenuColumns ComputeMenuColumns(int window_w, float scale) {
    if (!(scale > 0.0f)) scale = 1.0f;
    const int width = window_w > 0 ? window_w : 0;
    MenuColumns columns{};
    columns.canvas = std::round(static_cast<float>(width) / scale);
    columns.wide = columns.canvas >= kWideMinCanvas;
    columns.rail = columns.wide ? kRailWide : kRailMedium;
    columns.list_x = columns.rail + kGap;
    const float avail = std::max(0.0f, columns.canvas - columns.rail - kGapCount * kGap);
    const float pane_min = columns.wide ? kPaneMinWide : kPaneMinMedium;
    if (avail <= kAvailSplit) {
        columns.list_w =
            std::min(avail, std::max(kListMin, std::min(kListCompressMax, avail - pane_min)));
        columns.pane_w = avail - columns.list_w;
    } else {
        columns.list_w =
            std::min(kListMax, kListWideBase + (avail - kAvailSplit) / kListWideGrowthDivisor);
        columns.pane_w = std::min(kPaneMax, avail - columns.list_w);
    }
    columns.pane_x = columns.list_x + columns.list_w + kGap;
    return columns;
}

} // namespace menu
