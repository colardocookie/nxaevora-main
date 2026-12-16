// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The list of a page of the engine menu (menu_list.h): the groups and rows
// come from the row model, and the list returns one event per frame.

#include "nx/gpu/vk/menu_list.h"

#include <algorithm>
#include <cmath>

#include "imgui.h"
#include "imgui_internal.h"
#include "nx/gpu/vk/md3/md3_motion.h"
#include "nx/gpu/vk/md3/md3_theme.h"
#include "nx/gpu/vk/md3/md3_widgets.h"

namespace menu {
namespace {

// Sizes in units at the current menu scale.
constexpr float kRowTextPadY = 14.0f;
constexpr float kRowGap = 2.0f;
constexpr float kGroupGap = 24.0f;
constexpr float kGroupLabelGap = 8.0f;
constexpr float kGroupLabelInset = 16.0f;
constexpr float kGroupCorner = 16.0f;
constexpr float kRowCorner = 4.0f;
constexpr float kListBottomPad = 24.0f;
constexpr float kSliderHandleCorner = 2.0f;
constexpr uint32_t kSelectSalt = 0x9E3779B9u;
constexpr uint32_t kSwitchIdSalt = 0x3C6EF372u;

constexpr const char* kEditFieldId = "##edit";
constexpr const char* kPopupId = "##menu";

struct ListState {
    ImGuiID dropdown_row = 0;
    ImGuiID dropdown_popup = 0;
    bool popup_keys = false;
    ImGuiID edit_row = 0;
    bool edit_pending = false;
    bool edit_started = false;
    bool edit_ended = false;
    ImGuiID drag_row = 0;
    ImGuiID previous_focus_row = 0;
};

ListState g_list;
const MenuControl kDefaultControl{};

float SafeScale(const md3::Theme& theme) {
    return (theme.scale > 0.0f && std::isfinite(theme.scale)) ? theme.scale : 1.0f;
}

ImRect ToRect(const MenuRect& rect) {
    return ImRect(ImVec2(rect.x0, rect.y0), ImVec2(rect.x1, rect.y1));
}

MenuRect ToMenuRect(const ImRect& rect) {
    return {rect.Min.x, rect.Min.y, rect.Max.x, rect.Max.y};
}

bool IsSlotKind(MenuRowKind kind) {
    return kind == MenuRowKind::kSlotUsed || kind == MenuRowKind::kSlotEmpty ||
           kind == MenuRowKind::kSlotAuto;
}

ImGuiID RowItemId(ImGuiWindow* window, const MenuRow& row, int index) {
    if (window == nullptr) return 0;
    if (row.key != nullptr && row.key[0] != '\0') return window->GetID(row.key);
    return window->GetID(index);
}

bool RowWaits(const MenuRow* rows, int count) {
    if (rows == nullptr) return false;
    for (int i = 0; i < count; ++i)
        if (rows[i].waiting) return true;
    return false;
}

ImGuiID FieldIdFor(ImGuiID row_id) {
    if (row_id == 0 || ImGui::GetCurrentContext() == nullptr) return 0;
    ImGui::PushOverrideID(row_id);
    const ImGuiID id = ImGui::GetID(kEditFieldId);
    ImGui::PopID();
    return id;
}

void FocusRow(ImGuiWindow* window, ImGuiID id, const ImRect& box, bool nav_cursor) {
    if (window == nullptr || id == 0) return;
    ImGui::SetNavWindow(window);
    const ImRect rel = ImGui::WindowRectAbsToRel(window, box);
    ImGui::SetNavID(id, ImGuiNavLayer_Main, window->NavRootFocusScopeId, rel);
    ImGui::NavMoveRequestCancel();
    ImGui::SetNavCursorVisible(nav_cursor);
}

void ClearPopupKeys() {
    if (!g_list.popup_keys) return;
    if (ImGui::GetCurrentContext() != nullptr) {
        ImGui::SetKeyOwner(ImGuiKey_Escape, ImGuiKeyOwner_NoOwner);
        ImGui::SetKeyOwner(ImGuiKey_GamepadFaceRight, ImGuiKeyOwner_NoOwner);
    }
    g_list.popup_keys = false;
}

void SetPopupKeys(ImGuiID owner) {
    if (owner == 0 || ImGui::GetCurrentContext() == nullptr) return;
    ImGui::SetKeyOwner(ImGuiKey_Escape, owner);
    ImGui::SetKeyOwner(ImGuiKey_GamepadFaceRight, owner);
    g_list.popup_keys = true;
}

void ClosePopupState() {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context != nullptr && g_list.dropdown_popup != 0) {
        for (int n = context->OpenPopupStack.Size - 1; n >= 0; --n) {
            if (context->OpenPopupStack[n].PopupId == g_list.dropdown_popup) {
                ImGui::ClosePopupToLevel(n, true);
                break;
            }
        }
    }
    g_list.dropdown_row = 0;
    g_list.dropdown_popup = 0;
    ClearPopupKeys();
}

bool RightKeyPressed() {
    return ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) ||
           ImGui::IsKeyPressed(ImGuiKey_RightArrow, true);
}

void SetEvent(MenuEvent& event, MenuEventType type, int row, MenuAction action = MenuAction::kNone,
              int ivalue = 0, float fvalue = 0.0f) {
    if (event.type != MenuEventType::kNone) return;
    event.type = type;
    event.row = row;
    event.action = action;
    event.ivalue = ivalue;
    event.fvalue = fvalue;
}

