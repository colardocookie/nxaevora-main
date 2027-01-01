// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The MD3 widgets of the mockup. Each widget is one ImGui item: ItemAdd and
// ButtonBehavior give it an id, so keyboard and gamepad navigation reach it.

#include "nx/gpu/vk/md3/md3_widgets.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "imgui_internal.h"
#include "nx/gpu/vk/imgui_text.h"
#include "nx/gpu/vk/md3/md3_layout.h"
#include "nx/gpu/vk/md3/md3_motion.h"
#include "nx/gpu/vk/md3/md3_theme.h"

namespace md3 {
namespace {

NavAnchor g_nav_anchor{};
bool g_capture_nav_anchor = false;

// Tween keys of the widget motion. Each key is one item id with one salt, so
// each item and each motion of an item gets its own tween.
constexpr TweenId kStateLayerSalt = 0x85EBCA6Bu;
constexpr TweenId kSwitchSalt = 0xC2B2AE35u;
constexpr TweenId kRailIndicatorSalt = 0x27D4EB2Fu;
constexpr TweenId kDialogAlphaSalt = 0x51ED270Bu;

// The dialog keeps a small visible alpha at 0, so that BeginPopupModal still
// opens the window and the fade can close it from inside. A zero style alpha
// makes Begin skip the window (imgui.cpp:8382).
constexpr float kDialogMinAlpha = 1.0e-4f;
constexpr float kSegmentEdgeEpsilon = 1.0e-3f;

// The fade of each dialog: the popup key, the close flag and the id text that
// names the dialog. The list grows with the dictionary of the dialogs, because
// DialogBegin looks up the fade on every frame of every page, also while the
// dialog is closed.
struct DialogFade {
    ImGuiID id;
    bool closing;
    const char* name;
};
std::vector<DialogFade> g_dialog_fades;

// The key and state of the DialogBegin/DialogEnd pair in progress.
ImGuiID g_dialog_pair_id = 0;
float g_dialog_pair_alpha = 1.0f;
bool g_dialog_pair_closing = false;

// The line and error of the one number or text field that edits. ImGui has one
// active item at a time, so one state serves every field.
constexpr int kNumberFieldTextMax = 16;
FieldEdit g_field{};
ImGuiContext* g_field_context = nullptr;

// A new context makes the stored id, frame and line meaningless.
void SyncFieldContext() {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context == g_field_context) return;
    g_field = FieldEdit{};
    g_field_context = context;
}

bool AnyFieldEditing() {
    SyncFieldContext();
    return FieldEditEditing(g_field, ImGui::GetFrameCount());
}

DialogFade* FindDialogFade(ImGuiID id, const char* name = nullptr) {
    for (DialogFade& fade : g_dialog_fades) {
        if (fade.id != id) continue;
        if (name != nullptr) fade.name = name;
        return &fade;
    }
    g_dialog_fades.push_back(DialogFade{id, false, name});
    return &g_dialog_fades.back();
}

// ImGui 1.93 exposes the nav cursor state as ImGuiContext::NavCursorVisible
// (imgui_internal.h:2448). A mouse click clears it, so no focus ring follows.
bool NavCursorVisible() {
    ImGuiContext* context = ImGui::GetCurrentContext();
    return context != nullptr && context->NavCursorVisible;
}

void DrawTextCentered(const char* text, const ImRect& box, float size, ImU32 color,
                      float alpha_mul = 1.0f, ImFont* font = nullptr) {
    const ImVec2 text_size = TextSize(text, size, font);
    DrawTextAt(text, ImVec2(box.Min.x + (box.GetWidth() - text_size.x) * 0.5f,
                            box.Min.y + (box.GetHeight() - text_size.y) * 0.5f),
               size, color, alpha_mul, font);
}

// The page window: the outermost child window above the widget, so the page
// itself for a row of a card of the page.
ImGuiWindow* PageWindow() {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    while ((window->Flags & ImGuiWindowFlags_ChildWindow) != 0 && window->ParentWindow != nullptr &&
           (window->ParentWindow->Flags & ImGuiWindowFlags_ChildWindow) != 0) {
        window = window->ParentWindow;
    }
    return window;
}

ItemState RunItem(const ImRect& box, ImGuiID id) {
    ImGui::ItemSize(box.GetSize());
    ImGui::ItemAdd(box, id);
    if (g_capture_nav_anchor) {
        ImGuiContext* context = ImGui::GetCurrentContext();
        const bool disabled = context != nullptr && (context->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
        if (!disabled) {
            g_nav_anchor.id = id;
            g_nav_anchor.min = box.Min;
            g_nav_anchor.max = box.Max;
            g_nav_anchor.window = ImGui::GetCurrentWindow();
            g_capture_nav_anchor = false;
        }
    }
    ItemState state{};
    state.pressed = ImGui::ButtonBehavior(box, id, &state.hovered, &state.held);
    state.focused = ImGui::IsItemFocused();
    state.focus_visible = state.focused && NavCursorVisible();
    return state;
}

ImU32 LayerForState(TweenId id, ImU32 container, ImU32 on_color, const ItemState& state) {
    return StateLayer(container, on_color, TweenLayerAlpha(id, state));
}

void DrawTooltip(const char* label, const Theme& theme) {
    const float s = theme.scale;
    ImGui::PushStyleColor(ImGuiCol_PopupBg, FadeColor(ToImU32(theme.scheme.surface_container_highest)));
    ImGui::PushStyleColor(ImGuiCol_Text, FadeColor(ToImU32(theme.scheme.on_surface)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(kRailTooltipPaddingXPx * s, kRailTooltipPaddingYPx * s));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, theme.corner_small);
    ImGui::BeginTooltip();
    PushFontSize(kBodyMediumPx);
    ImGui::TextUnformatted(label);
    ImGui::PopFont();
    ImGui::EndTooltip();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

} // namespace

ImVec2 TextSize(const char* text, float size, ImFont* font) {
    if (font == nullptr) font = ImGui::GetFont();
    if (font == nullptr || text == nullptr) return ImVec2(0.0f, size);
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
}

void DrawTextAt(const char* text, ImVec2 pos, float size, ImU32 color, float alpha_mul, ImFont* font) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (font == nullptr) font = ImGui::GetFont();
    if (draw == nullptr || font == nullptr || text == nullptr) return;
    draw->AddText(font, size, pos, FadeColor(color, alpha_mul), text);
}

void DrawIcon(uint32_t codepoint, const ImRect& box, float size, ImU32 color, float alpha_mul) {
    char utf8[5];
    imgui_text_utf8_encode(codepoint, utf8);
    DrawTextCentered(utf8, box, size, color, alpha_mul);
}

void DrawFocusRing(const ImRect& box, float rounding, const Theme& theme, bool focus_visible) {
    if (!focus_visible) return;
    ImGui::GetWindowDrawList()->AddRect(box.Min, box.Max, FadeColor(ToImU32(theme.scheme.secondary)),
                                        rounding, kFocusRingPx * theme.scale, 0);
}

float TweenLayerAlpha(TweenId id, const ItemState& state) {
    const float target = state.held            ? kStatePress
                         : state.focus_visible ? kStateFocus
                         : state.hovered       ? kStateHover
                                               : 0.0f;
    return Tween(id ^ kStateLayerSalt, target, kDurationShortMs, kCurveStandard);
}

ImRect PageVisibleRect() { return PageWindow()->InnerRect; }

bool Button(const char* id, const char* label, ButtonKind kind) {
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float height = kButtonHeightPx * s;
    const ImVec2 text_size = TextSize(label, theme.label_large, theme.medium_font);
    const float width = std::max(kButtonMinWidthPx * s, text_size.x + 2.0f * kButtonPaddingPx * s);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect box(origin, ImVec2(origin.x + width, origin.y + height));
    const ImGuiID item_id = ImGui::GetID(id);
    const ItemState state = RunItem(box, item_id);
    const float rounding = height * 0.5f;

    const ImU32 primary = ToImU32(theme.scheme.primary);
    const ImU32 on_primary = ToImU32(theme.scheme.on_primary);
    const ImU32 secondary_container = ToImU32(theme.scheme.secondary_container);
    const ImU32 on_secondary_container = ToImU32(theme.scheme.on_secondary_container);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    ImU32 text_color = primary;
    if (kind == ButtonKind::Filled) {
        draw->AddRectFilled(box.Min, box.Max,
                            FadeColor(LayerForState(item_id, primary, on_primary, state)), rounding);
        text_color = on_primary;
    } else if (kind == ButtonKind::Tonal) {
        draw->AddRectFilled(
            box.Min, box.Max,
            FadeColor(LayerForState(item_id, secondary_container, on_secondary_container, state)),
            rounding);
        text_color = on_secondary_container;
    } else {
        const bool error_kind = kind == ButtonKind::ErrorOutlined;
        const ImU32 accent = error_kind ? ToImU32(theme.scheme.error) : primary;
        const float alpha = TweenLayerAlpha(item_id, state);
        if (alpha > 0.0f) {
            draw->AddRectFilled(box.Min, box.Max, FadeColor(StateLayerOver(accent, alpha)),
                                rounding);
        }
        if (kind == ButtonKind::Outlined || error_kind) {
            draw->AddRect(box.Min, box.Max,
                          FadeColor(error_kind ? ToImU32(theme.scheme.error)
                                               : ToImU32(theme.scheme.outline)),
                          rounding, 1.0f * s);
        }
        text_color = accent;
    }

    DrawTextCentered(label, box, theme.label_large, text_color, 1.0f, theme.medium_font);
    DrawFocusRing(box, rounding, theme, state.focus_visible);
    return state.pressed;
}

bool IconButton(const char* id, uint32_t icon_code) {
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float size = kButtonHeightPx * s;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect box(origin, ImVec2(origin.x + size, origin.y + size));
    const ImGuiID item_id = ImGui::GetID(id);
    const ItemState state = RunItem(box, item_id);
    const float rounding = size * 0.5f;

    const float alpha = TweenLayerAlpha(item_id, state);
    if (alpha > 0.0f) {
        ImGui::GetWindowDrawList()->AddRectFilled(
            box.Min, box.Max,
            FadeColor(StateLayerOver(ToImU32(theme.scheme.on_surface), alpha)), rounding);
    }
    DrawIcon(icon_code, box, kIconSizePx * s, ToImU32(theme.scheme.on_surface_variant));
    DrawFocusRing(box, rounding, theme, state.focus_visible);
    return state.pressed;
}

bool KeyButton(const char* id, const char* label, float width, ButtonKind kind) {
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float height = kButtonHeightPx * s;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect box(origin, ImVec2(origin.x + width, origin.y + height));
    const ImGuiID item_id = ImGui::GetID(id);
    const ItemState state = RunItem(box, item_id);
    const float rounding = theme.corner_small;

    const ImU32 primary = ToImU32(theme.scheme.primary);
    const ImU32 on_primary = ToImU32(theme.scheme.on_primary);
    const ImU32 secondary_container = ToImU32(theme.scheme.secondary_container);
    const ImU32 on_secondary_container = ToImU32(theme.scheme.on_secondary_container);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    ImU32 text_color = on_secondary_container;
    if (kind == ButtonKind::Filled) {
        draw->AddRectFilled(box.Min, box.Max,
                            FadeColor(LayerForState(item_id, primary, on_primary, state)), rounding);
        text_color = on_primary;
    } else if (kind == ButtonKind::Tonal) {
        draw->AddRectFilled(box.Min, box.Max,
                            FadeColor(LayerForState(item_id, secondary_container,
                                                    on_secondary_container, state)),
                            rounding);
        text_color = on_secondary_container;
    } else {
        const bool error_kind = kind == ButtonKind::ErrorOutlined;
        const ImU32 accent = error_kind ? ToImU32(theme.scheme.error) : primary;
        const float alpha = TweenLayerAlpha(item_id, state);
        if (alpha > 0.0f) {
            draw->AddRectFilled(box.Min, box.Max, FadeColor(StateLayerOver(accent, alpha)),
                                rounding);
        }
        if (kind == ButtonKind::Outlined || error_kind) {
            draw->AddRect(box.Min, box.Max,
                          FadeColor(error_kind ? ToImU32(theme.scheme.error)
                                               : ToImU32(theme.scheme.outline)),
                          rounding, 1.0f * s);
        }
        text_color = accent;
    }
    DrawTextCentered(label, box, theme.label_large, text_color, 1.0f, theme.medium_font);
    DrawFocusRing(box, rounding, theme, state.focus_visible);
    return state.pressed;
}

bool KeyIconButton(const char* id, uint32_t icon_code, float width, ButtonKind kind) {
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float height = kButtonHeightPx * s;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect box(origin, ImVec2(origin.x + width, origin.y + height));
    const ImGuiID item_id = ImGui::GetID(id);
    const ItemState state = RunItem(box, item_id);
    const float rounding = theme.corner_small;

    const ImU32 primary = ToImU32(theme.scheme.primary);
    const ImU32 on_primary = ToImU32(theme.scheme.on_primary);
    const ImU32 secondary_container = ToImU32(theme.scheme.secondary_container);
    const ImU32 on_secondary_container = ToImU32(theme.scheme.on_secondary_container);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    ImU32 icon_color = on_secondary_container;
    if (kind == ButtonKind::Filled) {
        draw->AddRectFilled(box.Min, box.Max,
                            FadeColor(LayerForState(item_id, primary, on_primary, state)), rounding);
        icon_color = on_primary;
    } else if (kind == ButtonKind::Tonal) {
        draw->AddRectFilled(box.Min, box.Max,
                            FadeColor(LayerForState(item_id, secondary_container,
                                                    on_secondary_container, state)),
                            rounding);
        icon_color = on_secondary_container;
    } else {
        const bool error_kind = kind == ButtonKind::ErrorOutlined;
        const ImU32 accent = error_kind ? ToImU32(theme.scheme.error) : primary;
        const float alpha = TweenLayerAlpha(item_id, state);
        if (alpha > 0.0f) {
            draw->AddRectFilled(box.Min, box.Max, FadeColor(StateLayerOver(accent, alpha)),
                                rounding);
        }
        if (kind == ButtonKind::Outlined || error_kind) {
            draw->AddRect(box.Min, box.Max,
                          FadeColor(error_kind ? ToImU32(theme.scheme.error)
                                               : ToImU32(theme.scheme.outline)),
                          rounding, 1.0f * s);
        }
        icon_color = accent;
    }
    DrawIcon(icon_code, box, kIconSizePx * s, icon_color);
    DrawFocusRing(box, rounding, theme, state.focus_visible);
    return state.pressed;
}

void DrawSwitch(const ImRect& box, bool value, bool enabled, ImGuiID tween_id, const ItemState& state) {
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float height = box.GetHeight();
    const float base_height = kSwitchHeightPx * s;
    const float ratio = base_height > 0.0f ? height / base_height : 1.0f;
    const float handle_on = kSwitchHandlePx * s * ratio;
    const float handle_off = kSwitchHandleUnselectedPx * s * ratio;
    const float margin = kSwitchHandleMarginPx * s * ratio;
    const float alpha = enabled ? 1.0f : kDisabledAlpha;

    const float on_t = Tween(tween_id ^ kSwitchSalt, value ? 1.0f : 0.0f, kDurationShortLongMs,
                             kCurveStandard);
    const ImU32 outline = ToImU32(theme.scheme.outline);
    const ImU32 on_primary = ToImU32(theme.scheme.on_primary);
    ImU32 track = StateLayer(ToImU32(theme.scheme.surface_container_highest),
                             ToImU32(theme.scheme.primary), on_t);
    track = LayerForState(tween_id, track, value ? on_primary : ToImU32(theme.scheme.on_surface),
                          state);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float rounding = height * 0.5f;
    draw->AddRectFilled(box.Min, box.Max, FadeColor(track, alpha), rounding);
    if (on_t < 1.0f) {
        draw->AddRect(box.Min, box.Max, FadeColor(StateLayerOver(outline, 1.0f - on_t), alpha), rounding,
                      2.0f * s);
    }

    const float handle_diameter = handle_off + (handle_on - handle_off) * on_t;
    const float handle_radius = handle_diameter * 0.5f;
    const float off_center = box.Min.x + margin + handle_off * 0.5f;
    const float on_center = box.Max.x - margin - handle_on * 0.5f;
    const float handle_x = off_center + (on_center - off_center) * on_t;
    draw->AddCircleFilled(ImVec2(handle_x, box.Min.y + height * 0.5f), handle_radius,
                          FadeColor(StateLayer(outline, on_primary, on_t), alpha), 0);
    DrawFocusRing(box, rounding, theme, state.focus_visible);
}

bool NavItem(const char* id, uint32_t icon_code, const char* label, bool selected, bool collapsed) {
    if (id == nullptr || label == nullptr) return false;
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = kRailItemHeightPx * s;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect box(origin, ImVec2(origin.x + width, origin.y + height));
    const ImGuiID item_id = ImGui::GetID(id);
    const ItemState state = RunItem(box, item_id);

    const float select_t = Tween(item_id ^ kRailIndicatorSalt, selected ? 1.0f : 0.0f,
                                 kDurationShortLongMs, kCurveStandard);
    const ImU32 secondary_container = ToImU32(theme.scheme.secondary_container);
    const ImU32 on_secondary_container = ToImU32(theme.scheme.on_secondary_container);
    const ImU32 on_surface_variant = ToImU32(theme.scheme.on_surface_variant);
    const float rounding = kRailItemCornerPx * s;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (select_t > 0.0f) {
        draw->AddRectFilled(box.Min, box.Max, FadeColor(secondary_container, select_t), rounding);
    }
    const float layer_alpha = TweenLayerAlpha(item_id, state);
    if (layer_alpha > 0.0f) {
        const ImU32 layer_color = selected ? on_secondary_container : ToImU32(theme.scheme.on_surface);
        draw->AddRectFilled(box.Min, box.Max, FadeColor(StateLayerOver(layer_color, layer_alpha)), rounding);
    }

    const ImU32 content_color = selected ? on_secondary_container : on_surface_variant;
    const float icon_size = kRailIconSizePx * s;
    if (collapsed) {
        const ImRect icon_box(
            ImVec2(box.Min.x + (width - icon_size) * 0.5f, box.Min.y + (height - icon_size) * 0.5f),
            ImVec2(box.Min.x + (width + icon_size) * 0.5f, box.Min.y + (height + icon_size) * 0.5f));
        DrawIcon(icon_code, icon_box, icon_size, content_color);
    } else {
        const float icon_x = box.Min.x + kRailItemPaddingPx * s;
        const ImRect icon_box(ImVec2(icon_x, box.Min.y + (height - icon_size) * 0.5f),
                              ImVec2(icon_x + icon_size, box.Min.y + (height + icon_size) * 0.5f));
        DrawIcon(icon_code, icon_box, icon_size, content_color);
        const float label_x = icon_box.Max.x + kRailIconGapPx * s;
        const ImVec2 label_size = TextSize(label, theme.label_large, theme.medium_font);
        const ImVec2 label_pos(label_x, box.Min.y + (height - label_size.y) * 0.5f);
        draw->PushClipRect(box.Min, box.Max, true);
        DrawTextAt(label, label_pos, theme.label_large, content_color, 1.0f, theme.medium_font);
        draw->PopClipRect();
    }
    DrawFocusRing(box, rounding, theme, state.focus_visible);
    if (collapsed && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) DrawTooltip(label, theme);
    return state.pressed;
}

void SectionLabel(const char* text) {
    if (text == nullptr) return;
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float total_height =
        (kSectionLabelGapAbovePx + kSectionLabelLineHeightPx + kSectionLabelGapBelowPx) * s;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImFont* font = theme.medium_font;
    if (draw != nullptr && font != nullptr) {
        const ImVec2 text_size = font->CalcTextSizeA(theme.label_medium, FLT_MAX, 0.0f, text);
        const float line_height = kSectionLabelLineHeightPx * s;
        const ImVec2 pos(origin.x + kSectionLabelInsetPx * s,
                         origin.y + kSectionLabelGapAbovePx * s +
                             (line_height - text_size.y) * 0.5f);
        draw->AddText(font, theme.label_medium, pos,
                      FadeColor(ToImU32(theme.scheme.on_surface_variant)), text);
    }
    ImGui::Dummy(ImVec2(0.0f, total_height));
}

void CardBegin(const char* id) {
    const Theme& theme = CurrentTheme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ToImU32(theme.scheme.surface_container_low));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, theme.corner_medium);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(kCardPaddingPx * theme.scale, kCardPaddingPx * theme.scale));
    // A borderless child gets zero padding unless this flag is set
    // (imgui.cpp:7860 in 1.93.0).
    ImGui::BeginChild(id, ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened |
                          ImGuiChildFlags_AlwaysUseWindowPadding);
}

