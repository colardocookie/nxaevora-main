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
constexpr float kPanePictureCorner = 12.0f;
constexpr float kPanePictureGap = 16.0f;
constexpr float kPaneLogoSize = 96.0f;
constexpr float kPaneLogoCorner = 24.0f;
constexpr float kPaneEmptyIconSize = 48.0f;
constexpr float kPaneButtonGap = 8.0f;
constexpr float kPaneChoiceLabelWidth = 120.0f;
constexpr float kPaneChoiceTextMin = 96.0f; // a narrower text column goes below its label
constexpr float kPaneChoiceGap = 8.0f;
constexpr float kPaneChoiceRowGap = 8.0f;
constexpr float kPanePictureAspectW = 16.0f;
constexpr float kPanePictureAspectH = 9.0f;
constexpr int kPaneButtonMax = 4;

constexpr const char* kPaneChildId = "##pane";
constexpr const char* kPaneGraphId = "##pane_frame_graph";
constexpr const char* kButtonIds[kPaneButtonMax] = {"##pane_button_0", "##pane_button_1",
                                                    "##pane_button_2", "##pane_button_3"};
constexpr const char* kRangeName = "Range";
constexpr const char* kDefaultName = "Default";
constexpr const char* kLineProbe = "A";

uint32_t g_pane_row = 0;
bool g_pane_focused = false;
bool g_pane_enter = false;
uint32_t g_focus_row_id = 0;
MenuAction g_focus_action = MenuAction::kNone;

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

// Draws the choices of a dropdown in two columns (label and text), the active label in primary; returns the height.
// A narrow pane has the text below the label, both in the full width.
float DrawChoices(ImDrawList* draw, ImFont* font, const MenuPaneChoice* choices, int count, float left, float y,
                  float width, const md3::Theme& theme) {
    const float s = SafeScale(theme);
    const float px = theme.body_medium;
    const float row_gap = kPaneChoiceRowGap * s;
    const float text_offset = (kPaneChoiceLabelWidth + kPaneChoiceGap) * s;
    const bool stacked = width - text_offset < kPaneChoiceTextMin * s;
    const float label_width = stacked ? width : kPaneChoiceLabelWidth * s;
    const float text_width = stacked ? width : width - text_offset;
    const ImU32 label_color = md3::FadeColor(md3::ToImU32(theme.scheme.on_surface));
    const ImU32 active_color = md3::FadeColor(md3::ToImU32(theme.scheme.primary));
    const ImU32 text_color = md3::FadeColor(md3::ToImU32(theme.scheme.on_surface_variant));
    const float start_y = y;
    for (int i = 0; i < count; ++i) {
        const char* label = choices[i].label != nullptr ? choices[i].label : "";
        const char* text = choices[i].text;
        if (i > 0) y += row_gap;
        const float label_height = WrappedHeight(font, px, label, label_width);
        const float text_height = WrappedHeight(font, px, text, text_width);
        const ImVec2 text_pos = stacked ? ImVec2(left, y + label_height) : ImVec2(left + text_offset, y);
        draw->AddText(font, px, ImVec2(left, y), choices[i].active ? active_color : label_color, label, nullptr,
                      label_width);
        if (HasText(text)) draw->AddText(font, px, text_pos, text_color, text, nullptr, text_width);
        y += stacked ? label_height + text_height : std::max(label_height, text_height);
    }
    return y - start_y;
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

struct PaneButtonBlock {
    int count = 0;
    ImRect box[kPaneButtonMax];
    float height = 0.0f;
};

PaneButtonBlock LayoutButtons(const MenuPaneButton* buttons, int count, float inner_w,
                              const md3::Theme& theme, float scale) {
    PaneButtonBlock block{};
    if (buttons == nullptr || count <= 0 || !(inner_w > 0.0f)) return block;
    block.count = count > kPaneButtonMax ? kPaneButtonMax : count;
    const float gap = kPaneButtonGap * scale;
    const float height = md3::kButtonHeightPx * scale;
    float x = 0.0f;
    float y = 0.0f;
    for (int i = 0; i < block.count; ++i) {
        const char* label = buttons[i].label != nullptr ? buttons[i].label : "";
        const ImVec2 text_size = md3::TextSize(label, theme.label_large, theme.medium_font);
        float width = text_size.x + 2.0f * md3::kButtonPaddingPx * scale;
        if (width < md3::kButtonMinWidthPx * scale) width = md3::kButtonMinWidthPx * scale;
        if (x > 0.0f && (buttons[i].own_line || x + width > inner_w)) {
            x = 0.0f;
            y += height + gap;
        }
        block.box[i] = ImRect(ImVec2(x, y), ImVec2(x + width, y + height));
        x += width + gap;
    }
    block.height = y + height;
    return block;
}

void DrawEmptyPicture(ImDrawList* draw, const ImRect& box, const md3::Theme& theme, float scale) {
    draw->AddRectFilled(box.Min, box.Max,
                        md3::FadeColor(md3::ToImU32(theme.scheme.surface_container_highest)),
                        kPanePictureCorner * scale);
    const float width = box.GetWidth();
    const float height = box.GetHeight();
    float size = kPaneEmptyIconSize * scale;
    if (size > width) size = width;
    if (size > height) size = height;
    if (!(size > 0.0f)) return;
    const ImVec2 center(0.5f * (box.Min.x + box.Max.x), 0.5f * (box.Min.y + box.Max.y));
    const ImRect icon(ImVec2(center.x - 0.5f * size, center.y - 0.5f * size),
                      ImVec2(center.x + 0.5f * size, center.y + 0.5f * size));
    md3::DrawIcon(md3::icon::kImageNotSupported, icon, size,
                  md3::ToImU32(theme.scheme.on_surface_variant));
}

void FocusButton(ImGuiWindow* pane, ImGuiID id, const ImRect& box) {
    if (pane == nullptr || id == 0) return;
    ImGui::SetNavWindow(pane);
    const ImRect rel = ImGui::WindowRectAbsToRel(pane, box);
    ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, rel);
    ImGui::NavMoveRequestCancel();
    ImGui::SetNavCursorVisible(true);
}

