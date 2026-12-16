// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The supporting pane of the engine menu (menu_pane.h).

#include "nx/gpu/vk/menu_pane.h"

#include <algorithm>
#include <cmath>

#include "nx/gpu/vk/md3/md3_theme.h"

namespace menu {
namespace {

// Sizes in units at the current menu scale.
constexpr float kPanePadding = 24.0f;
constexpr float kPaneCorner = 16.0f;
constexpr float kPaneTitleGap = 12.0f;
constexpr float kPaneDividerGap = 16.0f;
constexpr float kPaneDividerHeight = 1.0f;
constexpr float kPaneNoticeGap = 8.0f;
constexpr float kPaneFollowGap = 24.0f;
constexpr float kPaneValueGap = 16.0f;

constexpr const char* kPaneChildId = "##pane";
constexpr const char* kRangeName = "Range";
constexpr const char* kDefaultName = "Default";
constexpr const char* kLineProbe = "A";

uint32_t g_pane_row = 0;

bool HasText(const char* text) { return text != nullptr && text[0] != '\0'; }

float SafeScale(const md3::Theme& theme) {
    return (theme.scale > 0.0f && std::isfinite(theme.scale)) ? theme.scale : 1.0f;
}

float WrappedHeight(ImFont* font, float px, const char* text, float width) {
    if (font == nullptr || !HasText(text) || !(width > 0.0f)) return 0.0f;
    return font->CalcTextSizeA(px, FLT_MAX, width, text).y;
}

float LineHeight(ImFont* font, float px) {
    if (font == nullptr) return px;
    return font->CalcTextSizeA(px, FLT_MAX, 0.0f, kLineProbe).y;
}

void DrawWrapped(ImDrawList* draw, ImFont* font, const char* text, ImVec2 pos, float px, ImU32 color,
                 float width) {
    if (draw == nullptr || font == nullptr || !HasText(text) || !(width > 0.0f)) return;
    draw->AddText(font, px, pos, color, text, nullptr, width);
}

float DrawPair(ImDrawList* draw, ImFont* font, const char* name, const char* value, float left, float y,
               float width, const md3::Theme& theme) {
    const float px = theme.body_medium;
    const float line_height = LineHeight(font, px);
    const float name_width = font->CalcTextSizeA(px, FLT_MAX, 0.0f, name).x;
    const float value_width = font->CalcTextSizeA(px, FLT_MAX, 0.0f, value).x;
    const float gap = kPaneValueGap * SafeScale(theme);
    const ImU32 name_color = md3::FadeColor(md3::ToImU32(theme.scheme.on_surface_variant));
    const ImU32 value_color = md3::FadeColor(md3::ToImU32(theme.scheme.on_surface));
    if (value_width <= width - name_width - gap) {
        draw->AddText(font, px, ImVec2(left, y), name_color, name);
        draw->AddText(font, px, ImVec2(left + width - value_width, y), value_color, value);
        return line_height;
    }
    draw->AddText(font, px, ImVec2(left, y), name_color, name, nullptr, width);
    const float name_height = WrappedHeight(font, px, name, width);
    const float value_height = WrappedHeight(font, px, value, width);
    draw->AddText(font, px, ImVec2(left, y + name_height), value_color, value, nullptr, width);
    return name_height + value_height;
}

} // namespace

void MenuPaneDraw(const MenuPaneContent& content, const ImRect& box) {
    if (!(box.GetWidth() > 0.0f) || !(box.GetHeight() > 0.0f)) return;
    const md3::Theme& theme = md3::CurrentTheme();
    const float s = SafeScale(theme);
    const float pad = kPanePadding * s;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, md3::ToImU32(theme.scheme.surface_container_low));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, kPaneCorner * s);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    ImGui::SetCursorScreenPos(box.Min);
    ImGui::BeginChild(kPaneChildId, box.GetSize(), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus);
    ImGuiWindow* pane = ImGui::GetCurrentWindow();
    if (g_pane_row != content.row_id) {
        g_pane_row = content.row_id;
        ImGui::SetScrollY(0.0f);
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetDefaultFont();
    const float inner_w = ImGui::GetContentRegionAvail().x;
    const float inner_h = pane != nullptr ? std::max(0.0f, pane->Size.y - 2.0f * pad) : 0.0f;
    const ImVec2 base = ImGui::GetCursorScreenPos();
    if (draw != nullptr && font != nullptr && inner_w > 0.0f && inner_h > 0.0f) {
        const ImU32 title_color = md3::FadeColor(md3::ToImU32(theme.scheme.on_surface));
        const ImU32 body_color = md3::FadeColor(md3::ToImU32(theme.scheme.on_surface_variant));
        const ImU32 divider_color = md3::FadeColor(md3::ToImU32(theme.scheme.outline_variant));
        const bool title = HasText(content.title);
        const bool help = HasText(content.help);
        const bool range = HasText(content.range_text);
        const bool default_text = HasText(content.default_text);
        const bool notice = HasText(content.notice);
        const bool note = HasText(content.note);
        float y = base.y;
        if (title) {
            const float height = WrappedHeight(font, theme.title_large, content.title, inner_w);
            DrawWrapped(draw, font, content.title, ImVec2(base.x, y), theme.title_large, title_color, inner_w);
            y += height;
        }
        if (help) {
            if (title) y += kPaneTitleGap * s;
            const float height = WrappedHeight(font, theme.body_large, content.help, inner_w);
            DrawWrapped(draw, font, content.help, ImVec2(base.x, y), theme.body_large, body_color, inner_w);
            y += height;
        }
        if (range || default_text) {
            if (title || help) y += kPaneDividerGap * s;
            draw->AddRectFilled(ImVec2(base.x, y), ImVec2(base.x + inner_w, y + kPaneDividerHeight * s),
                                divider_color);
            y += kPaneDividerHeight * s + kPaneDividerGap * s;
            if (range) y += DrawPair(draw, font, kRangeName, content.range_text, base.x, y, inner_w, theme);
            if (default_text)
                y += DrawPair(draw, font, kDefaultName, content.default_text, base.x, y, inner_w, theme);
        }
        const float top_h = y - base.y;
        const float body_px = theme.body_medium;
        const float notice_h = notice ? WrappedHeight(font, body_px, content.notice, inner_w) : 0.0f;
        const float note_h = note ? WrappedHeight(font, body_px, content.note, inner_w) : 0.0f;
        const float bottom_h = notice_h + note_h + (notice && note ? kPaneNoticeGap * s : 0.0f);
        const float gap = (top_h > 0.0f && bottom_h > 0.0f) ? kPaneFollowGap * s : 0.0f;
        const bool fits = top_h + gap + bottom_h <= inner_h;
        float bottom_y = fits ? inner_h - bottom_h : top_h + gap;
        if (notice) {
            DrawWrapped(draw, font, content.notice, ImVec2(base.x, base.y + bottom_y), body_px, body_color,
                        inner_w);
            bottom_y += notice_h;
            if (note) bottom_y += kPaneNoticeGap * s;
        }
        if (note) {
            DrawWrapped(draw, font, content.note, ImVec2(base.x, base.y + bottom_y), body_px, body_color,
                        inner_w);
        }
        const float total_h = fits ? inner_h : top_h + gap + bottom_h;
        ImGui::Dummy(ImVec2(inner_w, total_h));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
}

} // namespace menu