void CardEnd() {
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void BodyText(const char* text) {
    const Theme& theme = CurrentTheme();
    PushFontSize(kBodyMediumPx);
    ImGui::PushStyleColor(ImGuiCol_Text, ToImU32(theme.scheme.on_surface_variant));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

bool ComboItems(int* index, const char* const* items, int count, const int* disabled, int disabled_count,
                bool* closing, float menu_alpha) {
    if (index == nullptr || items == nullptr || count <= 0) return false;
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float item_height = kMenuItemHeightPx * s;
    const float item_width = ImGui::GetContentRegionAvail().x;
    const ImU32 on_surface = ToImU32(theme.scheme.on_surface);
    const ImU32 selected_bg = ToImU32(theme.scheme.secondary_container);
    const ImU32 selected_text = ToImU32(theme.scheme.on_secondary_container);
    const int current = (*index >= 0 && *index < count) ? *index : 0;
    bool picked = false;
    for (int i = 0; i < count; ++i) {
        ImGui::PushID(i);
        const ImVec2 item_origin = ImGui::GetCursorScreenPos();
        const ImRect item_box(item_origin,
                              ImVec2(item_origin.x + item_width, item_origin.y + item_height));
        const ImGuiID item_id = ImGui::GetID("##item");
        const bool item_disabled = ComboItemDisabled(i, disabled, disabled_count);
        if (item_disabled) ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
        ItemState item_state = RunItem(item_box, item_id);
        if (item_disabled) ImGui::PopItemFlag();
        const bool item_closing = closing != nullptr && *closing;
        if (item_closing) item_state = ItemState{};
        const bool selected = i == current;
        const float layer = item_disabled ? 0.0f : TweenLayerAlpha(item_id, item_state);
        ImDrawList* menu_draw = ImGui::GetWindowDrawList();
        if (selected) {
            menu_draw->AddRectFilled(item_box.Min, item_box.Max,
                                     FadeColor(layer > 0.0f ? StateLayer(selected_bg, on_surface, layer)
                                                            : selected_bg,
                                               menu_alpha));
        } else if (layer > 0.0f) {
            menu_draw->AddRectFilled(item_box.Min, item_box.Max,
                                     FadeColor(StateLayerOver(on_surface, layer), menu_alpha));
        }
        const ImVec2 item_text_size = TextSize(items[i], theme.body_large);
        const float text_alpha = menu_alpha * (item_disabled ? kDisabledAlpha : 1.0f);
        DrawTextAt(items[i],
                   ImVec2(item_box.Min.x + kMenuItemPaddingPx * s,
                          item_box.Min.y + (item_height - item_text_size.y) * 0.5f),
                   theme.body_large,
                   item_disabled ? on_surface : (selected ? selected_text : on_surface), text_alpha);
        if (item_state.pressed && !item_disabled) {
            if (i != *index) *index = i;
            picked = true;
            if (closing != nullptr) *closing = true;
        }
        if (selected && !(closing != nullptr && *closing)) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    return picked;
}

bool NumberField(const char* id, int* value, int lo, int hi, int step) {
    if (id == nullptr || value == nullptr || lo > hi) return false;
    SyncFieldContext();
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const ImGuiID item_id = ImGui::GetID(id);
    const int frame = ImGui::GetFrameCount();
    const bool owner = FieldEditBegin(g_field, item_id, frame);
    const bool editing = owner && g_field.editing;

    const float width = ImGui::GetContentRegionAvail().x;
    const float height = kDropdownHeightPx * s;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect box(origin, ImVec2(origin.x + width, origin.y + height));
    const ItemState item = RunItem(box, item_id);
    const int increment = step > 0 ? step : 1;
    bool changed = false;

    // A field that a take-over replaced before it could commit still writes its
    // line when it lost the focus, so a click from one field to another keeps it.
    if (!owner && !item.pressed && !item.focused) {
        char leaving[kTextFieldMax];
        if (FieldEditTakeLeaving(g_field, item_id, frame, leaving, sizeof leaving)) {
            int parsed = 0;
            // A refused leaving value is dropped: the field keeps its value, no error.
            if (ParseNumber(leaving, lo, hi, &parsed)) {
                *value = parsed;
                changed = true;
            }
        }
    }

    if (editing) {
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
        const bool commit = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                            ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
        int parsed = 0;
        const NumberFieldDecision decision =
            NumberFieldDecide(cancel, commit, !item.focused, g_field.text, lo, hi, &parsed);
        ImGuiIO& io = ImGui::GetIO();
        if (decision == NumberFieldDecision::kCancel) {
            FieldEditEnd(g_field, false);
        } else if (decision == NumberFieldDecision::kCommit) {
            *value = parsed;
            changed = true;
            FieldEditEnd(g_field, false);
        } else if (decision == NumberFieldDecision::kError) {
            // The field keeps the old value and shows the error colour.
            FieldEditEnd(g_field, true);
        } else {
            const size_t max_length = static_cast<size_t>(kNumberFieldTextMax - 1);
            const int typed_count = io.InputQueueCharacters.Size;
            for (int i = 0; i < typed_count; ++i) {
                const unsigned int typed = static_cast<unsigned int>(io.InputQueueCharacters[i]);
                NumberFieldInput(g_field.text, sizeof g_field.text, typed, false, lo, max_length);
            }
            const bool backspace = ImGui::IsKeyPressed(ImGuiKey_Backspace, true);
            NumberFieldInput(g_field.text, sizeof g_field.text, 0, backspace, lo, max_length);
            io.InputQueueCharacters.resize(0);
        }
    } else if (item.pressed) {
        char line[kNumberFieldTextMax];
        std::snprintf(line, sizeof line, "%d", *value);
        FieldEditStart(g_field, item_id, frame, line);
        // A mouse click must keep the focus too, so the commit on the loss of the focus can see it.
        ImGui::SetFocusID(item_id, ImGui::GetCurrentWindow());
        ImGui::NavMoveRequestCancel();
    } else {
        const bool nav_right = item.focus_visible && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) ||
                                                      ImGui::IsKeyPressed(ImGuiKey_RightArrow, true));
        const bool nav_left = item.focus_visible && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) ||
                                                     ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true));
        if (nav_right || nav_left) {
            const long long next = static_cast<long long>(*value) + (nav_right ? increment : -increment);
            const int clamped = next < lo ? lo : next > hi ? hi : static_cast<int>(next);
            if (clamped != *value) {
                *value = clamped;
                changed = true;
            }
            ImGui::NavMoveRequestCancel();
        }
    }

    const bool shows_error = FieldEditOwnedBy(g_field, item_id) && g_field.error;
    const ImU32 accent = ToImU32(shows_error ? theme.scheme.error : theme.scheme.outline);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(box.Min, box.Max, FadeColor(ToImU32(theme.scheme.surface_container_highest)),
                        kDropdownCornerPx * s);
    const float layer = TweenLayerAlpha(item_id, item);
    if (layer > 0.0f)
        draw->AddRectFilled(box.Min, box.Max,
                            FadeColor(StateLayerOver(ToImU32(theme.scheme.on_surface), layer)), kDropdownCornerPx * s);
    draw->AddRect(box.Min, box.Max, FadeColor(accent), kDropdownCornerPx * s, 0, kTextFieldOutlinePx * s);

    const bool shows_edit = FieldEditOwnedBy(g_field, item_id) && g_field.editing;
    char value_text[kNumberFieldTextMax];
    const char* text = g_field.text;
    if (!shows_edit) {
        std::snprintf(value_text, sizeof value_text, "%d", *value);
        text = value_text;
    }
    const ImVec2 text_size = TextSize(text, theme.body_large);
    const ImVec2 text_pos(box.Min.x + kDropdownPaddingPx * s, box.Min.y + (height - text_size.y) * 0.5f);
    DrawTextAt(text, text_pos, theme.body_large,
               ToImU32(shows_error ? theme.scheme.error : theme.scheme.on_surface));
    if (shows_edit) {
        const float caret_x = text_pos.x + text_size.x + kTextFieldCaretPx * s;
        draw->AddLine(ImVec2(caret_x, box.Min.y + kDropdownPaddingPx * s),
                      ImVec2(caret_x, box.Max.y - kDropdownPaddingPx * s), FadeColor(ToImU32(theme.scheme.primary)),
                      kTextFieldCaretPx * s);
        // imgui_events publishes WantTextInput and imgui_sdl starts SDL text input only when it is set;
        // without it no typed character reaches InputQueueCharacters.
        ImGuiContext* context = ImGui::GetCurrentContext();
        context->PlatformImeData.WantTextInput = true;
        context->PlatformImeData.WantVisible = true;
        context->PlatformImeData.InputPos = ImVec2(caret_x, text_pos.y);
        context->PlatformImeData.InputLineHeight = text_size.y;
        context->PlatformImeData.ViewportId = ImGui::GetMainViewport()->ID;
    }
    DrawFocusRing(box, kDropdownCornerPx * s, theme, item.focus_visible);
    return changed;
}

