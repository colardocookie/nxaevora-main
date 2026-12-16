// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The UI scale rule: 1.25 x max(display scale, height / 1080), clamped to
// 1.25..3.75, and a display scale that is not positive counts as 1.0. Every
// expected value is computed from that rule.

#include <cmath>
#include <cstdio>

#include "nx/gpu/vk/md3/md3_scale.h"

namespace {

constexpr double kTolerance = 1e-4;

struct Case {
    const char* name;
    int pixel_height;
    float display_scale;
    double expected;
};

const Case kCases[] = {
    {"720p at scale 1.0", 720, 1.0f, 1.25},
    {"1080p at scale 1.0", 1080, 1.0f, 1.25},
    {"2160p at scale 1.0", 2160, 1.0f, 2.5},
    {"1080p at scale 1.5", 1080, 1.5f, 1.875},
    {"1440p at scale 1.0", 1440, 1.0f, 1.6666666666666667},
    {"8640p at scale 1.0", 8640, 1.0f, 3.75},
    {"1080p at scale 0.0", 1080, 0.0f, 1.25},
    {"1080p at scale -2.0", 1080, -2.0f, 1.25},
    // NaN is not positive: without the guard it passes max() and clamp() as NaN.
    {"1080p at scale NaN", 1080, std::nanf(""), 1.25},
};

struct MenuCase {
    const char* name;
    int window_w;
    int window_h;
    float display_scale;
    double expected;
};

const MenuCase kMenuCases[] = {
    {"menu 1920x1080 at 1.0", 1920, 1080, 1.0f, 1.5},
    {"menu 1280x720 at 1.0", 1280, 720, 1.0f, 1.0},
    {"menu 3840x2160 at 1.0", 3840, 2160, 1.0f, 3.0},
    {"menu 3440x1440 at 1.0", 3440, 1440, 1.0f, 2.0},
    {"menu 1024x768 at 1.0", 1024, 768, 1.0f, 1.066667},
    {"menu 1280x800 at 1.0", 1280, 800, 1.0f, 1.111111},
    // The width limits fit: 1.5 * 1920 / 1080 is larger than 1080 / 960.
    {"menu 1080x1920 at 1.0", 1080, 1920, 1.0f, 1.125},
    {"menu 1920x1080 at 2.0", 1920, 1080, 2.0f, 2.0},
    // The height limits the floor: 1440 / 540 is less than display scale 3 and width 3440 / 960.
    {"menu 3440x1440 at 3.0", 3440, 1440, 3.0f, 2.666667},
    // The width limits the floor: 960 / 960 is less than display scale 2 and height 1080 / 540.
    {"menu 960x1080 at 2.0", 960, 1080, 2.0f, 1.0},
    {"menu 960x540 at 1.0", 960, 540, 1.0f, 1.0},
    {"menu 640x360 at 1.0", 640, 360, 1.0f, 1.0},
    {"menu 7680x4320 at 1.0", 7680, 4320, 1.0f, 4.5},
    {"menu 1920x1080 at 0.0", 1920, 1080, 0.0f, 1.5},
    {"menu 1920x1080 at -2.0", 1920, 1080, -2.0f, 1.5},
    {"menu 1920x1080 at NaN", 1920, 1080, std::nanf(""), 1.5},
    {"menu 0x1080 at 1.0", 0, 1080, 1.0f, 1.0},
    {"menu 1920x0 at 1.0", 1920, 0, 1.0f, 1.0},
};

bool Near(const char* name, double actual, double expected) {
    const double diff = std::fabs(actual - expected);
    if (!(diff <= kTolerance)) {  // a NaN result fails too
        std::printf("FAIL %s: got %.6f, expected %.6f (tolerance %.1e)\n", name, actual, expected,
                    kTolerance);
        return false;
    }
    return true;
}

bool CheckConstants() {
    if (!Near("kUiSizeFactor", md3::kUiSizeFactor, 1.25)) return false;
    if (!Near("kMinUiScale", md3::kMinUiScale, 1.25)) return false;
    if (!Near("kMaxUiScale", md3::kMaxUiScale, 3.75)) return false;
    if (!Near("kMinThemeScale", md3::kMinThemeScale, 1.0)) return false;
    if (!Near("kMaxThemeScale", md3::kMaxThemeScale, 4.5)) return false;
    if (md3::kReferenceHeightPx != 1080) {
        std::printf("FAIL kReferenceHeightPx: got %d, expected 1080\n", md3::kReferenceHeightPx);
        return false;
    }
    return true;
}

} // namespace

int main() {
    if (!CheckConstants()) return 1;
    for (const Case& test : kCases) {
        if (!Near(test.name, md3::UiScale(test.pixel_height, test.display_scale), test.expected)) {
            return 1;
        }
    }
    for (const MenuCase& test : kMenuCases) {
        if (!Near(test.name,
                  md3::MenuScale(test.window_w, test.window_h, test.display_scale),
                  test.expected)) {
            return 1;
        }
    }

    std::printf("md3_scale_test: all cases passed\n");
    return 0;
}
