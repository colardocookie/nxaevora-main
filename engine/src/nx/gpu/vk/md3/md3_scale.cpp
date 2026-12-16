// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The UI scale of the engine menu (md3_scale.h).

#include "nx/gpu/vk/md3/md3_scale.h"

#include <algorithm>

namespace md3 {

float UiScale(int pixel_height, float display_scale) {
    if (!(display_scale > 0.0f)) display_scale = 1.0f;
    float scale = display_scale;
    if (pixel_height > 0) {
        const float height_scale =
            static_cast<float>(pixel_height) / static_cast<float>(kReferenceHeightPx);
        scale = std::max(scale, height_scale);
    }
    return std::clamp(scale * kUiSizeFactor, kMinUiScale, kMaxUiScale);
}

float MenuScale(int window_w, int window_h, float display_scale) {
    if (window_w <= 0 || window_h <= 0) return kMinThemeScale;
    if (!(display_scale > 0.0f)) display_scale = 1.0f;
    const float width = static_cast<float>(window_w);
    const float height = static_cast<float>(window_h);
    const float width_fit = width / kMenuMinCanvasWidth;
    const float fit = std::min(kMenuHeightFactor * height / static_cast<float>(kReferenceHeightPx), width_fit);
    const float floor_scale =
        std::min(display_scale, std::min(width_fit, height / kMenuMinCanvasHeight));
    return std::clamp(std::max(fit, floor_scale), kMinThemeScale, kMaxThemeScale);
}

} // namespace md3