void FrameTimeGraph(const char* id, const float* ms, int count, float target_ms, ImVec2 size, float scale) {
    if (id == nullptr || ms == nullptr || size.x <= 0.0f || size.y <= 0.0f) return;
    const Theme& theme = CurrentTheme();
    const float s = scale > 0.0f ? scale : theme.scale;
    const float text_scale = theme.scale > 0.0f ? s / theme.scale : 1.0f;
    const float body_px = theme.body_medium * text_scale;
    ImGui::PushID(id);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    // Always submit the box, even with no samples: a caller that moved the cursor here
    // (SetCursorScreenPos in the perf overlay) needs an item, or ImGui 1.93 asserts at
    // the window's end (ErrorCheckUsingSetCursorPosToExtendParentBoundaries).
    ImGui::Dummy(size);
    ImGui::PopID();
    if (count <= 0) return;

    if (count > kFrameGraphSamples) count = kFrameGraphSamples;
    float max_ms = target_ms > 0.0f ? 2.0f * target_ms : 1.0f;
    for (int i = 0; i < count; ++i) {
        if (ms[i] > max_ms) max_ms = ms[i];
    }
    if (max_ms <= 0.0f) max_ms = 1.0f;
    const float x_step = count > 1 ? size.x / static_cast<float>(count - 1) : 0.0f;
    const auto y_for = [&](float value) {
        const float clamped = std::clamp(value, 0.0f, max_ms);
        return origin.y + size.y - clamped / max_ms * size.y;
    };

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 primary = ToImU32(theme.scheme.primary);
    const ImU32 error = ToImU32(theme.scheme.error);
    for (int i = 1; i < count; ++i) {
        const float x0 = count > 1 ? origin.x + x_step * static_cast<float>(i - 1) : origin.x;
        const float x1 = origin.x + x_step * static_cast<float>(i);
        const bool hot = IsFrameTimeSpike(ms[i - 1], target_ms, kFrameGraphSpikeFactor) ||
                         IsFrameTimeSpike(ms[i], target_ms, kFrameGraphSpikeFactor);
        const ImVec2 points[2] = {ImVec2(x0, y_for(ms[i - 1])), ImVec2(x1, y_for(ms[i]))};
        draw->AddPolyline(points, 2, FadeColor(hot ? error : primary), 0, kFrameGraphLinePx * s);
    }

    if (target_ms > 0.0f) {
        const float target_y = y_for(target_ms);
        const ImU32 outline = ToImU32(theme.scheme.outline);
        const float dash = kFrameGraphDashPx * s;
        const float step = dash + kFrameGraphDashGapPx * s;
        for (float x = origin.x; x < origin.x + size.x; x += step) {
            const float end = ImMin(x + dash, origin.x + size.x);
            draw->AddLine(ImVec2(x, target_y), ImVec2(end, target_y), FadeColor(outline), 1.0f * s);
        }
        char label[32];
        std::snprintf(label, sizeof(label), "%.1f ms", target_ms);
        const float label_width = TextSize(label, body_px).x;
        DrawTextAt(label,
                   ImVec2(origin.x + size.x - label_width,
                          target_y - body_px - kFrameGraphLabelGapPx * s),
                   body_px, ToImU32(theme.scheme.on_surface_variant));
    }
}

