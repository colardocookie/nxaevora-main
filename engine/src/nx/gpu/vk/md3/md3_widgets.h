// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The MD3 widgets of the mockup. Each widget is one ImGui item: ItemAdd and
// ButtonBehavior give it an id, so keyboard and gamepad navigation move to it.
// The focus ring and the focus state layer use ImGuiContext::NavCursorVisible,
// so a mouse click leaves no focus ring.

#pragma once

#include <stddef.h>

#include <cmath>
#include <cstdint>

#include "imgui.h"
#include "nx/gpu/vk/md3/md3_layout.h"
#include "nx/gpu/vk/md3/md3_motion.h"

struct ImGuiWindow;
struct ImRect;

namespace md3 {

struct Theme;

// The state of one item in the frame, from RunItem's ButtonBehavior.
struct ItemState {
    bool hovered = false;
    bool held = false;
    bool pressed = false;
    bool focused = false;
    bool focus_visible = false;
};

// The Material Symbols Rounded code points of the icons that the mockup uses.
// Source: google/material-design-icons, variablefont/
// MaterialSymbolsRounded[FILL,GRAD,opsz,wght].codepoints (Apache-2.0), read on
// 2026-12-16.
namespace icon {
inline constexpr uint32_t kGame = 0xEA28;             // sports_esports
inline constexpr uint32_t kDisplay = 0xE30C;          // desktop_windows
inline constexpr uint32_t kGraphics = 0xE40A;         // palette
inline constexpr uint32_t kPerformance = 0xE9E4;      // speed
inline constexpr uint32_t kMouse = 0xE323;            // mouse
inline constexpr uint32_t kKeyboard = 0xE312;         // keyboard
inline constexpr uint32_t kControllers = 0xE30F;      // gamepad
inline constexpr uint32_t kOnScreenControls = 0xE913; // touch_app
inline constexpr uint32_t kDebug = 0xE868;            // bug_report
inline constexpr uint32_t kAbout = 0xE88E;            // info
inline constexpr uint32_t kClose = 0xE5CD;            // close
inline constexpr uint32_t kBuild = 0xF8CD;            // build (wrench)
inline constexpr uint32_t kRestart = 0xE5D5;          // refresh
inline constexpr uint32_t kArrowDropDown = 0xE5C5;    // arrow_drop_down
inline constexpr uint32_t kArrowDropUp = 0xE5C7;      // arrow_drop_up
inline constexpr uint32_t kExpandMore = 0xE5CF;       // expand_more
inline constexpr uint32_t kExpandLess = 0xE5CE;       // expand_less
inline constexpr uint32_t kVisibility = 0xE8F4;       // visibility
inline constexpr uint32_t kVisibilityOff = 0xE8F5;    // visibility_off
inline constexpr uint32_t kBackspace = 0xE14A;        // backspace
inline constexpr uint32_t kChevronLeft = 0xE5CB;      // chevron_left
inline constexpr uint32_t kChevronRight = 0xE5CC;     // chevron_right
inline constexpr uint32_t kEdit = 0xF097;             // edit
inline constexpr uint32_t kLogout = 0xE9BA;           // logout
inline constexpr uint32_t kContentCopy = 0xE14D;      // content_copy
inline constexpr uint32_t kFolderOpen = 0xE2C8;       // folder_open
inline constexpr uint32_t kOpenWith = 0xE89F;         // open_with
inline constexpr uint32_t kRestartAlt = 0xF053;       // restart_alt
inline constexpr uint32_t kImage = 0xE3F4;            // image
inline constexpr uint32_t kImageNotSupported = 0xF116; // image_not_supported
inline constexpr uint32_t kAdd = 0xE145;              // add
inline constexpr uint32_t kCheck = 0xE668;            // check
} // namespace icon

// Sizes in pixels at 1080p. Each one is multiplied by the theme scale.
inline constexpr float kSwitchHeightPx = 26.0f;
inline constexpr float kSwitchHandlePx = 20.0f;
// The handle grows from this diameter to kSwitchHandlePx when the switch is on.
inline constexpr float kSwitchHandleUnselectedPx = 16.0f;
inline constexpr float kSwitchHandleMarginPx = 3.0f;
inline constexpr float kButtonHeightPx = 36.0f;
inline constexpr float kButtonMinWidthPx = 64.0f;
inline constexpr float kButtonPaddingPx = 20.0f;
inline constexpr float kRailItemHeightPx = 40.0f;
inline constexpr float kRailItemCornerPx = 20.0f;
inline constexpr float kRailItemPaddingPx = 16.0f;
inline constexpr float kRailIconSizePx = 24.0f;
inline constexpr float kRailIconGapPx = 12.0f;
inline constexpr float kRailTooltipPaddingXPx = 8.0f;
inline constexpr float kRailTooltipPaddingYPx = 4.0f;
inline constexpr float kSectionLabelLineHeightPx = 16.0f;
inline constexpr float kSectionLabelInsetPx = 16.0f;
inline constexpr float kSectionLabelGapAbovePx = 12.0f;
inline constexpr float kSectionLabelGapBelowPx = 4.0f;
inline constexpr float kIconSizePx = 20.0f;
inline constexpr float kFocusRingPx = 2.0f;
inline constexpr float kStateHover = 0.08f;
inline constexpr float kStateFocus = 0.10f;
inline constexpr float kStatePress = 0.10f;
// Inner padding of a card on all 4 sides.
inline constexpr float kCardPaddingPx = 16.0f;

// The height, corner and padding of the number and text fields.
inline constexpr float kDropdownHeightPx = 44.0f;
inline constexpr float kDropdownCornerPx = 4.0f;
inline constexpr float kDropdownPaddingPx = 12.0f;
// Outline and caret of the number field, 1px at 1080p.
inline constexpr float kTextFieldOutlinePx = 1.0f;
inline constexpr float kTextFieldCaretPx = 1.0f;
// The field of the software keyboard's dialog: the mockup's height and inner padding, and the longest line it takes
// (OVERLAY_KB_TEXT, the game's box).
inline constexpr float kTextFieldDialogHeightPx = 56.0f;
inline constexpr float kTextFieldDialogPaddingPx = 16.0f;
inline constexpr size_t kTextFieldExternalMax = 3073;
inline constexpr float kMenuCornerPx = 4.0f;
inline constexpr float kMenuItemHeightPx = 40.0f;
inline constexpr float kMenuItemPaddingPx = 12.0f;
inline constexpr float kMenuVerticalPaddingPx = 8.0f;

// Frame time graph: the line over the last samples, the dashed target line.
inline constexpr int kFrameGraphSamples = 120;
inline constexpr float kFrameGraphHeightPx = 48.0f;
inline constexpr float kFrameGraphLinePx = 1.5f;
inline constexpr float kFrameGraphDashPx = 4.0f;
inline constexpr float kFrameGraphDashGapPx = 4.0f;
inline constexpr float kFrameGraphLabelGapPx = 2.0f;
// A sample above this factor of the target is drawn in the error color.
inline constexpr float kFrameGraphSpikeFactor = 1.5f;

enum class ButtonKind { Filled, Tonal, Outlined, Text, ErrorOutlined };

// Draws a button of the given MD3 kind. Returns true when it is pressed.
bool Button(const char* id, const char* label, ButtonKind kind);

// Draws a round icon button of 36x36 at 1080p.
bool IconButton(const char* id, uint32_t icon_code);

// Draws a key of the software keyboard's grid: the same box as IconButton but
// of the given width and the corner of the MD3 buttons. Returns true when the
// key is pressed.
bool KeyButton(const char* id, const char* label, float width, ButtonKind kind);
bool KeyIconButton(const char* id, uint32_t icon_code, float width, ButtonKind kind);

// The text size of the regular font unless font is given; a NULL font or text gives (0, size).
ImVec2 TextSize(const char* text, float size, ImFont* font = nullptr);

// Draws text at pos with the current window draw list.
void DrawTextAt(const char* text, ImVec2 pos, float size, ImU32 color, float alpha_mul = 1.0f,
                ImFont* font = nullptr);

// Draws a centered Material Symbols icon glyph in box.
void DrawIcon(uint32_t codepoint, const ImRect& box, float size, ImU32 color, float alpha_mul = 1.0f);

// Draws the focus ring of a widget box.
void DrawFocusRing(const ImRect& box, float rounding, const Theme& theme, bool focus_visible);

// The state layer alpha of an item for hover, focus and press.
float TweenLayerAlpha(TweenId id, const ItemState& state);

// The visible area of the page window.
ImRect PageVisibleRect();

// Draws the switch in box with the given value and enabled state. The handle
// sizes follow the height of box; the state layer and the ring use tween_id and state.
void DrawSwitch(const ImRect& box, bool value, bool enabled, ImGuiID tween_id, const ItemState& state);

// Draws a navigation rail item: an icon and label in a full pill, or only a
// centered icon with a tooltip of the label when collapsed.
bool NavItem(const char* id, uint32_t icon_code, const char* label, bool selected, bool collapsed);

// Draws a rail section label: 12 above, a 16 line and 4 below, inset 16 from
// the content left, in label medium on_surface_variant.
void SectionLabel(const char* text);

// A card: a rounded surfaceContainerLow child that sizes itself to its content.
void CardBegin(const char* id);
void CardEnd();

// A body text line wrapped to the available width.
void BodyText(const char* text);

// Draws the items of an open dropdown popup in the current window. closing
// disables the items and is set on a pick; menu_alpha fades the items. Returns
// true when an item was picked.
bool ComboItems(int* index, const char* const* items, int count, const int* disabled, int disabled_count,
                bool* closing, float menu_alpha);

// Draws the last count samples of ms in a primary line, a dashed reference
// line at target_ms with its value at the right end, and each sample above
// 1.5 x target_ms in the error color. It takes no input. A scale above 0
// overrides the theme scale for its sizes and text; 0 uses the theme scale.
void FrameTimeGraph(const char* id, const float* ms, int count, float target_ms, ImVec2 size,
                    float scale = 0.0f);

// An MD3 outlined text field of the dropdown height, the same look as the
// number field. A click, Enter or A starts the edit. Enter or a loss of focus
// commits into value (size of the line, as snprintf takes it), Esc cancels. A
// page change commits the edit and a menu close cancels it. Returns true on a
// commit whose text differs from value. A size above kTextFieldMax draws
// nothing and returns false.
//
// The options draw the field of the software keyboard's dialog instead: the
// caller owns the line and its byte cursor, the field draws them and only the
// visibility button changes the state. guide is the hint of an empty line,
// password hides each character as a dot, max_units is the UTF-16 unit limit of
// the line, and password_shown toggles the visibility button. A null cursor
// draws the caret at the end of the line. A size above kTextFieldExternalMax
// draws nothing.
struct TextFieldOptions {
    const char* guide;
    bool password;
    unsigned max_units;
    bool* password_shown;
    int* cursor;
};

bool TextField(const char* id, char* value, size_t size, const TextFieldOptions* options = nullptr);

// An MD3 outlined number field of the dropdown height. A click, Enter or A
// starts the edit. Enter or a loss of focus commits, Esc cancels, and only
// digits go in. A page change commits the edit and a menu close cancels it.
// Returns true on each valid commit and each Left/Right step that changes it.
bool NumberField(const char* id, int* value, int lo, int hi, int step);

// A linear progress bar of the given width. A fraction of 0 or more is
// determinate, clamped to 0..1 (a NaN gives 0); a negative fraction is the
// indeterminate form, moved by time seconds. The indicator is the primary
// colour, the track outline_variant.
inline constexpr float kProgressBarHeightPx = 8.0f;
void ProgressBar(float fraction, float seconds, float width);

// The ring gauge sizes in px at 1080p: the mockup's 50 px box (Detailed),
// its 42 px box (Standard), 5.5 px stroke and 19 px radius of the 50 viewBox.
inline constexpr float kRingGaugeDiameterPx = 50.0f;
inline constexpr float kRingGaugeCompactDiameterPx = 42.0f;
inline constexpr float kRingGaugeStrokePx = 5.5f;
inline constexpr float kRingGaugeRadiusPx = 19.0f;
inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kRingGaugeStartRadians = -kPi * 0.5f;

// The arc of a ring gauge for fraction clamped with ProgressFraction: it
// starts at the top and runs clockwise. Radius and endpoints follow the
// mockup's ratio of the 50 px box; a diameter of 0 or less gives a 0 radius.
struct RingGaugeArc {
    float sweep_radians;
    float radius;
    float start_x;
    float start_y;
    float end_x;
    float end_y;
};
inline RingGaugeArc RingGaugeArcFor(float fraction, float center_x, float center_y, float diameter) {
    const float clamped = ProgressFraction(fraction);
    const float sweep = clamped * 2.0f * kPi;
    const float radius =
        diameter > 0.0f ? kRingGaugeRadiusPx * (diameter / kRingGaugeDiameterPx) : 0.0f;
    const float end = kRingGaugeStartRadians + sweep;
    return {sweep,
            radius,
            center_x + radius * std::cos(kRingGaugeStartRadians),
            center_y + radius * std::sin(kRingGaugeStartRadians),
            center_x + radius * std::cos(end),
            center_y + radius * std::sin(end)};
}

// The top-left corner that centers a text of text_width by text_height in a
// box at box_x, box_y of box_width by box_height.
struct CenteredTextPos {
    float x;
    float y;
};
inline CenteredTextPos CenteredTextPosIn(float box_x, float box_y, float box_width, float box_height,
                                          float text_width, float text_height) {
    return {box_x + (box_width - text_width) * 0.5f, box_y + (box_height - text_height) * 0.5f};
}

enum class RingGaugeSize { kDetailed, kCompact };

// Draws a ring gauge: an outline_variant track, a round-capped value arc in
// color for the clamped fraction, and percent_text centered when not NULL.
// The diameter is kRingGaugeDiameterPx or kRingGaugeCompactDiameterPx. A scale
// above 0 overrides the theme scale for its sizes and text; 0 uses the theme scale.
void RingGauge(float fraction, RingGaugeSize size, ImU32 color, const char* percent_text = nullptr,
               float scale = 0.0f);

// The segmented bar sizes in px at 1080p: the mockup's 7 px bar, 4 px corner
// and 2 px budget tick with 2 px overhang and 1 px corner.
inline constexpr float kSegmentedBarHeightPx = 7.0f;
inline constexpr float kSegmentedBarCornerPx = 4.0f;
inline constexpr float kSegmentedBarTickWidthPx = 2.0f;
inline constexpr float kSegmentedBarTickOverhangPx = 2.0f;
inline constexpr float kSegmentedBarTickCornerPx = 1.0f;
inline constexpr int kSegmentedBarMaxSegments = 8;

// Clamps each fraction with ProgressFraction; when the sum is above 1, all
// widths scale down to fill width. Writes at most max_widths widths and
// returns the count written. A NULL array, count <= 0 or width <= 0 gives
// zero widths.
inline int SegmentedBarWidths(const float* fractions, int count, float width, float* widths,
                              int max_widths) {
    if (widths == nullptr || max_widths <= 0 || count <= 0) return 0;
    const int written = count < max_widths ? count : max_widths;
    const bool valid_width = width > 0.0f && std::isfinite(width);
    if (fractions == nullptr || !valid_width) {
        for (int i = 0; i < written; ++i) widths[i] = 0.0f;
        return written;
    }
    float total = 0.0f;
    for (int i = 0; i < count; ++i) total += ProgressFraction(fractions[i]);
    const float scale = total > 1.0f ? 1.0f / total : 1.0f;
    for (int i = 0; i < written; ++i) {
        widths[i] = ProgressFraction(fractions[i]) * scale * width;
    }
    return written;
}

// The x offset of a budget tick in a bar of width: the fraction clamped to
// 0..1 times width. A width of 0 or less, or not finite, gives 0.
inline float BudgetTickOffset(float fraction, float width) {
    if (!(width > 0.0f) || !std::isfinite(width)) return 0.0f;
    return ProgressFraction(fraction) * width;
}

// Draws a horizontal bar of count segments in the given colors on a
// surface_container_high track with rounded ends. A budget_tick of 0 or more
// draws a primary marker at that clamped fraction; a negative value draws
// none. fractions and colors each hold count entries. A scale above 0
// overrides the theme scale for its sizes; 0 uses the theme scale.
void SegmentedBar(const float* fractions, const ImU32* colors, int count, float width,
                  float budget_tick = -1.0f, float scale = 0.0f);

// The section header sizes in px at 1080p: the mockup's 3x13 px accent bar
// with 2 px corner, 7 px accent gap, 8 px title-meta gap and 5 px bottom gap.
inline constexpr float kSectionHeaderAccentWidthPx = 3.0f;
inline constexpr float kSectionHeaderAccentHeightPx = 13.0f;
inline constexpr float kSectionHeaderAccentCornerPx = 2.0f;
inline constexpr float kSectionHeaderAccentGapPx = 7.0f;
inline constexpr float kSectionHeaderGapPx = 8.0f;
inline constexpr float kSectionHeaderBottomPx = 5.0f;

// The layout of a section header at x, y of width and content height height
// in scaled pixels: the accent bar, the title after it, and the meta text
// right-aligned with its width clamped to keep kSectionHeaderGapPx from the
// title. Without meta the meta offset is width and the meta width is 0.
struct SectionHeaderLayout {
    float accent_x;
    float accent_y;
    float accent_width;
    float accent_height;
    float title_x;
    float title_y;
    float meta_x;
    float meta_y;
    float meta_width;
};
inline SectionHeaderLayout LayoutSectionHeader(float x, float y, float width, float height,
                                               float scale, float title_width, float title_height,
                                               float meta_width, float meta_height, bool has_meta) {
    const float accent_width = kSectionHeaderAccentWidthPx * scale;
    const float accent_height = kSectionHeaderAccentHeightPx * scale;
    const float accent_x = x;
    const float accent_y = y + (height - accent_height) * 0.5f;
    const float title_x = accent_x + accent_width + kSectionHeaderAccentGapPx * scale;
    const float title_y = y + (height - title_height) * 0.5f;
    float meta_w = has_meta ? meta_width : 0.0f;
    if (!(meta_w > 0.0f)) meta_w = 0.0f;
    const float max_meta = width - (accent_width + kSectionHeaderAccentGapPx * scale + title_width) -
                           kSectionHeaderGapPx * scale;
    if (meta_w > max_meta) meta_w = max_meta;
    if (!(meta_w > 0.0f)) meta_w = 0.0f;
    const float meta_x = x + width - meta_w;
    const float meta_y = y + (height - meta_height) * 0.5f;
    return {accent_x, accent_y, accent_width, accent_height, title_x, title_y, meta_x,
            meta_y,   meta_w};
}

// Draws a section header: a 3 px accent bar in accent_color, the title in
// label_large on_surface, and optional meta right-aligned in label_medium
// on_surface_variant. Reserves width x (height + kSectionHeaderBottomPx).
// A scale above 0 overrides the theme scale for its sizes and text; 0 uses
// the theme scale.
void SectionHeader(const char* title, const char* meta, ImU32 accent_color, float scale = 0.0f);

// Opens the dialog of this id. BeginPopupModal with the MD3 dialog look.
void DialogOpen(const char* id);
// Starts the close fade of the dialog that DialogBegin began. Call it in place
// of ImGui::CloseCurrentPopup().
void DialogClose();
// content_width_px fixes the content width before the first measure frame, so the
// wrapped body text has its final width when the window sizes itself. 0 keeps the
// width from the measured content. gamepad_back_closes starts the close fade on
// the gamepad's B; the software keyboard's dialog passes false, where B is Backspace.
bool DialogBegin(const char* id, const char* header, float content_width_px = 0.0f,
                 bool gamepad_back_closes = true);
// Must be called once for each DialogBegin; it pops only what BeginPopup pushed.
void DialogEnd(bool open);

// Closes the open dialog popups and resets their fade and DialogBegin state. The
// dialog named keep_id stays open; NULL closes every dialog. It guards a missing
// ImGui context, so ResetUiState can call it.
void CancelDialogs(const char* keep_id);

// True when any ImGui popup or dialog is open (a dropdown or a dialog).
bool AnyPopupOpen();

// True while a number or text field of this frame or the frame before takes the text keys.
bool TextEditing();

// Cancels every number and text field edit without a commit. Call it when the menu closes.
void CancelTextEditing();

// The id and screen box of the first nav item drawn inside the page. The rail
// uses it to send D-pad right to the first page control.
struct NavAnchor {
    ImGuiID id;
    ImVec2 min;
    ImVec2 max;
    ImGuiWindow* window;
};

void BeginNavAnchorCapture();
NavAnchor EndNavAnchorCapture();

} // namespace md3