void FillRoundedRect(ImDrawList* draw, const ImRect& box, float top_radius, float bottom_radius, ImU32 color) {
    if (draw == nullptr) return;
    const float width = box.GetWidth();
    const float height = box.GetHeight();
    if (!(width > 0.0f) || !(height > 0.0f)) return;
    const float max_radius = 0.5f * std::min(width, height);
    const float top = std::max(0.0f, std::min(top_radius, max_radius));
    const float bottom = std::max(0.0f, std::min(bottom_radius, max_radius));
    draw->PathClear();
    if (top > 0.0f)
        draw->PathArcToFast(ImVec2(box.Min.x + top, box.Min.y + top), top, 6, 9);
    else
        draw->PathLineTo(box.Min);
    if (top > 0.0f)
        draw->PathArcToFast(ImVec2(box.Max.x - top, box.Min.y + top), top, 9, 12);
    else
        draw->PathLineTo(ImVec2(box.Max.x, box.Min.y));
    if (bottom > 0.0f)
        draw->PathArcToFast(ImVec2(box.Max.x - bottom, box.Max.y - bottom), bottom, 0, 3);
    else
        draw->PathLineTo(box.Max);
    if (bottom > 0.0f)
        draw->PathArcToFast(ImVec2(box.Min.x + bottom, box.Max.y - bottom), bottom, 3, 6);
    else
        draw->PathLineTo(ImVec2(box.Min.x, box.Max.y));
    draw->PathFillConvex(color);
}

void DrawValueText(const ImRect& rect, const char* text, ImU32 color_role, float alpha_mul, bool right_align) {
    if (text == nullptr || text[0] == '\0') return;
    const md3::Theme& theme = md3::CurrentTheme();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw == nullptr) return;
    const ImVec2 text_size = md3::TextSize(text, theme.body_large);
    const float y = rect.Min.y + (rect.GetHeight() - text_size.y) * 0.5f;
    if (text_size.x <= rect.GetWidth()) {
        const float x = right_align ? rect.Max.x - text_size.x : rect.Min.x;
        md3::DrawTextAt(text, ImVec2(x, y), theme.body_large, color_role, alpha_mul);
        return;
    }
    ImVec4 color = ImGui::ColorConvertU32ToFloat4(color_role);
    color.w *= alpha_mul;
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    md3::PushFontSize(md3::kBodyLargePx);
    ImGui::RenderTextEllipsis(draw, ImVec2(rect.Min.x, y), ImVec2(rect.Max.x, y + text_size.y),
                              rect.Max.x, text, nullptr, nullptr);
    ImGui::PopFont();
    ImGui::PopStyleColor();
}

struct RowView {
    int index = 0;
    ImGuiID id = 0;
    ImRect box;
    MenuRowParts parts;
    const MenuRow* row = nullptr;
    const MenuControl* control = nullptr;
    const md3::Theme* theme = nullptr;
    float scale = 1.0f;
    float label_height = 0.0f;
    bool enabled = true;
    bool selected = false;
    bool focused = false;
    bool focus_visible = false;
    bool hovered = false;
    bool held = false;
    bool pressed = false;
    bool activated = false; // pressed by the keyboard or gamepad, not by a click
    bool frozen = false;
    bool editing = false;
    bool first_in_group = false;
    bool last_in_group = false;
};

struct RowGeometry {
    ImRect box;
    MenuRowParts parts;
    float height = 0.0f;
    float label_height = 0.0f;
};

RowGeometry LayoutRow(const MenuRow& row, float x0, float y0, float width, float scale,
                      const md3::Theme& theme) {
    RowGeometry geometry{};
    const float value_w = row.value != nullptr ? md3::TextSize(row.value, theme.body_large).x : 0.0f;
    const float min_height = MenuRowMinHeight(row.kind) * scale;
    const MenuRect provisional{x0, y0, x0 + width, y0 + min_height};
    const MenuRowParts first = MenuRowLayout(row.kind, provisional, value_w, row.restart, scale);
    const float wrap = std::max(0.0f, first.label.x1 - first.label.x0);
    ImFont* font = ImGui::GetFont();
    float label_height = 0.0f;
    if (font != nullptr && row.label != nullptr && wrap > 0.0f)
        label_height = font->CalcTextSizeA(theme.body_large, FLT_MAX, wrap, row.label).y;
    const float height = IsSlotKind(row.kind)
                             ? min_height
                             : std::max(min_height, label_height + 2.0f * kRowTextPadY * scale);
    const MenuRect row_rect{x0, y0, x0 + width, y0 + height};
    geometry.box = ImRect(ImVec2(x0, y0), ImVec2(x0 + width, y0 + height));
    geometry.parts = MenuRowLayout(row.kind, row_rect, value_w, row.restart, scale);
    geometry.height = height;
    geometry.label_height = label_height;
    return geometry;
}