bool ExternalTextField(const char* id, char* value, const TextFieldOptions& options) {
    if (id == nullptr || value == nullptr) return false;
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = kTextFieldDialogHeightPx * s;
    const float pad = kTextFieldDialogPaddingPx * s;
    ImGui::PushID(id);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, height));
    const ImVec2 after = ImGui::GetCursorScreenPos();

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImRect box(origin, ImVec2(origin.x + width, origin.y + height));
    draw->AddRectFilled(box.Min, box.Max,
                        FadeColor(ToImU32(theme.scheme.surface_container_highest)),
                        theme.corner_small);
    draw->AddRect(box.Min, box.Max, FadeColor(ToImU32(theme.scheme.outline)), theme.corner_small, 0,
                  kTextFieldOutlinePx * s);

    const int length = static_cast<int>(std::strlen(value));
    int cursor = options.cursor != nullptr ? *options.cursor : length;
    if (cursor < 0) cursor = 0;
    if (cursor > length) cursor = length;
    while (cursor > 0 && (static_cast<unsigned char>(value[cursor]) & 0xC0u) == 0x80u) --cursor;
    if (options.cursor != nullptr) *options.cursor = cursor;

    const bool password = options.password;
    const float icon_size = password ? kButtonHeightPx * s : 0.0f;
    const float icon_gap = password ? pad * 0.5f : 0.0f;
    const float clip_right = box.Max.x - icon_size - icon_gap - pad * 0.5f;

    char masked[kTextFieldExternalMax * 3 + 1];
    const char* shown = value;
    if (password && (options.password_shown == nullptr || !*options.password_shown)) {
        imgui_text_mask(value, masked, sizeof masked);
        shown = masked;
    }

    ImFont* font = ImGui::GetFont();
    if (font == nullptr) {
        ImGui::PopID();
        return false;
    }
    const float px = theme.body_large;
    const ImVec2 text_size = font->CalcTextSizeA(px, FLT_MAX, 0.0f, shown);
    const float text_y = box.Min.y + (height - text_size.y) * 0.5f;
    const float text_x = box.Min.x + pad;

    draw->PushClipRect(box.Min, ImVec2(clip_right, box.Max.y), true);
    if (shown[0] == '\0') {
        if (options.guide != nullptr)
            draw->AddText(font, px, ImVec2(text_x, text_y),
                          FadeColor(ToImU32(theme.scheme.on_surface_variant)), options.guide);
    } else {
        draw->AddText(font, px, ImVec2(text_x, text_y),
                      FadeColor(ToImU32(theme.scheme.on_surface)), shown);
    }

    float cursor_x = text_x;
    if (password && (options.password_shown == nullptr || !*options.password_shown)) {
        int before = 0;
        for (int i = 0; i < cursor;) {
            i += imgui_text_utf8_len(static_cast<unsigned char>(value[i]));
            ++before;
        }
        char prefix[kTextFieldExternalMax * 3 + 1];
        int p = 0;
        for (int i = 0; i < before && p + 3 < static_cast<int>(sizeof prefix); ++i) {
            prefix[p++] = static_cast<char>(0xE2);
            prefix[p++] = static_cast<char>(0x80);
            prefix[p++] = static_cast<char>(0xA2);
        }
        prefix[p] = '\0';
        cursor_x += font->CalcTextSizeA(px, FLT_MAX, 0.0f, prefix).x;
    } else {
        cursor_x += font->CalcTextSizeA(px, FLT_MAX, 0.0f, value, value + cursor).x;
    }
    const bool cursor_on = (static_cast<int>(ImGui::GetTime() * 2.0) % 2) == 0;
    if (cursor_on) {
        draw->AddRectFilled(ImVec2(cursor_x, text_y),
                            ImVec2(cursor_x + 2.0f * s, text_y + text_size.y),
                            FadeColor(ToImU32(theme.scheme.primary)));
    }
    draw->PopClipRect();

    ImGuiContext* context = ImGui::GetCurrentContext();
    context->PlatformImeData.WantTextInput = true;
    context->PlatformImeData.WantVisible = true;
    context->PlatformImeData.InputPos = ImVec2(cursor_x, text_y);
    context->PlatformImeData.InputLineHeight = text_size.y;
    context->PlatformImeData.ViewportId = ImGui::GetMainViewport()->ID;

    if (password && options.password_shown != nullptr) {
        ImGui::SetCursorScreenPos(
            ImVec2(box.Max.x - icon_gap - icon_size, box.Min.y + (height - icon_size) * 0.5f));
        const uint32_t icon_code =
            *options.password_shown ? icon::kVisibilityOff : icon::kVisibility;
        if (IconButton("##software_keyboard_visibility", icon_code))
            *options.password_shown = !*options.password_shown;
        ImGui::SetCursorScreenPos(after);
    }
    ImGui::PopID();
    return false;
}