bool IsEnabledButton(const MenuPaneButton& button) {
    return button.enabled && button.action != MenuAction::kNone;
}

} // namespace

bool MenuPaneFocused() { return g_pane_focused; }

void MenuPaneEnter() {
    if (g_pane_focused) return;
    g_pane_focused = true;
    g_pane_enter = true;
    g_focus_row_id = 0;
    g_focus_action = MenuAction::kNone;
}

void MenuPaneLeave() {
    g_pane_focused = false;
    g_pane_enter = false;
    g_focus_row_id = 0;
    g_focus_action = MenuAction::kNone;
}

MenuAction MenuPaneDraw(const MenuPaneContent& content, const ImRect& box) {
    MenuAction result = MenuAction::kNone;
    if (!(box.GetWidth() > 0.0f) || !(box.GetHeight() > 0.0f)) return result;
    const md3::Theme& theme = md3::CurrentTheme();
    const float s = SafeScale(theme);
    const float pad = kPanePadding * s;

    bool focused = g_pane_focused;
    if (focused && content.row_id != 0) {
        if (g_focus_row_id == 0)
            g_focus_row_id = content.row_id;
        else if (g_focus_row_id != content.row_id) {
            MenuPaneLeave();
            focused = false;
        }
    }
    const MenuPaneButton* buttons = content.buttons;
    int button_count = content.button_count;
    if (buttons == nullptr || button_count < 0) button_count = 0;
    if (button_count > kPaneButtonMax) button_count = kPaneButtonMax;
    int first_enabled = -1;
    for (int i = 0; i < button_count; ++i) {
        if (!IsEnabledButton(buttons[i])) continue;
        if (first_enabled < 0) first_enabled = i;
    }
    if (focused && first_enabled < 0) {
        MenuPaneLeave();
        focused = false;
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, md3::ToImU32(theme.scheme.surface_container_low));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, kPaneCorner * s);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    ImGui::SetCursorScreenPos(box.Min);
    const ImGuiWindowFlags pane_flags =
        focused ? ImGuiWindowFlags_None : (ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus);
    ImGui::BeginChild(kPaneChildId, box.GetSize(), ImGuiChildFlags_AlwaysUseWindowPadding, pane_flags);
    ImGuiWindow* pane = ImGui::GetCurrentWindow();
    if (g_pane_row != content.row_id) {
        g_pane_row = content.row_id;
        ImGui::SetScrollY(0.0f);
    }
    if (focused && pane != nullptr && ImGui::GetCurrentContext() != nullptr) {
        ImGui::SetKeyOwner(ImGuiKey_Escape, pane->ID);
        ImGui::SetKeyOwner(ImGuiKey_GamepadFaceRight, pane->ID);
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
        const bool logo = content.logo.GetTexID() != ImTextureID_Invalid;
        const bool graph = content.frame_ms != nullptr && content.frame_count >= 1;
        const bool range = HasText(content.range_text);
        const bool default_text = HasText(content.default_text);
        const bool notice = HasText(content.notice);
        const bool note = HasText(content.note);
        const bool choices = content.choices != nullptr && content.choice_count > 0;
        int fact_count = content.facts != nullptr && content.fact_count > 0 ? content.fact_count : 0;
        int valid_facts = 0;
        for (int i = 0; i < fact_count; ++i) {
            if (HasText(content.facts[i].value)) ++valid_facts;
        }
        float y = base.y;
        if (content.picture) {
            const float picture_h = inner_w * kPanePictureAspectH / kPanePictureAspectW;
            const ImRect picture_box(ImVec2(base.x, y), ImVec2(base.x + inner_w, y + picture_h));
            if (!content.picture_empty && content.texture.GetTexID() != ImTextureID_Invalid) {
                draw->AddImageRounded(content.texture, picture_box.Min, picture_box.Max, content.uv0,
                                      content.uv1, IM_COL32_WHITE, kPanePictureCorner * s);
            } else {
                DrawEmptyPicture(draw, picture_box, theme, s);
            }
            y += picture_h + kPanePictureGap * s;
        }
        if (logo) {
            const float logo_size = kPaneLogoSize * s;
            const ImRect logo_box(ImVec2(base.x, y), ImVec2(base.x + logo_size, y + logo_size));
            draw->AddImageRounded(content.logo, logo_box.Min, logo_box.Max, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                                  IM_COL32_WHITE, kPaneLogoCorner * s);
            y += logo_size + kPaneTitleGap * s;
        }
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
        float graph_y = y;
        if (graph) {
            if (title || help || logo || content.picture) y += kPaneTitleGap * s;
            graph_y = y;
            y += md3::kFrameGraphHeightPx * s;
        }
        if (range || default_text || valid_facts > 0 || choices) {
            if (title || help || logo || graph || content.picture) y += kPaneDividerGap * s;
            draw->AddRectFilled(ImVec2(base.x, y), ImVec2(base.x + inner_w, y + kPaneDividerHeight * s),
                                divider_color);
            y += kPaneDividerHeight * s + kPaneDividerGap * s;
            if (range) y += DrawPair(draw, font, kRangeName, content.range_text, base.x, y, inner_w, theme);
            if (default_text)
                y += DrawPair(draw, font, kDefaultName, content.default_text, base.x, y, inner_w, theme);
            for (int i = 0; i < fact_count; ++i) {
                if (!HasText(content.facts[i].value)) continue;
                const char* name = content.facts[i].name != nullptr ? content.facts[i].name : "";
                y += DrawPair(draw, font, name, content.facts[i].value, base.x, y, inner_w, theme);
            }
            if (choices) {
                if (range || default_text || valid_facts > 0) y += kPaneChoiceRowGap * s;
                y += DrawChoices(draw, font, content.choices, content.choice_count, base.x, y, inner_w, theme);
            }
        }
        const PaneButtonBlock button_block = LayoutButtons(buttons, button_count, inner_w, theme, s);
        const float top_h = y - base.y;
        const float body_px = theme.body_medium;
        const float notice_h = notice ? WrappedHeight(font, body_px, content.notice, inner_w) : 0.0f;
        const float note_h = note ? WrappedHeight(font, body_px, content.note, inner_w) : 0.0f;
        float bottom_h = 0.0f;
        if (button_block.height > 0.0f) bottom_h += button_block.height;
        if (notice) {
            if (bottom_h > 0.0f) bottom_h += kPaneNoticeGap * s;
            bottom_h += notice_h;
        }
        if (note) {
            if (bottom_h > 0.0f) bottom_h += kPaneNoticeGap * s;
            bottom_h += note_h;
        }
        const float gap = (top_h > 0.0f && bottom_h > 0.0f) ? kPaneFollowGap * s : 0.0f;
        const bool fits = top_h + gap + bottom_h <= inner_h;
        const float bottom_y = fits ? inner_h - bottom_h : top_h + gap;
        float line_y = bottom_y;
        if (button_block.height > 0.0f) line_y += button_block.height;
        if (notice) {
            if (line_y > bottom_y) line_y += kPaneNoticeGap * s;
            DrawWrapped(draw, font, content.notice, ImVec2(base.x, base.y + line_y), body_px, body_color,
                        inner_w);
            line_y += notice_h;
        }
        if (note) {
            if (line_y > bottom_y) line_y += kPaneNoticeGap * s;
            DrawWrapped(draw, font, content.note, ImVec2(base.x, base.y + line_y), body_px, body_color,
                        inner_w);
        }
        const float total_h = fits ? inner_h : top_h + gap + bottom_h;
        ImGui::Dummy(ImVec2(inner_w, total_h));
        // The graph is the last item here: ImGui stops when a child ends on a moved cursor with no item after it.
        if (graph) {
            ImGui::SetCursorScreenPos(ImVec2(base.x, graph_y));
            md3::FrameTimeGraph(kPaneGraphId, content.frame_ms, content.frame_count, content.frame_target_ms,
                                ImVec2(inner_w, md3::kFrameGraphHeightPx * s));
        }

        const ImVec2 button_origin(base.x, base.y + bottom_y);
        ImGuiID ids[kPaneButtonMax] = {};
        for (int i = 0; i < button_count; ++i) ids[i] = ImGui::GetID(kButtonIds[i]);
        if (focused && pane != nullptr && button_count > 0) {
            ImGuiContext* context = ImGui::GetCurrentContext();
            int current = -1;
            if (g_focus_action != MenuAction::kNone) {
                for (int i = 0; i < button_count; ++i) {
                    if (buttons[i].action == g_focus_action && IsEnabledButton(buttons[i])) {
                        current = i;
                        break;
                    }
                }
            }
            if (g_pane_enter) {
                g_pane_enter = false;
                if (first_enabled >= 0) {
                    g_focus_action = buttons[first_enabled].action;
                    const ImRect rel = button_block.box[first_enabled];
                    const ImRect screen(ImVec2(button_origin.x + rel.Min.x, button_origin.y + rel.Min.y),
                                        ImVec2(button_origin.x + rel.Max.x, button_origin.y + rel.Max.y));
                    FocusButton(pane, ids[first_enabled], screen);
                }
            } else if (!md3::AnyPopupOpen()) {
                const bool left = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) ||
                                  ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true);
                const bool right = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) ||
                                   ImGui::IsKeyPressed(ImGuiKey_RightArrow, true);
                const bool up = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, true) ||
                                ImGui::IsKeyPressed(ImGuiKey_UpArrow, true);
                const bool down = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, true) ||
                                  ImGui::IsKeyPressed(ImGuiKey_DownArrow, true);
                const bool directional = left || right || up || down;
                int target = current;
                bool leave = false;
                if (directional) {
                    ImGui::NavMoveRequestCancel();
                    if (right) {
                        if (current < 0) {
                            target = first_enabled;
                        } else {
                            target = current;
                            for (int i = current + 1; i < button_count; ++i) {
                                if (IsEnabledButton(buttons[i])) {
                                    target = i;
                                    break;
                                }
                            }
                        }
                    } else if (left) {
                        if (current < 0) {
                            target = first_enabled;
                        } else {
                            target = -1;
                            for (int i = current - 1; i >= 0; --i) {
                                if (IsEnabledButton(buttons[i])) {
                                    target = i;
                                    break;
                                }
                            }
                            if (target < 0) leave = true;
                        }
                    } else if (current < 0) {
                        target = first_enabled;
                    }
                } else if (current < 0) {
                    target = first_enabled;
                }
                if (leave) {
                    MenuPaneLeave();
                    focused = false;
                } else if (target >= 0 && target < button_count) {
                    g_focus_action = buttons[target].action;
                    const ImRect rel = button_block.box[target];
                    const ImRect screen(ImVec2(button_origin.x + rel.Min.x, button_origin.y + rel.Min.y),
                                        ImVec2(button_origin.x + rel.Max.x, button_origin.y + rel.Max.y));
                    const bool need = directional || context == nullptr || context->NavWindow != pane ||
                                      context->NavId != ids[target];
                    if (need) FocusButton(pane, ids[target], screen);
                }
            }
        }
        for (int i = 0; i < button_count; ++i) {
            if (buttons[i].label == nullptr || buttons[i].action == MenuAction::kNone) continue;
            const ImRect rel = button_block.box[i];
            ImGui::SetCursorScreenPos(ImVec2(button_origin.x + rel.Min.x, button_origin.y + rel.Min.y));
            if (!buttons[i].enabled) ImGui::BeginDisabled();
            const bool pressed = md3::Button(kButtonIds[i], buttons[i].label, buttons[i].kind);
            if (!buttons[i].enabled) ImGui::EndDisabled();
            if (pressed && buttons[i].enabled && result == MenuAction::kNone) result = buttons[i].action;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
    return result;
}

} // namespace menu