void DrawRowLabel(const RowView& view, ImU32 color_role, float alpha_mul) {
    if (view.row == nullptr || view.row->label == nullptr || view.theme == nullptr) return;
    const md3::Theme& theme = *view.theme;
    ImFont* font = ImGui::GetFont();
    if (font == nullptr) return;
    const bool slot = IsSlotKind(view.row->kind);
    const ImRect label_box = ToRect(view.parts.label);
    const float wrap = label_box.GetWidth();
    if (!(wrap > 0.0f)) return;
    const float height = slot ? theme.body_large
                              : (view.label_height > 0.0f ? view.label_height : theme.body_large);
    const float box_y = slot ? label_box.Min.y : view.box.Min.y;
    const float box_h = slot ? label_box.GetHeight() : view.box.GetHeight();
    const ImVec2 pos(label_box.Min.x, box_y + (box_h - height) * 0.5f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw != nullptr) {
        if (slot) {
            ImVec4 fade = ImGui::ColorConvertU32ToFloat4(color_role);
            fade.w *= alpha_mul;
            ImGui::PushStyleColor(ImGuiCol_Text, fade);
            md3::PushFontSize(md3::kBodyLargePx);
            ImGui::RenderTextEllipsis(draw, pos, ImVec2(label_box.Max.x, pos.y + height),
                                      label_box.Max.x, view.row->label, nullptr, nullptr);
            ImGui::PopFont();
            ImGui::PopStyleColor();
        } else {
            draw->AddText(font, theme.body_large, pos, md3::FadeColor(color_role, alpha_mul),
                          view.row->label, nullptr, wrap);
        }
    }
    if (!view.row->restart) return;
    const ImVec2 text_size = md3::TextSize(view.row->label, theme.body_large);
    const float text_w = std::min(text_size.x, wrap);
    const float mark = kMenuMarkSize * view.scale;
    const float mid_y = slot ? 0.5f * (label_box.Min.y + label_box.Max.y)
                             : view.box.Min.y + 0.5f * view.box.GetHeight();
    const ImRect mark_box(ImVec2(pos.x + text_w + kMenuInnerGap * view.scale, mid_y - 0.5f * mark),
                          ImVec2(pos.x + text_w + kMenuInnerGap * view.scale + mark, mid_y + 0.5f * mark));
    md3::DrawIcon(md3::icon::kRestart, mark_box, mark, color_role, alpha_mul);
}

void DrawSwitchRow(const RowView& view) {
    if (view.control == nullptr) return;
    const MenuRect control = view.parts.control;
    md3::DrawSwitch(ToRect(control), view.control->on, view.enabled, view.id ^ kSwitchIdSalt,
                    md3::ItemState{});
}

void DrawEditMark(const RowView& view, ImU32 color_role, float alpha_mul) {
    const ImRect icon_box = ToRect(view.parts.icon);
    const float size = std::min(icon_box.GetWidth(), icon_box.GetHeight());
    if (size > 0.0f) md3::DrawIcon(md3::icon::kEdit, icon_box, size, color_role, alpha_mul);
}

void DrawDropdownRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    DrawValueText(ToRect(view.parts.value), view.row->value, color_role, alpha_mul, false);
    const ImRect icon_box = ToRect(view.parts.icon);
    const float size = std::min(icon_box.GetWidth(), icon_box.GetHeight());
    if (size > 0.0f) {
        const uint32_t icon_code =
            g_list.dropdown_row == view.id ? md3::icon::kArrowDropUp : md3::icon::kArrowDropDown;
        md3::DrawIcon(icon_code, icon_box, size, color_role, alpha_mul);
    }
}

float SliderFraction(const MenuControl& control) {
    if (control.is_float) {
        const double range = static_cast<double>(control.fhi) - static_cast<double>(control.flo);
        if (!(range > 0.0)) return 0.0f;
        const double value = static_cast<double>(control.fvalue) - static_cast<double>(control.flo);
        const double fraction = value / range;
        if (!(fraction > 0.0)) return 0.0f;
        if (fraction > 1.0) return 1.0f;
        return static_cast<float>(fraction);
    }
    const double range = static_cast<double>(control.hi) - static_cast<double>(control.lo);
    if (!(range > 0.0)) return 0.0f;
    const double value = static_cast<double>(control.ivalue) - static_cast<double>(control.lo);
    const double fraction = value / range;
    if (!(fraction > 0.0)) return 0.0f;
    if (fraction > 1.0) return 1.0f;
    return static_cast<float>(fraction);
}

void DrawSliderRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    if (view.control == nullptr || view.theme == nullptr) return;
    const md3::Theme& theme = *view.theme;
    const float scale = view.scale;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImRect track = ToRect(view.parts.control);
    if (draw != nullptr && track.GetWidth() > 0.0f && track.GetHeight() > 0.0f) {
        const float fraction = SliderFraction(*view.control);
        const float handle_x = track.Min.x + fraction * track.GetWidth();
        const float body_y = 0.5f * (track.Min.y + track.Max.y);
        const float radius = track.GetHeight() * 0.5f;
        const ImU32 rest =
            md3::ToImU32(view.selected ? theme.scheme.surface : theme.scheme.secondary_container);
        draw->AddRectFilled(track.Min, track.Max, md3::FadeColor(rest, alpha_mul), radius);
        if (handle_x > track.Min.x) {
            draw->PushClipRect(track.Min, ImVec2(handle_x, track.Max.y), true);
            draw->AddRectFilled(track.Min, track.Max, md3::FadeColor(md3::ToImU32(theme.scheme.primary), alpha_mul),
                                radius);
            draw->PopClipRect();
        }
        const float handle_w = kMenuHandleW * scale;
        const float handle_h = kMenuHandleH * scale;
        const ImRect handle(ImVec2(handle_x - 0.5f * handle_w, body_y - 0.5f * handle_h),
                            ImVec2(handle_x + 0.5f * handle_w, body_y + 0.5f * handle_h));
        draw->AddRectFilled(handle.Min, handle.Max, md3::FadeColor(md3::ToImU32(theme.scheme.primary), alpha_mul),
                            kSliderHandleCorner * scale);
    }
    DrawValueText(ToRect(view.parts.value), view.row->value, color_role, alpha_mul, true);
}

void DrawNumberRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    if (view.editing) return;
    DrawValueText(ToRect(view.parts.value), view.row->value, color_role, alpha_mul, false);
    DrawEditMark(view, color_role, alpha_mul);
}

void DrawTextRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    if (view.editing) return;
    DrawValueText(ToRect(view.parts.value), view.row->value, color_role, alpha_mul, false);
    DrawEditMark(view, color_role, alpha_mul);
}

void DrawActionRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    DrawValueText(ToRect(view.parts.value), view.row->value, color_role, alpha_mul, false);
    if (view.row->icon == 0) return;
    const ImRect icon_box = ToRect(view.parts.icon);
    const float size = std::min(icon_box.GetWidth(), icon_box.GetHeight());
    if (size > 0.0f) md3::DrawIcon(view.row->icon, icon_box, size, color_role, alpha_mul);
}

void DrawSlotValue(const RowView& view, ImU32 color_role, float alpha_mul) {
    if (view.theme == nullptr || view.row == nullptr) return;
    const char* text = view.row->value;
    if (text == nullptr || text[0] == '\0') return;
    const md3::Theme& theme = *view.theme;
    const ImRect rect = ToRect(view.parts.value);
    if (!(rect.GetWidth() > 0.0f)) return;
    const ImU32 color =
        view.selected ? color_role : md3::ToImU32(theme.scheme.on_surface_variant);
    const ImVec2 text_size = md3::TextSize(text, theme.body_medium);
    const float y = rect.Min.y + (rect.GetHeight() - text_size.y) * 0.5f;
    if (text_size.x <= rect.GetWidth()) {
        md3::DrawTextAt(text, ImVec2(rect.Min.x, y), theme.body_medium, color, alpha_mul);
        return;
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw == nullptr) return;
    ImVec4 fade = ImGui::ColorConvertU32ToFloat4(color);
    fade.w *= alpha_mul;
    ImGui::PushStyleColor(ImGuiCol_Text, fade);
    md3::PushFontSize(md3::kBodyMediumPx);
    ImGui::RenderTextEllipsis(draw, ImVec2(rect.Min.x, y), ImVec2(rect.Max.x, y + text_size.y),
                              rect.Max.x, text, nullptr, nullptr);
    ImGui::PopFont();
    ImGui::PopStyleColor();
}

void DrawSlotRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    if (view.theme == nullptr || view.row == nullptr) return;
    const md3::Theme& theme = *view.theme;
    const ImRect box = ToRect(view.parts.thumb);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw != nullptr && box.GetWidth() > 0.0f && box.GetHeight() > 0.0f) {
        draw->AddRectFilled(box.Min, box.Max,
                            md3::FadeColor(md3::ToImU32(theme.scheme.surface_container_highest),
                                           alpha_mul),
                            kMenuSlotThumbCorner * view.scale);
    }
    if (view.row->icon != 0 && box.GetWidth() > 0.0f && box.GetHeight() > 0.0f) {
        md3::DrawIcon(view.row->icon, box, kMenuIconSize * view.scale,
                      md3::ToImU32(theme.scheme.on_surface_variant), alpha_mul);
    }
    DrawSlotValue(view, color_role, alpha_mul);
}

void DrawBindingRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    if (view.theme == nullptr) return;
    const md3::Theme& theme = *view.theme;
    const ImRect chip = ToRect(view.parts.control);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (draw != nullptr && chip.GetWidth() > 0.0f && chip.GetHeight() > 0.0f) {
        draw->AddRectFilled(chip.Min, chip.Max,
                            md3::FadeColor(md3::ToImU32(theme.scheme.surface_container_highest), alpha_mul),
                            theme.corner_small);
    }
    DrawValueText(ToRect(view.parts.value), view.row->value, color_role, alpha_mul, false);
}

void DrawValueRow(const RowView& view, ImU32 color_role, float alpha_mul) {
    DrawValueText(ToRect(view.parts.value), view.row->value, color_role, alpha_mul, false);
}

void DrawRowContent(const RowView& view, ImU32 color_role, float alpha_mul) {
    switch (view.row->kind) {
    case MenuRowKind::kSwitch:
        DrawSwitchRow(view);
        break;
    case MenuRowKind::kDropdown:
        DrawDropdownRow(view, color_role, alpha_mul);
        break;
    case MenuRowKind::kSlider:
        DrawSliderRow(view, color_role, alpha_mul);
        break;
    case MenuRowKind::kNumber:
        DrawNumberRow(view, color_role, alpha_mul);
        break;
    case MenuRowKind::kText:
        DrawTextRow(view, color_role, alpha_mul);
        break;
    case MenuRowKind::kAction:
        DrawActionRow(view, color_role, alpha_mul);
        break;
    case MenuRowKind::kSlotUsed:
    case MenuRowKind::kSlotEmpty:
    case MenuRowKind::kSlotAuto:
        DrawSlotRow(view, color_role, alpha_mul);
        break;
    case MenuRowKind::kKeyBinding:
    case MenuRowKind::kPadBinding:
        DrawBindingRow(view, color_role, alpha_mul);
        break;
    case MenuRowKind::kValue:
        DrawValueRow(view, color_role, alpha_mul);
        break;
    }
}