bool TextField(const char* id, char* value, size_t size, const TextFieldOptions* options) {
    if (id == nullptr || value == nullptr) return false;
    if (options != nullptr) {
        if (size < 2 || size > kTextFieldExternalMax) return false;
        return ExternalTextField(id, value, *options);
    }
    if (size < 2 || size > kTextFieldMax) return false;
    SyncFieldContext();
    const Theme& theme = CurrentTheme();
    const float s = theme.scale;
    const ImGuiID item_id = ImGui::GetID(id);
    const int frame = ImGui::GetFrameCount();
    const bool owner = FieldEditBegin(g_field, item_id, frame);
    const bool was_editing = owner && g_field.editing;

    const size_t capacity = size < sizeof g_field.text ? size : sizeof g_field.text;
    // Only the owner edits, so it uses the shared line. Another field draws its
    // value from a local line and takes the state when it becomes active.
    char local[kTextFieldMax];
    char* line = g_field.text;
    if (!owner) {
        std::snprintf(local, capacity, "%s", value);
        line = local;
    } else if (!was_editing) {
        std::snprintf(g_field.text, capacity, "%s", value);
    }

    const float width = ImGui::GetContentRegionAvail().x;
    const float height = kDropdownHeightPx * s;
    PushFontSize(kBodyLargePx);
    const float line_height = ImGui::GetTextLineHeight();
    const float pad_y = (height - line_height) * 0.5f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(kDropdownPaddingPx * s, pad_y > 0.0f ? pad_y : 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, kDropdownCornerPx * s);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, kTextFieldOutlinePx * s);
    ImGui::PushStyleColor(ImGuiCol_Border, ToImU32(theme.scheme.outline));
    ImGui::SetNextItemWidth(width);
    const bool entered = ImGui::InputText(id, line, capacity, ImGuiInputTextFlags_EnterReturnsTrue);
    const bool active = ImGui::IsItemActive();
    const bool deactivated = ImGui::IsItemDeactivated();
    const bool focused = ImGui::IsItemFocused();
    const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    if (!owner && active) {
        FieldEditStart(g_field, item_id, frame, line);
    } else if (owner) {
        g_field.editing = active;
    }

    DrawFocusRing(box, kDropdownCornerPx * s, theme, focused && NavCursorVisible());

    // A field that a take-over replaced before it could commit still writes its
    // line when it lost the focus, so a click from one field to another keeps it.
    if (!owner && (!active || !focused)) {
        char leaving[kTextFieldMax];
        if (FieldEditTakeLeaving(g_field, item_id, frame, leaving, sizeof leaving)) {
            if (std::strcmp(value, leaving) == 0) return false;
            std::snprintf(value, size, "%s", leaving);
            return true;
        }
    }

    const bool cancel = was_editing && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                                        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
    if (!was_editing || !FieldEditOwnedBy(g_field, item_id) || cancel || !(entered || deactivated)) return false;
    if (std::strcmp(value, g_field.text) == 0) return false;
    std::snprintf(value, size, "%s", g_field.text);
    return true;
}

