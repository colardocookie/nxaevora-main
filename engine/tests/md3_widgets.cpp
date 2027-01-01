// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The pure rules of the overlay draw helpers (md3_widgets.h): the ring gauge
// arc, the segmented bar widths and tick, and the section header layout.

#include <cmath>
#include <cstdio>

#include "nx/gpu/vk/md3/md3_widgets.h"

namespace {

constexpr double kTolerance = 1e-4;
constexpr double kTwoPi = 6.28318530717958647692;

bool Near(const char* name, double actual, double expected) {
    const double diff = std::fabs(actual - expected);
    if (!(diff <= kTolerance)) { // a NaN result fails too
        std::printf("FAIL %s: got %.6f, expected %.6f (tolerance %.1e)\n", name, actual, expected,
                    kTolerance);
        return false;
    }
    return true;
}

bool RingGaugeCases() {
    // Center (25, 25), diameter 50: radius 19, start at the top (25, 6).
    const md3::RingGaugeArc empty = md3::RingGaugeArcFor(0.0f, 25.0f, 25.0f, 50.0f);
    if (!Near("ring 0 sweep", empty.sweep_radians, 0.0)) return false;
    if (!Near("ring 0 start x", empty.start_x, 25.0)) return false;
    if (!Near("ring 0 start y", empty.start_y, 6.0)) return false;
    if (!Near("ring 0 end x", empty.end_x, 25.0)) return false;
    if (!Near("ring 0 end y", empty.end_y, 6.0)) return false;

    // Quarter: clockwise sweep pi/2 ends at angle 0, center + (radius, 0) = (44, 25).
    const md3::RingGaugeArc quarter = md3::RingGaugeArcFor(0.25f, 25.0f, 25.0f, 50.0f);
    if (!Near("ring quarter sweep", quarter.sweep_radians, kTwoPi * 0.25)) return false;
    if (!Near("ring quarter start x", quarter.start_x, 25.0)) return false;
    if (!Near("ring quarter start y", quarter.start_y, 6.0)) return false;
    if (!Near("ring quarter end x", quarter.end_x, 44.0)) return false;
    if (!Near("ring quarter end y", quarter.end_y, 25.0)) return false;

    // Half: sweep pi, end at the bottom (25, 44).
    const md3::RingGaugeArc half = md3::RingGaugeArcFor(0.5f, 25.0f, 25.0f, 50.0f);
    if (!Near("ring half sweep", half.sweep_radians, kTwoPi * 0.5)) return false;
    if (!Near("ring half end x", half.end_x, 25.0)) return false;
    if (!Near("ring half end y", half.end_y, 44.0)) return false;

    // Full: sweep 2 pi, end back at the top.
    const md3::RingGaugeArc full = md3::RingGaugeArcFor(1.0f, 25.0f, 25.0f, 50.0f);
    if (!Near("ring full sweep", full.sweep_radians, kTwoPi)) return false;
    if (!Near("ring full end x", full.end_x, 25.0)) return false;
    if (!Near("ring full end y", full.end_y, 6.0)) return false;

    // Out of range clamps as ProgressFraction: negative and NaN give 0, above 1 gives 1.
    const md3::RingGaugeArc below = md3::RingGaugeArcFor(-0.25f, 25.0f, 25.0f, 50.0f);
    if (!Near("ring negative sweep", below.sweep_radians, 0.0)) return false;
    if (!Near("ring negative end x", below.end_x, 25.0)) return false;
    if (!Near("ring negative end y", below.end_y, 6.0)) return false;
    const md3::RingGaugeArc above = md3::RingGaugeArcFor(1.5f, 25.0f, 25.0f, 50.0f);
    if (!Near("ring above sweep", above.sweep_radians, kTwoPi)) return false;
    if (!Near("ring above end x", above.end_x, 25.0)) return false;
    if (!Near("ring above end y", above.end_y, 6.0)) return false;
    const md3::RingGaugeArc nan = md3::RingGaugeArcFor(std::nanf(""), 25.0f, 25.0f, 50.0f);
    if (!Near("ring NaN sweep", nan.sweep_radians, 0.0)) return false;
    if (!Near("ring NaN end x", nan.end_x, 25.0)) return false;
    if (!Near("ring NaN end y", nan.end_y, 6.0)) return false;

    // The 42 px box scales the 19 px radius by 42/50.
    const md3::RingGaugeArc compact = md3::RingGaugeArcFor(0.5f, 25.0f, 25.0f, 42.0f);
    if (!Near("ring compact radius", compact.radius, 19.0 * 42.0 / 50.0)) return false;
    if (!Near("ring compact end y", compact.end_y, 25.0 + 19.0 * 42.0 / 50.0)) return false;

    // A diameter of 0 or less gives a 0 radius, so the endpoints stay at the center.
    const md3::RingGaugeArc zero = md3::RingGaugeArcFor(0.5f, 25.0f, 25.0f, 0.0f);
    if (!Near("ring zero diameter radius", zero.radius, 0.0)) return false;
    if (!Near("ring zero diameter start x", zero.start_x, 25.0)) return false;
    if (!Near("ring zero diameter start y", zero.start_y, 25.0)) return false;
    if (!Near("ring zero diameter end x", zero.end_x, 25.0)) return false;
    if (!Near("ring zero diameter end y", zero.end_y, 25.0)) return false;
    if (!Near("ring zero diameter sweep", zero.sweep_radians, kTwoPi * 0.5)) return false;
    const md3::RingGaugeArc negative = md3::RingGaugeArcFor(0.5f, 25.0f, 25.0f, -50.0f);
    if (!Near("ring negative diameter radius", negative.radius, 0.0)) return false;
    if (!Near("ring negative diameter start x", negative.start_x, 25.0)) return false;
    if (!Near("ring negative diameter start y", negative.start_y, 25.0)) return false;
    if (!Near("ring negative diameter end x", negative.end_x, 25.0)) return false;
    if (!Near("ring negative diameter end y", negative.end_y, 25.0)) return false;
    if (!Near("ring negative diameter sweep", negative.sweep_radians, kTwoPi * 0.5)) return false;

    const md3::CenteredTextPos pos =
        md3::CenteredTextPosIn(100.0f, 200.0f, 50.0f, 50.0f, 20.0f, 12.0f);
    if (!Near("centered text x", pos.x, 115.0)) return false;
    if (!Near("centered text y", pos.y, 219.0)) return false;
    return true;
}

bool SegmentedBarCases() {
    float widths[8] = {};
    const float unequal[] = {0.2f, 0.3f, 0.5f};
    int count = md3::SegmentedBarWidths(unequal, 3, 200.0f, widths, 8);
    if (count != 3) {
        std::printf("FAIL segmented unequal count: got %d\n", count);
        return false;
    }
    if (!Near("segmented unequal 0", widths[0], 40.0)) return false;
    if (!Near("segmented unequal 1", widths[1], 60.0)) return false;
    if (!Near("segmented unequal 2", widths[2], 100.0)) return false;

    const float equal[] = {0.25f, 0.25f, 0.25f, 0.25f};
    count = md3::SegmentedBarWidths(equal, 4, 100.0f, widths, 8);
    if (count != 4) {
        std::printf("FAIL segmented equal count: got %d\n", count);
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        if (!Near("segmented equal", widths[i], 25.0)) return false;
    }

    // A total above 1 scales all widths down to fill the bar.
    const float over[] = {0.5f, 0.5f, 0.5f};
    count = md3::SegmentedBarWidths(over, 3, 100.0f, widths, 8);
    if (count != 3) return false;
    for (int i = 0; i < 3; ++i) {
        if (!Near("segmented over", widths[i], 100.0 / 3.0)) return false;
    }

    // Each fraction clamps first: 2 becomes 1, and the sum 1.5 scales to 1.
    const float clamped[] = {2.0f, 0.5f};
    count = md3::SegmentedBarWidths(clamped, 2, 100.0f, widths, 8);
    if (count != 2) return false;
    if (!Near("segmented clamped 0", widths[0], 200.0 / 3.0)) return false;
    if (!Near("segmented clamped 1", widths[1], 100.0 / 3.0)) return false;

    // Negative and NaN fractions give 0-width segments.
    const float invalid[] = {-0.5f, std::nanf(""), 0.5f};
    count = md3::SegmentedBarWidths(invalid, 3, 100.0f, widths, 8);
    if (count != 3) return false;
    if (!Near("segmented negative", widths[0], 0.0)) return false;
    if (!Near("segmented NaN", widths[1], 0.0)) return false;
    if (!Near("segmented valid", widths[2], 50.0)) return false;

    // NULL fractions and a zero width give zero widths.
    count = md3::SegmentedBarWidths(nullptr, 2, 100.0f, widths, 8);
    if (count != 2) return false;
    if (!Near("segmented NULL 0", widths[0], 0.0)) return false;
    if (!Near("segmented NULL 1", widths[1], 0.0)) return false;
    count = md3::SegmentedBarWidths(unequal, 3, 0.0f, widths, 8);
    if (count != 3) return false;
    if (!Near("segmented zero width", widths[0], 0.0)) return false;

    // The budget tick position clamps the fraction to 0..1.
    if (!Near("tick inside", md3::BudgetTickOffset(0.9f, 200.0f), 180.0)) return false;
    if (!Near("tick negative", md3::BudgetTickOffset(-0.5f, 200.0f), 0.0)) return false;
    if (!Near("tick above 1", md3::BudgetTickOffset(1.5f, 200.0f), 200.0)) return false;
    if (!Near("tick NaN", md3::BudgetTickOffset(std::nanf(""), 200.0f), 0.0)) return false;
    if (!Near("tick zero width", md3::BudgetTickOffset(0.25f, 0.0f), 0.0)) return false;
    if (!Near("tick quarter", md3::BudgetTickOffset(0.25f, 80.0f), 20.0)) return false;
    return true;
}

bool SectionHeaderCases() {
    // Accent 3 x 13 px, 7 px gap, centered vertically in a 20 px header.
    const md3::SectionHeaderLayout layout = md3::LayoutSectionHeader(
        10.0f, 20.0f, 300.0f, 20.0f, 1.0f, 40.0f, 16.0f, 60.0f, 12.0f, true);
    if (!Near("header accent x", layout.accent_x, 10.0)) return false;
    if (!Near("header accent y", layout.accent_y, 23.5)) return false;
    if (!Near("header accent width", layout.accent_width, 3.0)) return false;
    if (!Near("header accent height", layout.accent_height, 13.0)) return false;
    if (!Near("header title x", layout.title_x, 20.0)) return false;
    if (!Near("header title y", layout.title_y, 22.0)) return false;
    if (!Near("header meta x", layout.meta_x, 250.0)) return false;
    if (!Near("header meta y", layout.meta_y, 24.0)) return false;
    if (!Near("header meta width", layout.meta_width, 60.0)) return false;

    // The meta width stops 8 px after the title: 100 - (3 + 7 + 80) - 8 = 2.
    const md3::SectionHeaderLayout tight = md3::LayoutSectionHeader(
        10.0f, 20.0f, 100.0f, 20.0f, 1.0f, 80.0f, 16.0f, 50.0f, 12.0f, true);
    if (!Near("header tight meta width", tight.meta_width, 2.0)) return false;
    if (!Near("header tight meta x", tight.meta_x, 108.0)) return false;

    // Without meta the meta offset is the right edge.
    const md3::SectionHeaderLayout no_meta = md3::LayoutSectionHeader(
        10.0f, 20.0f, 100.0f, 20.0f, 1.0f, 80.0f, 16.0f, 50.0f, 12.0f, false);
    if (!Near("header no meta width", no_meta.meta_width, 0.0)) return false;
    if (!Near("header no meta x", no_meta.meta_x, 110.0)) return false;

    // A title wider than the bar gives max_meta = 100 - (3 + 7 + 200) - 8 = -118;
    // the non-positive clamp gives width 0 and the meta offset is the right edge 110.
    const md3::SectionHeaderLayout wide_title = md3::LayoutSectionHeader(
        10.0f, 20.0f, 100.0f, 20.0f, 1.0f, 200.0f, 16.0f, 50.0f, 12.0f, true);
    if (!Near("header wide title meta width", wide_title.meta_width, 0.0)) return false;
    if (!Near("header wide title meta x", wide_title.meta_x, 110.0)) return false;

    // At scale 1.25 the accent is 3.75 x 16.25 px and the gaps scale too.
    const md3::SectionHeaderLayout scaled = md3::LayoutSectionHeader(
        10.0f, 20.0f, 300.0f, 20.0f, 1.25f, 50.0f, 20.0f, 75.0f, 15.0f, true);
    if (!Near("header scaled accent width", scaled.accent_width, 3.75)) return false;
    if (!Near("header scaled accent height", scaled.accent_height, 16.25)) return false;
    if (!Near("header scaled accent y", scaled.accent_y, 21.875)) return false;
    if (!Near("header scaled title x", scaled.title_x, 22.5)) return false;
    if (!Near("header scaled title y", scaled.title_y, 20.0)) return false;
    if (!Near("header scaled meta x", scaled.meta_x, 235.0)) return false;
    if (!Near("header scaled meta y", scaled.meta_y, 22.5)) return false;
    return true;
}

} // namespace

int main() {
    if (!RingGaugeCases()) return 1;
    if (!SegmentedBarCases()) return 1;
    if (!SectionHeaderCases()) return 1;
    std::printf("md3_widgets_test: all cases passed\n");
    return 0;
}