void InputSwitch(const RowView& view, MenuEvent& event) {
    if (!view.enabled || view.frozen) return;
    if (!view.pressed) return;
    if (MenuActionFor(*view.row, kMenuButtonA) == MenuAction::kToggle)
        SetEvent(event, MenuEventType::kAction, view.index, MenuAction::kToggle);
}

void InputAction(const RowView& view, MenuEvent& event) {
    if (!view.enabled || view.frozen) return;
    if (!view.pressed) return;
    if (MenuActionFor(*view.row, kMenuButtonA) == MenuAction::kRun)
        SetEvent(event, MenuEventType::kAction, view.index, MenuAction::kRun);
}

void InputDropdown(const RowView& view, MenuEvent& event) {
    (void)event;
    if (!view.enabled || view.frozen) return;
    if (!view.pressed) return;
    if (MenuActionFor(*view.row, kMenuButtonA) != MenuAction::kOpen) return;
    if (g_list.dropdown_row != 0) return;
    ImGui::PushOverrideID(view.id);
    const ImGuiID popup_id = ImGui::GetID(kPopupId);
    ImGui::PopID();
    if (popup_id == 0) return;
    g_list.dropdown_row = view.id;
    g_list.dropdown_popup = popup_id;
    ImGui::OpenPopup(popup_id);
}

void ApplySliderDrag(const RowView& view, const MenuRect& track, MenuEvent& event) {
    if (view.control == nullptr) return;
    const MenuControl& control = *view.control;
    const float fraction = MenuSliderFraction(track, ImGui::GetIO().MousePos.x);
    if (control.is_float) {
        const float next = MenuRoundFloat(MenuSliderFloat(fraction, control.flo, control.fhi), control.flo,
                                          control.fhi);
        if (next != control.fvalue)
            SetEvent(event, MenuEventType::kFloat, view.index, MenuAction::kNone, 0, next);
    } else {
        const int next = MenuSliderInt(fraction, control.lo, control.hi, control.step);
        if (next != control.ivalue)
            SetEvent(event, MenuEventType::kInt, view.index, MenuAction::kNone, next);
    }
}

void InputSlider(const RowView& view, MenuEvent& event) {
    if (!view.enabled) {
        if (g_list.drag_row == view.id) g_list.drag_row = 0;
        return;
    }
    if (view.frozen || view.control == nullptr) return;
    const MenuControl& control = *view.control;
    const ImGuiIO& io = ImGui::GetIO();
    ImGuiContext* context = ImGui::GetCurrentContext();
    const MenuRect track = view.parts.control;
    const bool mouse_down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (g_list.drag_row == view.id) {
        if (!mouse_down) {
            g_list.drag_row = 0;
        } else {
            ApplySliderDrag(view, track, event);
        }
    } else if (mouse_down && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && context != nullptr &&
               context->ActiveIdSource == ImGuiInputSource_Mouse && view.held &&
               MenuSliderHit(track, io.MousePos.x, io.MousePos.y, view.scale)) {
        g_list.drag_row = view.id;
        ApplySliderDrag(view, track, event);
    }

    const bool left = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) ||
                      ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true);
    const bool right = RightKeyPressed();
    if (view.focus_visible && (left || right)) {
        const int direction = right ? 1 : -1;
        if (control.is_float) {
            const float next = MenuStepFloat(control.fvalue, control.flo, control.fhi, direction);
            if (next != control.fvalue)
                SetEvent(event, MenuEventType::kFloat, view.index, MenuAction::kNone, 0, next);
        } else {
            const int next = MenuStepInt(control.ivalue, control.lo, control.hi, control.step, direction);
            if (next != control.ivalue)
                SetEvent(event, MenuEventType::kInt, view.index, MenuAction::kNone, next);
        }
        ImGui::NavMoveRequestCancel();
    }
}

void StartEdit(const RowView& view) {
    const ImGuiID field_id = FieldIdFor(view.id);
    if (field_id == 0) return;
    g_list.edit_row = view.id;
    g_list.edit_pending = true;
    g_list.edit_started = false;
    ImGui::ActivateItemByID(field_id);
}

void InputNumber(const RowView& view, MenuEvent& event) {
    if (!view.enabled || view.frozen || view.editing || view.control == nullptr) return;
    const MenuControl& control = *view.control;
    if (view.pressed && MenuActionFor(*view.row, kMenuButtonA) == MenuAction::kEdit) {
        StartEdit(view);
        return;
    }
    const bool left = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) ||
                      ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true);
    const bool right = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) ||
                       ImGui::IsKeyPressed(ImGuiKey_RightArrow, true);
    if (view.focus_visible && (left || right)) {
        const int next = MenuStepInt(control.ivalue, control.lo, control.hi, control.step, right ? 1 : -1);
        if (next != control.ivalue)
            SetEvent(event, MenuEventType::kInt, view.index, MenuAction::kNone, next);
        ImGui::NavMoveRequestCancel();
    }
}

void InputText(const RowView& view, MenuEvent& event) {
    (void)event;
    if (!view.enabled || view.frozen || view.editing || view.control == nullptr) return;
    if (view.control->text == nullptr) return;
    if (view.pressed && MenuActionFor(*view.row, kMenuButtonA) == MenuAction::kEdit) StartEdit(view);
}

void InputSlot(const RowView& view, MenuEvent& event) {
    if (!view.enabled || view.frozen) return;
    if (view.activated) {
        const MenuAction action = MenuActionFor(*view.row, kMenuButtonA);
        if (action != MenuAction::kNone) SetEvent(event, MenuEventType::kAction, view.index, action);
        return;
    }
    if (view.focused && RightKeyPressed()) {
        ImGui::NavMoveRequestCancel();
        SetEvent(event, MenuEventType::kEnterPane, view.index);
    }
}