void ProgressBar(float fraction, float seconds, float width) {
    const Theme& theme = CurrentTheme();
    const float height = kProgressBarHeightPx * theme.scale;
    const float radius = height * 0.5f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (width <= 0.0f || height <= 0.0f || draw == nullptr) return;
    ImGui::ItemSize(ImVec2(width, height));
    draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height),
                        FadeColor(ToImU32(theme.scheme.outline_variant)), radius);
    float start = 0.0f;
    float end = ProgressFraction(fraction);
    if (fraction < 0.0f) {
        const ProgressSpan span = IndeterminateSpan(seconds);
        start = span.start;
        end = span.end;
    }
    if (end <= start) return;
    draw->AddRectFilled(ImVec2(origin.x + width * start, origin.y),
                        ImVec2(origin.x + width * end, origin.y + height),
                        FadeColor(ToImU32(theme.scheme.primary)), radius);
}

void RingGauge(float fraction, RingGaugeSize size, ImU32 color, const char* percent_text, float scale) {
    const Theme& theme = CurrentTheme();
    const float s = scale > 0.0f ? scale : theme.scale;
    const float text_scale = theme.scale > 0.0f ? s / theme.scale : 1.0f;
    const float diameter_px = size == RingGaugeSize::kCompact ? kRingGaugeCompactDiameterPx
                                                              : kRingGaugeDiameterPx;
    const float diameter = diameter_px * s;
    if (!(diameter > 0.0f) || !std::isfinite(diameter)) return;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw == nullptr) return;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 center(origin.x + diameter * 0.5f, origin.y + diameter * 0.5f);
    ImGui::Dummy(ImVec2(diameter, diameter));
    const RingGaugeArc arc = RingGaugeArcFor(fraction, center.x, center.y, diameter);
    const float stroke = kRingGaugeStrokePx * (diameter / kRingGaugeDiameterPx);
    draw->AddCircle(center, arc.radius, FadeColor(ToImU32(theme.scheme.outline_variant)), 0, stroke, ImDrawFlags_StrokeCenter);
    if (arc.sweep_radians > 0.0f && stroke > 0.0f) {
        draw->PathClear();
        draw->PathArcTo(center, arc.radius, kRingGaugeStartRadians,
                        kRingGaugeStartRadians + arc.sweep_radians);
        draw->PathStroke(FadeColor(color), stroke);
        const float cap = stroke * 0.5f;
        draw->AddCircleFilled(ImVec2(arc.start_x, arc.start_y), cap, FadeColor(color));
        draw->AddCircleFilled(ImVec2(arc.end_x, arc.end_y), cap, FadeColor(color));
    }
    if (percent_text != nullptr) {
        const float text_size = theme.label_medium * text_scale;
        const ImVec2 text_extent = TextSize(percent_text, text_size, theme.medium_font);
        const CenteredTextPos pos =
            CenteredTextPosIn(origin.x, origin.y, diameter, diameter, text_extent.x, text_extent.y);
        DrawTextAt(percent_text, ImVec2(pos.x, pos.y), text_size,
                   ToImU32(theme.scheme.on_surface), 1.0f, theme.medium_font);
    }
}

