// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The menu column rules (src/nx/gpu/vk/menu_layout.cpp). Every expected value
// comes from the decisions of the engine menu brief.

#include <cmath>
#include <cstdio>

#include "nx/gpu/vk/md3/md3_scale.h"
#include "nx/gpu/vk/menu_layout.h"

namespace {

constexpr double kTolerance = 1e-4;

bool Near(const char* name, double actual, double expected) {
    const double diff = std::fabs(actual - expected);
    if (!(diff <= kTolerance)) {
        std::printf("FAIL %s: got %.6f, expected %.6f (tolerance %.1e)\n", name, actual, expected,
                    kTolerance);
        return false;
    }
    return true;
}

bool Check(bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what);
    return ok;
}

struct ColumnCase {
    const char* name;
    int window_w;
    bool wide;
    float canvas;
    float rail;
    float list_x;
    float list_w;
    float pane_x;
    float pane_w;
};

const ColumnCase kColumnCases[] = {
    {"1280 columns", 1280, true, 1280.0f, 232.0f, 256.0f, 604.0f, 884.0f, 372.0f},
    {"1152 columns", 1152, true, 1152.0f, 232.0f, 256.0f, 528.0f, 808.0f, 320.0f},
    {"1100 columns", 1100, false, 1100.0f, 80.0f, 104.0f, 604.0f, 732.0f, 344.0f},
    {"960 columns", 960, false, 960.0f, 80.0f, 104.0f, 512.0f, 640.0f, 296.0f},
    {"1720 columns", 1720, true, 1720.0f, 232.0f, 256.0f, 720.0f, 1000.0f, 480.0f},
    {"640 columns", 640, false, 640.0f, 80.0f, 104.0f, 240.0f, 368.0f, 248.0f},
};

bool ColumnCases() {
    for (const ColumnCase& test : kColumnCases) {
        const menu::MenuColumns got = menu::ComputeMenuColumns(test.window_w, 1.0f);
        if (!Check(got.wide == test.wide, test.name)) return false;
        if (!Near(test.name, got.canvas, test.canvas)) return false;
        if (!Near(test.name, got.rail, test.rail)) return false;
        if (!Near(test.name, got.list_x, test.list_x)) return false;
        if (!Near(test.name, got.list_w, test.list_w)) return false;
        if (!Near(test.name, got.pane_x, test.pane_x)) return false;
        if (!Near(test.name, got.pane_w, test.pane_w)) return false;
    }
    return true;
}

bool WidthClassCases() {
    if (!Check(menu::ComputeMenuColumns(1152, 1.0f).wide, "1152 is wide")) return false;
    if (!Check(!menu::ComputeMenuColumns(1151, 1.0f).wide, "1151 is medium")) return false;
    const menu::MenuColumns linked =
        menu::ComputeMenuColumns(1280, md3::MenuScale(1280, 800, 1.0f));
    if (!Check(linked.wide, "1280 x 800 with MenuScale is wide")) return false;

    const menu::MenuColumns up = menu::ComputeMenuColumns(11516, 10.0f);
    if (!Check(up.wide, "11516 at scale 10 is wide")) return false;
    if (!Near("11516 at scale 10 canvas", up.canvas, 1152.0)) return false;
    const menu::MenuColumns down = menu::ComputeMenuColumns(11514, 10.0f);
    if (!Check(!down.wide, "11514 at scale 10 is medium")) return false;
    if (!Near("11514 at scale 10 canvas", down.canvas, 1151.0)) return false;
    return true;
}

bool CanvasRangeCases() {
    for (int canvas = 640; canvas <= 2400; ++canvas) {
        const menu::MenuColumns got =
            menu::ComputeMenuColumns(canvas, 1.0f);
        if (!Check(got.list_w >= 0.0f && got.pane_w >= 0.0f && got.canvas >= 0.0f &&
                       got.rail >= 0.0f,
                   "no negative width")) {
            return false;
        }
        if (!Near("list x", got.list_x, got.rail + 24.0)) return false;
        if (!Near("pane x", got.pane_x, got.list_x + got.list_w + 24.0)) return false;
        if (!Check(got.pane_x + got.pane_w + 24.0 <= static_cast<float>(canvas) + kTolerance,
                   "pane end plus gap fits the canvas")) {
            return false;
        }
    }
    return true;
}

bool InvalidScaleAndWidthCases() {
    const float bad_scales[] = {0.0f, -1.0f, std::nanf("")};
    for (float scale : bad_scales) {
        const menu::MenuColumns got = menu::ComputeMenuColumns(1280, scale);
        if (!Near("bad scale canvas", got.canvas, 1280.0)) return false;
        if (!Near("bad scale rail", got.rail, 232.0)) return false;
        if (!Near("bad scale list x", got.list_x, 256.0)) return false;
        if (!Near("bad scale list width", got.list_w, 604.0)) return false;
        if (!Near("bad scale pane x", got.pane_x, 884.0)) return false;
        if (!Near("bad scale pane width", got.pane_w, 372.0)) return false;
    }
    const int bad_widths[] = {0, -5};
    for (int width : bad_widths) {
        const menu::MenuColumns got = menu::ComputeMenuColumns(width, 1.0f);
        if (!Check(got.canvas >= 0.0f && got.rail >= 0.0f && got.list_w >= 0.0f &&
                       got.pane_w >= 0.0f,
                   "non-positive window width has no negative width")) {
            return false;
        }
    }
    return true;
}

} // namespace

int main() {
    if (!ColumnCases()) return 1;
    if (!WidthClassCases()) return 1;
    if (!CanvasRangeCases()) return 1;
    if (!InvalidScaleAndWidthCases()) return 1;

    std::printf("menu_layout_test: all cases passed\n");
    return 0;
}