void InputBinding(const RowView& view, MenuEvent& event) {
    if (!view.enabled || view.frozen) return;
    if (view.activated) {
        const MenuAction action = MenuActionFor(*view.row, kMenuButtonA);
        if (action != MenuAction::kNone) SetEvent(event, MenuEventType::kAction, view.index, action);
        return;
    }
    if (view.focused && RightKeyPressed()) {
        ImGui::NavMoveRequestCancel();
        SetEvent(event, MenuEventType::kEnterPane, view.index);
    }
}

void InputValue(const RowView& view, MenuEvent& event) {
    (void)view;
    (void)event;
}

void RunRowInput(const RowView& view, MenuEvent& event) {
    switch (view.row->kind) {
    case MenuRowKind::kSwitch:
        InputSwitch(view, event);
        break;
    case MenuRowKind::kDropdown:
        InputDropdown(view, event);
        break;
    case MenuRowKind::kSlider:
        InputSlider(view, event);
        break;
    case MenuRowKind::kNumber:
        InputNumber(view, event);
        break;
    case MenuRowKind::kText:
        InputText(view, event);
        break;
    case MenuRowKind::kAction:
        InputAction(view, event);
        break;
    case MenuRowKind::kSlotUsed:
    case MenuRowKind::kSlotEmpty:
    case MenuRowKind::kSlotAuto:
        InputSlot(view, event);
        break;
    case MenuRowKind::kKeyBinding:
    case MenuRowKind::kPadBinding:
        InputBinding(view, event);
        break;
    case MenuRowKind::kValue:
        InputValue(view, event);
        break;
    }
}