void SegmentedBar(const float* fractions, const ImU32* colors, int count, float width,
                  float budget_tick, float scale) {
    const Theme& theme = CurrentTheme();
    const float s = scale > 0.0f ? scale : theme.scale;
    const float height = kSegmentedBarHeightPx * s;
    if (!(width > 0.0f) || !std::isfinite(width) || !(height > 0.0f) || !std::isfinite(height)) {
        return;
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw == nullptr) return;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, height));
    const float radius = std::min(kSegmentedBarCornerPx * s, height * 0.5f);
    draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height),
                        FadeColor(ToImU32(theme.scheme.surface_container_high)), radius);
    if (fractions != nullptr && colors != nullptr && count > 0) {
        const int n = count < kSegmentedBarMaxSegments ? count : kSegmentedBarMaxSegments;
        float widths[kSegmentedBarMaxSegments] = {};
        SegmentedBarWidths(fractions, n, width, widths, n);
        float filled = 0.0f;
        for (int i = 0; i < n; ++i) filled += widths[i];
        const bool full = filled >= width - kSegmentEdgeEpsilon;
        float x = origin.x;
        for (int i = 0; i < n; ++i) {
            const float segment = widths[i];
            if (!(segment > 0.0f)) continue;
            const float x0 = x;
            const float x1 = x + segment;
            x = x1;
            const bool left_end = x0 <= origin.x + kSegmentEdgeEpsilon;
            const bool right_end = full && x1 >= origin.x + width - kSegmentEdgeEpsilon;
            ImDrawFlags flags = ImDrawFlags_RoundNone;
            if (left_end && right_end) {
                flags = ImDrawFlags_RoundAll;
            } else if (left_end) {
                flags = ImDrawFlags_RoundLeft;
            } else if (right_end) {
                flags = ImDrawFlags_RoundRight;
            }
            draw->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x1, origin.y + height),
                                FadeColor(colors[i]), radius, flags);
        }
    }
    if (budget_tick >= 0.0f) {
        const float tick_x = origin.x + BudgetTickOffset(budget_tick, width);
        const float tick_width = kSegmentedBarTickWidthPx * s;
        const float overhang = kSegmentedBarTickOverhangPx * s;
        draw->AddRectFilled(ImVec2(tick_x, origin.y - overhang),
                            ImVec2(tick_x + tick_width, origin.y + height + overhang),
                            FadeColor(ToImU32(theme.scheme.primary)),
                            kSegmentedBarTickCornerPx * s);
    }
}

void SectionHeader(const char* title, const char* meta, ImU32 accent_color, float scale) {
    if (title == nullptr) return;
    const Theme& theme = CurrentTheme();
    const float s = scale > 0.0f ? scale : theme.scale;
    const float text_scale = theme.scale > 0.0f ? s / theme.scale : 1.0f;
    const float title_px = theme.label_large * text_scale;
    const float meta_px = theme.label_medium * text_scale;
    const float width = ImGui::GetContentRegionAvail().x;
    if (!(width > 0.0f)) return;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw == nullptr) return;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 title_size = TextSize(title, title_px, theme.medium_font);
    const ImVec2 meta_size = meta != nullptr ? TextSize(meta, meta_px) : ImVec2(0.0f, 0.0f);
    float height = kSectionHeaderAccentHeightPx * s;
    if (title_size.y > height) height = title_size.y;
    if (meta_size.y > height) height = meta_size.y;
    ImGui::Dummy(ImVec2(width, height + kSectionHeaderBottomPx * s));
    const SectionHeaderLayout layout =
        LayoutSectionHeader(origin.x, origin.y, width, height, s, title_size.x, title_size.y,
                            meta_size.x, meta_size.y, meta != nullptr);
    draw->AddRectFilled(ImVec2(layout.accent_x, layout.accent_y),
                        ImVec2(layout.accent_x + layout.accent_width,
                               layout.accent_y + layout.accent_height),
                        FadeColor(accent_color), kSectionHeaderAccentCornerPx * s);
    DrawTextAt(title, ImVec2(layout.title_x, layout.title_y), title_px,
               ToImU32(theme.scheme.on_surface), 1.0f, theme.medium_font);
    if (meta != nullptr && layout.meta_width > 0.0f) {
        draw->PushClipRect(ImVec2(layout.meta_x, origin.y),
                           ImVec2(layout.meta_x + layout.meta_width, origin.y + height), true);
        DrawTextAt(meta, ImVec2(layout.meta_x, layout.meta_y), meta_px,
                   ToImU32(theme.scheme.on_surface_variant));
        draw->PopClipRect();
    }
}

void DialogOpen(const char* id) {
    if (id == nullptr) return;
    ImGui::OpenPopup(id);
    const ImGuiID key = ImGui::GetID(id);
    if (DialogFade* fade = FindDialogFade(key, id)) fade->closing = false;
    ResetTween(key ^ kDialogAlphaSalt, 0.0f);
}

void DialogClose() {
    if (g_dialog_pair_id == 0) return;
    if (DialogFade* fade = FindDialogFade(g_dialog_pair_id)) fade->closing = true;
}

bool DialogBegin(const char* id, const char* header, float content_width_px,
                 bool gamepad_back_closes) {
    const Theme& theme = CurrentTheme();
    const ImGuiID key = ImGui::GetID(id);
    DialogFade* fade = FindDialogFade(key, id);
    const bool was_open = ImGui::IsPopupOpen(id, ImGuiPopupFlags_None);
    const bool closing = fade != nullptr && fade->closing;

    float alpha = 1.0f;
    if (was_open) {
        alpha = Tween(key ^ kDialogAlphaSalt, closing ? 0.0f : 1.0f,
                      closing ? kDurationShortLongMs : kDurationMediumMs,
                      closing ? kCurveEmphasizedAccelerate : kCurveEmphasizedDecelerate);
    }
    const float shown_alpha = alpha > 0.0f ? alpha : kDialogMinAlpha;

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 center(viewport->Pos.x + viewport->Size.x * 0.5f,
                        viewport->Pos.y + viewport->Size.y * 0.5f);
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    // The first auto-resize frame wraps the body text at the window width of the
    // frame before it, which is empty. Fix the content width, so the wrap and the
    // height do not change after the first frame.
    if (content_width_px > 0.0f) ImGui::SetNextWindowContentSize(ImVec2(content_width_px, 0.0f));
    // The scrim color is captured at Begin (imgui.cpp:8277), so scale its alpha
    // here to fade the dim background with the dialog.
    const ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_ModalWindowDimBg);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg,
                          ImVec4(dim.x, dim.y, dim.z, dim.w * shown_alpha));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, shown_alpha);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ToImU32(theme.scheme.surface_container_high));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, theme.corner_large);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(24.0f * theme.scale, 20.0f * theme.scale));
    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;
    if (closing) flags |= ImGuiWindowFlags_NoInputs;
    const bool open = ImGui::BeginPopupModal(id, nullptr, flags);
    g_dialog_pair_id = key;
    g_dialog_pair_alpha = alpha;
    g_dialog_pair_closing = closing;
    if (open) {
        // A modal cannot be closed by its user, so the mockup starts the fade.
        if (!closing && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                         (gamepad_back_closes &&
                          ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))) {
            if (fade != nullptr) fade->closing = true;
        }
        PushMediumFontSize(kTitleMediumPx);
        if (header != nullptr && header[0] != '\0') ImGui::TextUnformatted(header);
        ImGui::PopFont();
        if (header != nullptr && header[0] != '\0') ImGui::Spacing();
    }
    return open;
}

void DialogEnd(bool open) {
    if (open && g_dialog_pair_closing && g_dialog_pair_alpha <= 0.0f) {
        ImGui::CloseCurrentPopup();
        if (DialogFade* fade = FindDialogFade(g_dialog_pair_id)) fade->closing = false;
    }
    if (open) ImGui::EndPopup();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    g_dialog_pair_id = 0;
}

void CancelDialogs(const char* keep_id) {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context != nullptr) {
        for (;;) {
            int level = -1;
            for (int n = context->OpenPopupStack.Size - 1; n >= 0 && level < 0; --n) {
                const ImGuiID popup_id = context->OpenPopupStack[n].PopupId;
                for (const DialogFade& fade : g_dialog_fades) {
                    if (fade.id != popup_id) continue;
                    if (keep_id != nullptr && fade.name != nullptr && std::strcmp(fade.name, keep_id) == 0) break;
                    level = n;
                    break;
                }
            }
            if (level < 0) break;
            ImGui::ClosePopupToLevel(level, false);
        }
    }
    for (DialogFade& fade : g_dialog_fades) {
        if (keep_id != nullptr && fade.name != nullptr && std::strcmp(fade.name, keep_id) == 0) continue;
        fade.closing = false;
        if (context != nullptr) ResetTween(fade.id ^ kDialogAlphaSalt, 0.0f);
    }
    g_dialog_pair_id = 0;
    g_dialog_pair_alpha = 1.0f;
    g_dialog_pair_closing = false;
}

bool AnyPopupOpen() {
    return ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

bool TextEditing() { return AnyFieldEditing(); }

void CancelTextEditing() {
    SyncFieldContext();
    FieldEditCancel(g_field);
}

void BeginNavAnchorCapture() {
    g_nav_anchor = NavAnchor{};
    g_capture_nav_anchor = true;
}

NavAnchor EndNavAnchorCapture() {
    g_capture_nav_anchor = false;
    return g_nav_anchor;
}

} // namespace md3