void DrawEditField(const RowView& view, MenuEvent& event) {
    if (view.control == nullptr || view.theme == nullptr) return;
    const MenuControl& control = *view.control;
    const ImRect control_rect = ToRect(view.parts.control);
    const float width = control_rect.GetWidth();
    const float field_height = md3::kDropdownHeightPx * view.scale;
    if (!(width > 0.0f) || !(field_height > 0.0f)) return;
    const float y0 = 0.5f * (control_rect.Min.y + control_rect.Max.y) - 0.5f * field_height;
    ImGui::SetCursorScreenPos(ImVec2(control_rect.Min.x, y0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("##edit_field", ImVec2(width, field_height), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                          ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushOverrideID(view.id);
    if (view.row->kind == MenuRowKind::kNumber) {
        int value = control.ivalue;
        if (md3::NumberField(kEditFieldId, &value, control.lo, control.hi, control.step))
            SetEvent(event, MenuEventType::kInt, view.index, MenuAction::kNone, value);
    } else if (view.row->kind == MenuRowKind::kText) {
        if (control.text != nullptr && control.text_size >= 2 &&
            md3::TextField(kEditFieldId, control.text, control.text_size))
            SetEvent(event, MenuEventType::kText, view.index);
    }
    ImGui::PopID();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void DrawDropdownPopup(const RowView& view, MenuChoicesFn choices, MenuEvent& event) {
    if (choices == nullptr || view.theme == nullptr || g_list.dropdown_popup == 0) {
        ClosePopupState();
        return;
    }
    const MenuChoices items = choices(view.index);
    if (items.items == nullptr || items.count <= 0) {
        ClosePopupState();
        return;
    }
    const md3::Theme& theme = *view.theme;
    const float scale = view.scale;
    float widest = 0.0f;
    for (int i = 0; i < items.count; ++i) {
        const float width = md3::TextSize(items.items[i], theme.body_large).x;
        if (width > widest) widest = width;
    }
    const float content_w = widest + 2.0f * md3::kMenuItemPaddingPx * scale;
    const float item_height = md3::kMenuItemHeightPx * scale;
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float content_h = 2.0f * md3::kMenuVerticalPaddingPx * scale +
                            static_cast<float>(items.count) * item_height +
                            static_cast<float>(items.count > 0 ? items.count - 1 : 0) * spacing;
    const ImRect visible = md3::PageVisibleRect();
    const MenuRect popup = MenuPopupRect(ToMenuRect(view.box), ToMenuRect(visible), content_w, content_h, scale);
    const float popup_w = popup.x1 - popup.x0;
    const float popup_h = popup.y1 - popup.y0;
    if (!(popup_w > 0.0f) || !(popup_h > 0.0f)) {
        ClosePopupState();
        return;
    }
    const ImGuiID popup_id = g_list.dropdown_popup;
    const int current = (items.index >= 0 && items.index < items.count) ? items.index : 0;
    const bool cancel_pressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);

    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, md3::kMenuCornerPx * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, md3::kMenuVerticalPaddingPx * scale));
    ImGui::SetNextWindowPos(ImVec2(popup.x0, popup.y0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(popup_w, popup_h), ImGuiCond_Always);
    bool close_now = false;
    ImGui::PushOverrideID(view.id);
    if (ImGui::BeginPopup(kPopupId, ImGuiWindowFlags_NoScrollbar)) {
        const ImVec2 window_pos = ImGui::GetWindowPos();
        ImDrawList* popup_draw = ImGui::GetWindowDrawList();
        popup_draw->AddRectFilled(window_pos, ImVec2(window_pos.x + popup_w, window_pos.y + popup_h),
                                  md3::FadeColor(md3::ToImU32(theme.scheme.surface_container)),
                                  md3::kMenuCornerPx * scale);
        if (ImGui::IsWindowAppearing() && popup_h < content_h) {
            const float item_top = md3::kMenuVerticalPaddingPx * scale +
                                   static_cast<float>(current) * (item_height + spacing);
            const float item_bottom = item_top + item_height;
            if (item_bottom > popup_h) ImGui::SetScrollY(item_bottom - popup_h);
        }
        if (cancel_pressed) {
            close_now = true;
        } else {
            int chosen = items.index;
            bool closing = false;
            const bool picked = md3::ComboItems(&chosen, items.items, items.count, items.disabled,
                                                items.disabled_count, &closing, 1.0f);
            if (picked && chosen != items.index)
                SetEvent(event, MenuEventType::kChoice, view.index, MenuAction::kNone, chosen);
            if (picked) close_now = true;
        }
        if (close_now) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
    if (close_now) {
        g_list.dropdown_row = 0;
        g_list.dropdown_popup = 0;
        ClearPopupKeys();
    } else if (popup_id != 0 && !ImGui::IsPopupOpen(popup_id, ImGuiPopupFlags_None)) {
        g_list.dropdown_row = 0;
        g_list.dropdown_popup = 0;
        ClearPopupKeys();
    }
}

} // namespace

bool MenuListBusy() { return g_list.dropdown_row != 0 || g_list.edit_row != 0; }

void MenuListReset() {
    ClosePopupState();
    g_list.edit_row = 0;
    g_list.edit_pending = false;
    g_list.edit_started = false;
    g_list.edit_ended = false;
    g_list.drag_row = 0;
    g_list.previous_focus_row = 0;
    ClearPopupKeys();
}

MenuEvent MenuListDraw(MenuSelection& selection, const MenuRow* rows, const MenuControl* controls, int count,
                       float width_px, bool frozen, bool focus_selected, bool nav_cursor, MenuChoicesFn choices,
                       int* selected, MenuListFocus* focus) {
    MenuEvent event{};
    if (focus != nullptr) *focus = MenuListFocus{};
    if (selected != nullptr) *selected = -1;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (window == nullptr || context == nullptr) return event;
    if (rows == nullptr || count <= 0) {
        MenuSelectionResolve(selection, rows, count, 0, true);
        if (g_list.dropdown_row != 0) ClosePopupState();
        if (g_list.edit_row != 0) md3::CancelTextEditing();
        g_list.edit_row = 0;
        g_list.edit_pending = false;
        g_list.edit_started = false;
        g_list.edit_ended = false;
        g_list.drag_row = 0;
        g_list.previous_focus_row = 0;
        ClearPopupKeys();
        return event;
    }
    if (RowWaits(rows, count)) ImGui::NavMoveRequestCancel();

    if (g_list.dropdown_row != 0) {
        if (g_list.dropdown_popup == 0 ||
            !ImGui::IsPopupOpen(g_list.dropdown_popup, ImGuiPopupFlags_None)) {
            g_list.dropdown_row = 0;
            g_list.dropdown_popup = 0;
            ClearPopupKeys();
        } else {
            bool alive = false;
            for (int i = 0; i < count; ++i) {
                if (RowItemId(window, rows[i], i) == g_list.dropdown_row && rows[i].enabled &&
                    rows[i].kind == MenuRowKind::kDropdown) {
                    alive = true;
                    break;
                }
            }
            if (!alive) ClosePopupState();
        }
    }

    if (g_list.edit_row != 0) {
        bool alive = false;
        for (int i = 0; i < count; ++i) {
            if (RowItemId(window, rows[i], i) == g_list.edit_row && rows[i].enabled &&
                (rows[i].kind == MenuRowKind::kNumber || rows[i].kind == MenuRowKind::kText)) {
                alive = true;
                break;
            }
        }
        if (!alive) {
            md3::CancelTextEditing();
            g_list.edit_row = 0;
            g_list.edit_pending = false;
            g_list.edit_started = false;
            g_list.edit_ended = true;
        }
    }

    uint32_t nav_id = 0;
    if (context->NavWindow == window && context->NavId != 0) {
        for (int i = 0; i < count; ++i) {
            if (RowItemId(window, rows[i], i) == context->NavId) {
                nav_id = MenuRowId(rows[i].key);
                break;
            }
        }
    }
    const int selected_index = MenuSelectionResolve(selection, rows, count, nav_id, frozen);
    if (selected != nullptr) *selected = selected_index;

    bool focus_gone = false;
    if (g_list.previous_focus_row != 0) {
        bool present = false;
        for (int i = 0; i < count; ++i) {
            if (RowItemId(window, rows[i], i) == g_list.previous_focus_row) {
                present = true;
                break;
            }
        }
        focus_gone = !present;
    }
    const bool restore_focus = focus_selected || focus_gone || g_list.edit_ended;
    g_list.edit_ended = false;

    const md3::Theme& theme = md3::CurrentTheme();
    const float scale = SafeScale(theme);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float x0 = origin.x;
    const float width = std::max(0.0f, width_px);
    ImGuiID focused_row_id = 0;

    float y = origin.y;
    bool first_group = true;
    int group_start = 0;
    while (group_start < count) {
        int group_end = group_start;
        while (group_end + 1 < count && rows[group_end + 1].group == nullptr) ++group_end;
        if (!first_group) y += kGroupGap * scale;
        const char* group_label = rows[group_start].group;
        if (group_label != nullptr) {
            const ImVec2 label_size = md3::TextSize(group_label, theme.label_large, theme.medium_font);
            md3::DrawTextAt(group_label, ImVec2(x0 + kGroupLabelInset * scale, y), theme.label_large,
                            md3::ToImU32(theme.scheme.primary), 1.0f, theme.medium_font);
            y += label_size.y + kGroupLabelGap * scale;
        }

        for (int j = group_start; j <= group_end; ++j) {
            if (j > group_start) y += kRowGap * scale;
            const MenuRow& row = rows[j];
            const MenuControl& control = controls != nullptr ? controls[j] : kDefaultControl;
            const RowGeometry geometry = LayoutRow(row, x0, y, width, scale, theme);
            RowView view{};
            view.index = j;
            view.id = RowItemId(window, row, j);
            view.box = geometry.box;
            view.parts = geometry.parts;
            view.row = &row;
            view.control = &control;
            view.theme = &theme;
            view.scale = scale;
            view.label_height = geometry.label_height;
            view.enabled = row.enabled;
            view.selected = j == selected_index;
            view.frozen = frozen;
            view.editing = g_list.edit_row == view.id && (g_list.edit_pending || g_list.edit_started);
            view.first_in_group = j == group_start;
            view.last_in_group = j == group_end;

            ImGui::SetCursorScreenPos(ImVec2(geometry.box.Min.x, geometry.box.Min.y));
            ImGui::ItemSize(geometry.box.GetSize());
            ImGui::ItemAdd(geometry.box, view.id);
            if (restore_focus && j == selected_index)
                FocusRow(window, view.id, geometry.box, nav_cursor);
            bool hovered = false;
            bool held = false;
            const bool pressed = ImGui::ButtonBehavior(geometry.box, view.id, &hovered, &held);
            const bool focused = ImGui::IsItemFocused();
            view.hovered = hovered;
            view.held = held;
            view.pressed = pressed;
            view.activated = pressed && (context->ActiveIdSource == ImGuiInputSource_Keyboard ||
                                         context->ActiveIdSource == ImGuiInputSource_Gamepad);
            view.focused = focused;
            view.focus_visible = focused && context->NavCursorVisible;
            md3::ItemState state{};
            state.hovered = view.hovered;
            state.held = view.held;
            state.pressed = view.pressed;
            state.focused = view.focused;
            state.focus_visible = view.focus_visible;

            if (focused) {
                focused_row_id = view.id;
                if (focus != nullptr) {
                    focus->id = view.id;
                    focus->box = geometry.box;
                    focus->first = j == 0;
                    focus->last = j == count - 1;
                }
            }

            RunRowInput(view, event);

            const float select_t = md3::Tween(view.id ^ kSelectSalt, view.selected ? 1.0f : 0.0f,
                                              md3::kDurationShortMs, md3::kCurveStandard);
            const ImU32 role_surface = md3::ToImU32(theme.scheme.surface_container);
            const ImU32 role_selected_bg = md3::ToImU32(theme.scheme.secondary_container);
            const ImU32 role_on_surface = md3::ToImU32(theme.scheme.on_surface);
            const ImU32 role_on_selected = md3::ToImU32(theme.scheme.on_secondary_container);
            const ImU32 background = md3::StateLayer(role_surface, role_selected_bg, select_t);
            const ImU32 content_role = md3::StateLayer(role_on_surface, role_on_selected, select_t);
            const float alpha = view.enabled ? 1.0f : md3::kDisabledAlpha;
            const float top_radius = (view.first_in_group ? kGroupCorner : kRowCorner) * scale;
            const float bottom_radius = (view.last_in_group ? kGroupCorner : kRowCorner) * scale;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            FillRoundedRect(draw, geometry.box, top_radius, bottom_radius, md3::FadeColor(background));
            const float layer_alpha = md3::TweenLayerAlpha(view.id, state);
            if (layer_alpha > 0.0f) {
                const ImU32 layer_color = md3::StateLayerOver(
                    view.selected ? role_on_selected : role_on_surface, layer_alpha);
                FillRoundedRect(draw, geometry.box, top_radius, bottom_radius, md3::FadeColor(layer_color));
            }
            DrawRowLabel(view, content_role, alpha);
            DrawRowContent(view, content_role, alpha);
            if (view.editing) {
                DrawEditField(view, event);
                const bool still = md3::TextEditing();
                if (g_list.edit_pending) {
                    g_list.edit_pending = false;
                    if (still) {
                        g_list.edit_started = true;
                    } else {
                        g_list.edit_row = 0;
                        g_list.edit_started = false;
                        g_list.edit_ended = true;
                    }
                } else if (g_list.edit_started && !still) {
                    g_list.edit_row = 0;
                    g_list.edit_started = false;
                    g_list.edit_ended = true;
                }
            }
            if (view.row->kind == MenuRowKind::kDropdown && g_list.dropdown_row == view.id)
                DrawDropdownPopup(view, choices, event);
            y += geometry.height;
        }
        group_start = group_end + 1;
        first_group = false;
    }

    if (count > 0) {
        ImGui::SetCursorScreenPos(ImVec2(x0, y));
        ImGui::Dummy(ImVec2(width, kListBottomPad * scale));
    }
    g_list.previous_focus_row = focused_row_id;
    if (g_list.dropdown_popup != 0 && ImGui::IsPopupOpen(g_list.dropdown_popup, ImGuiPopupFlags_None))
        SetPopupKeys(g_list.dropdown_popup);
    return event;
}

} // namespace menu
