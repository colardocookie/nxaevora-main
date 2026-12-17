// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The pure row model of the engine menu (menu_rows.h).

#include "nx/gpu/vk/menu_rows.h"

#include <algorithm>
#include <cmath>

namespace menu {
namespace {

constexpr uint32_t kFnvOffset = 2166136261u;
constexpr uint32_t kFnvPrime = 16777619u;

float ValidScale(float scale) {
    return (scale > 0.0f && std::isfinite(scale)) ? scale : 1.0f;
}

float ValidWidth(float width) {
    return (width > 0.0f && std::isfinite(width)) ? width : 0.0f;
}

int FindId(const std::vector<uint32_t>& ids, uint32_t id) {
    if (id == 0) return -1;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] == id) return static_cast<int>(i);
    }
    return -1;
}

int FirstId(const std::vector<uint32_t>& ids) {
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] != 0) return static_cast<int>(i);
    }
    return -1;
}

int FallbackIndex(const MenuSelection& selection, const std::vector<uint32_t>& ids) {
    if (selection.id == 0) return -1;
    int pos = -1;
    for (std::size_t i = 0; i < selection.order.size(); ++i) {
        if (selection.order[i] == selection.id) {
            pos = static_cast<int>(i);
            break;
        }
    }
    for (int j = pos; j >= 0; --j) {
        const int index = FindId(ids, selection.order[static_cast<std::size_t>(j)]);
        if (index >= 0) return index;
    }
    return -1;
}

MenuRowAction MakeAction(MenuAction action, bool possible) { return {action, possible}; }

bool HasAction(const MenuRow& row, MenuAction action) {
    return (row.possible & MenuActionBit(action)) != 0u;
}

struct LayoutMetrics {
    float left;
    float right;
    float mid_y;
    float inner;
    float limit;
    float gap;
    float in_gap;
    float mark;
};

MenuRect NormalizeRect(float x0, float y0, float x1, float y1, float left) {
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    if (x0 < left) x0 = left;
    if (x1 < x0) x1 = x0;
    return {x0, y0, x1, y1};
}

MenuRect EmptyAt(float x, float y) { return {x, y, x, y}; }

MenuRect SpanAtX1(float x1, float width, float y0, float y1, float left) {
    if (width < 0.0f) width = 0.0f;
    return NormalizeRect(x1 - width, y0, x1, y1, left);
}

MenuRect FullAtRight(const MenuRect& row, float right, float width, float left) {
    return SpanAtX1(right, width, row.y0, row.y1, left);
}

MenuRect CenteredAtRight(float right, float mid_y, float width, float height, float left) {
    if (height < 0.0f) height = 0.0f;
    const float y0 = mid_y - 0.5f * height;
    return SpanAtX1(right, width, y0, y0 + height, left);
}

MenuRect LeftOfPart(const MenuRect& anchor, float width, float gap, const MenuRect& row,
                    float left) {
    if (width < 0.0f) width = 0.0f;
    const float x1 = anchor.x0 - gap;
    return NormalizeRect(x1 - width, row.y0, x1, row.y1, left);
}

void LayoutSwitch(MenuRowParts& parts, const LayoutMetrics& m, float s) {
    const float width = std::min(kMenuSwitchW * s, m.inner);
    parts.control = CenteredAtRight(m.right, m.mid_y, width, kMenuSwitchH * s, m.left);
}

void LayoutDropdown(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m, float s,
                    float value_w) {
    const float icon_w = std::min(kMenuIconSize * s, m.inner);
    parts.icon = CenteredAtRight(m.right, m.mid_y, icon_w, kMenuIconSize * s, m.left);
    const float cap = std::max(0.0f, m.limit - kMenuIconSize * s - m.in_gap);
    const float value_width = std::min(value_w, cap);
    parts.value = LeftOfPart(parts.icon, value_width, m.in_gap, row, m.left);
}

void LayoutSlider(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m, float s,
                  float value_w) {
    const float value_cap =
        std::max(0.0f, m.limit - m.gap - kMenuTrackMinW * s);
    const float value_width =
        std::min(std::max(kMenuSliderValueMinW * s, value_w), value_cap);
    parts.value = FullAtRight(row, m.right, value_width, m.left);
    const float track_cap = std::max(0.0f, m.limit - m.gap - value_width);
    const float track_width = std::min(kMenuTrackW * s, track_cap);
    const float track_h = kMenuTrackH * s;
    parts.control = SpanAtX1(parts.value.x0 - m.gap, track_width,
                             m.mid_y - 0.5f * track_h, m.mid_y + 0.5f * track_h, m.left);
}

void LayoutEdit(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m, float s,
                float value_w) {
    // The control box counts for the label even when no edit is open, so the
    // label does not move when the edit starts.
    const float icon_w = std::min(kMenuEditIconSize * s, m.inner);
    parts.icon = CenteredAtRight(m.right, m.mid_y, icon_w, kMenuEditIconSize * s, m.left);
    const float cap = std::max(0.0f, m.limit - kMenuEditIconSize * s - m.in_gap);
    const float value_width = std::min(value_w, cap);
    parts.value = LeftOfPart(parts.icon, value_width, m.in_gap, row, m.left);
    const float control_width = std::max(0.0f, std::min(kMenuEditFieldW * s, m.limit));
    parts.control = FullAtRight(row, m.right, control_width, m.left);
}

void LayoutAction(MenuRowParts& parts, const LayoutMetrics& m, float s) {
    const float icon_w = std::min(kMenuIconSize * s, m.inner);
    parts.icon = CenteredAtRight(m.right, m.mid_y, icon_w, kMenuIconSize * s, m.left);
}

void LayoutBinding(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m, float s,
                   float value_w) {
    const float pad = kMenuChipPad * s;
    const float chip_cap = std::max(0.0f, std::min(value_w + 2.0f * pad, m.limit));
    parts.control = CenteredAtRight(m.right, m.mid_y, chip_cap, kMenuChipH * s, m.left);
    float x0 = parts.control.x0 + pad;
    float x1 = parts.control.x1 - pad;
    if (x0 > parts.control.x1) x0 = parts.control.x1;
    if (x1 < x0) x1 = x0;
    parts.value = NormalizeRect(x0, row.y0, x1, row.y1, m.left);
}

void LayoutValue(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m,
                 float value_w) {
    const float value_width = std::min(value_w, m.limit);
    parts.value = FullAtRight(row, m.right, value_width, m.left);
}

bool IsSlotKind(MenuRowKind kind) {
    return kind == MenuRowKind::kSlotUsed || kind == MenuRowKind::kSlotEmpty ||
           kind == MenuRowKind::kSlotAuto;
}

void LayoutSlot(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m, float s,
                bool restart) {
    const float thumb_x0 = std::min(row.x0 + kMenuSlotThumbInset * s, m.right);
    const float thumb_x1 = std::min(thumb_x0 + kMenuSlotThumbW * s, m.right);
    const float thumb_y0 = m.mid_y - 0.5f * kMenuSlotThumbH * s;
    const float thumb_y1 = thumb_y0 + kMenuSlotThumbH * s;
    parts.thumb = NormalizeRect(thumb_x0, thumb_y0, thumb_x1, thumb_y1, row.x0);
    const float text_x0 = std::min(parts.thumb.x1 + kMenuSlotTextGap * s, m.right);
    const float block_y0 = m.mid_y - 0.5f * (kMenuSlotLabelH + kMenuSlotValueH) * s;
    const float label_y1 = block_y0 + kMenuSlotLabelH * s;
    float label_x1 = m.right;
    if (restart) label_x1 -= m.gap + m.mark;
    parts.label = NormalizeRect(text_x0, block_y0, label_x1, label_y1, m.left);
    parts.value = NormalizeRect(text_x0, label_y1, m.right, label_y1 + kMenuSlotValueH * s,
                                m.left);
}

void LayoutRowParts(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m, float s,
                    MenuRowKind kind, float value_w, bool restart) {
    switch (kind) {
    case MenuRowKind::kSwitch:
        LayoutSwitch(parts, m, s);
        break;
    case MenuRowKind::kDropdown:
        LayoutDropdown(parts, row, m, s, value_w);
        break;
    case MenuRowKind::kSlider:
        LayoutSlider(parts, row, m, s, value_w);
        break;
    case MenuRowKind::kNumber:
    case MenuRowKind::kText:
        LayoutEdit(parts, row, m, s, value_w);
        break;
    case MenuRowKind::kAction:
        LayoutAction(parts, m, s);
        break;
    case MenuRowKind::kKeyBinding:
    case MenuRowKind::kPadBinding:
        LayoutBinding(parts, row, m, s, value_w);
        break;
    case MenuRowKind::kSlotUsed:
    case MenuRowKind::kSlotEmpty:
    case MenuRowKind::kSlotAuto:
        LayoutSlot(parts, row, m, s, restart);
        break;
    case MenuRowKind::kValue:
        LayoutValue(parts, row, m, value_w);
        break;
    }
}

void LayoutLabel(MenuRowParts& parts, const MenuRect& row, const LayoutMetrics& m, bool restart) {
    float min_x0 = std::min(parts.value.x0, std::min(parts.control.x0, parts.icon.x0));
    float x1 = min_x0 - m.gap;
    if (restart) x1 -= m.gap + m.mark;
    if (x1 < m.left) x1 = m.left;
    parts.label = NormalizeRect(m.left, row.y0, x1, row.y1, m.left);
}

} // namespace

uint32_t MenuRowId(const char* key) {
    if (key == nullptr || key[0] == '\0') return 0;
    uint32_t hash = kFnvOffset;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(key); *p != 0; ++p) {
        hash ^= static_cast<uint32_t>(*p);
        hash *= kFnvPrime;
    }
    return hash == 0 ? 1u : hash;
}

void MenuSelectionReset(MenuSelection& selection) {
    selection.id = 0;
    selection.order.clear();
}

int MenuSelectionResolve(MenuSelection& selection, const MenuRow* rows, int count, uint32_t nav_id,
                         bool frozen) {
    if (rows == nullptr || count <= 0) {
        MenuSelectionReset(selection);
        return -1;
    }

    std::vector<uint32_t> ids(static_cast<std::size_t>(count));
    std::vector<uint32_t> order;
    order.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        ids[static_cast<std::size_t>(i)] = MenuRowId(rows[i].key);
        if (ids[static_cast<std::size_t>(i)] != 0) order.push_back(ids[static_cast<std::size_t>(i)]);
    }

    int selected = -1;
    if (!frozen && nav_id != 0) selected = FindId(ids, nav_id);
    if (selected < 0 && selection.id != 0) selected = FindId(ids, selection.id);
    if (selected < 0) selected = FallbackIndex(selection, ids);
    if (selected < 0) selected = FirstId(ids);

    selection.id = selected >= 0 ? ids[static_cast<std::size_t>(selected)] : 0;
    selection.order.swap(order);
    return selected;
}

MenuRowActions MenuActionsOf(const MenuRow& row) {
    MenuRowActions result{};
    if (!row.enabled) return result;
    if (row.waiting && (row.kind == MenuRowKind::kKeyBinding || row.kind == MenuRowKind::kPadBinding)) {
        result.button[kMenuButtonA] = MakeAction(MenuAction::kCancel, true);
        return result;
    }

    switch (row.kind) {
    case MenuRowKind::kSwitch:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kToggle, true);
        break;
    case MenuRowKind::kDropdown:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kOpen, true);
        break;
    case MenuRowKind::kNumber:
    case MenuRowKind::kText:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kEdit, true);
        break;
    case MenuRowKind::kAction:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kRun, true);
        break;
    case MenuRowKind::kSlider:
    case MenuRowKind::kValue:
        break;
    case MenuRowKind::kSlotUsed:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kLoad, HasAction(row, MenuAction::kLoad));
        result.button[kMenuButtonX] = MakeAction(MenuAction::kSave, HasAction(row, MenuAction::kSave));
        result.button[kMenuButtonY] =
            MakeAction(MenuAction::kDelete, HasAction(row, MenuAction::kDelete));
        break;
    case MenuRowKind::kSlotEmpty:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kSave, HasAction(row, MenuAction::kSave));
        break;
    case MenuRowKind::kSlotAuto:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kLoad, HasAction(row, MenuAction::kLoad));
        result.button[kMenuButtonY] =
            MakeAction(MenuAction::kDelete, HasAction(row, MenuAction::kDelete));
        break;
    case MenuRowKind::kKeyBinding:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kBind, HasAction(row, MenuAction::kBind));
        result.button[kMenuButtonX] =
            MakeAction(MenuAction::kUnbind, HasAction(row, MenuAction::kUnbind));
        result.button[kMenuButtonY] =
            MakeAction(MenuAction::kDefault, HasAction(row, MenuAction::kDefault));
        break;
    case MenuRowKind::kPadBinding:
        result.button[kMenuButtonA] = MakeAction(MenuAction::kBind, HasAction(row, MenuAction::kBind));
        result.button[kMenuButtonX] =
            MakeAction(MenuAction::kClear, HasAction(row, MenuAction::kClear));
        break;
    }
    return result;
}

MenuAction MenuActionFor(const MenuRow& row, MenuButton button) {
    if (static_cast<int>(button) < 0 || button >= kMenuButtonCount) return MenuAction::kNone;
    const MenuRowActions actions = MenuActionsOf(row);
    const MenuRowAction& entry = actions.button[button];
    return entry.possible ? entry.action : MenuAction::kNone;
}

const char* MenuActionLabel(MenuAction action) {
    switch (action) {
    case MenuAction::kNone: return nullptr;
    case MenuAction::kToggle: return "Change";
    case MenuAction::kOpen: return "Choose";
    case MenuAction::kEdit: return "Edit";
    case MenuAction::kRun: return "Select";
    case MenuAction::kLoad: return "Load";
    case MenuAction::kSave: return "Save";
    case MenuAction::kDelete: return "Delete";
    case MenuAction::kBind: return "Bind";
    case MenuAction::kUnbind: return "None";
    case MenuAction::kDefault: return "Default";
    case MenuAction::kClear: return "Clear";
    case MenuAction::kCancel: return "Cancel";
    case MenuAction::kResetAll: return nullptr;
    }
    return nullptr;
}

MenuBackTarget MenuBackTargetOf(bool popup, bool edit, bool capture, bool pane) {
    if (popup) return MenuBackTarget::kPopup;
    if (edit) return MenuBackTarget::kEdit;
    if (capture) return MenuBackTarget::kCapture;
    if (pane) return MenuBackTarget::kPane;
    return MenuBackTarget::kMenu;
}

bool MenuRowHasPaneButtons(MenuRowKind kind) {
    return kind == MenuRowKind::kSlotUsed || kind == MenuRowKind::kSlotEmpty ||
           kind == MenuRowKind::kSlotAuto || kind == MenuRowKind::kKeyBinding ||
           kind == MenuRowKind::kPadBinding;
}

bool MenuRowCanEnterPane(const MenuRow& row) {
    if (!MenuRowHasPaneButtons(row.kind)) return false;
    const MenuRowActions actions = MenuActionsOf(row);
    for (int i = 0; i < kMenuButtonCount; ++i)
        if (actions.button[i].action != MenuAction::kNone && actions.button[i].possible) return true;
    return false;
}

int MenuBarHints(const MenuRow* row, MenuBarMode mode, MenuHint out[kMenuHintMax]) {
    if (out == nullptr) return 0;
    int count = 0;
    switch (mode) {
    case MenuBarMode::kPopup:
        out[count++] = {MenuHintKey::kA, "Choose"};
        out[count++] = {MenuHintKey::kB, "Cancel"};
        return count;
    case MenuBarMode::kEdit:
        out[count++] = {MenuHintKey::kA, "Done"};
        out[count++] = {MenuHintKey::kB, "Cancel"};
        return count;
    case MenuBarMode::kCapture:
        out[count++] = {MenuHintKey::kB, "Cancel"};
        return count;
    case MenuBarMode::kPane:
        out[count++] = {MenuHintKey::kA, "Select"};
        out[count++] = {MenuHintKey::kB, "Back"};
        return count;
    case MenuBarMode::kNormal:
        if (row == nullptr) {
            out[count++] = {MenuHintKey::kA, "Select"};
            out[count++] = {MenuHintKey::kB, "Close"};
            out[count++] = {MenuHintKey::kPage, "Page"};
            return count;
        }
        {
            const MenuAction a = MenuActionFor(*row, kMenuButtonA);
            if (a != MenuAction::kNone) out[count++] = {MenuHintKey::kA, MenuActionLabel(a)};
        }
        {
            const MenuAction x = MenuActionFor(*row, kMenuButtonX);
            if (x != MenuAction::kNone) out[count++] = {MenuHintKey::kX, MenuActionLabel(x)};
        }
        {
            const MenuAction y = MenuActionFor(*row, kMenuButtonY);
            if (y != MenuAction::kNone) out[count++] = {MenuHintKey::kY, MenuActionLabel(y)};
        }
        if (MenuRowCanEnterPane(*row))
            out[count++] = {MenuHintKey::kActions, "Actions"};
        if (row->enabled && (row->kind == MenuRowKind::kSlider || row->kind == MenuRowKind::kNumber))
            out[count++] = {MenuHintKey::kAdjust, "Adjust"};
        out[count++] = {MenuHintKey::kB, "Close"};
        out[count++] = {MenuHintKey::kPage, "Page"};
        return count;
    }
    return 0;
}

MenuRowParts MenuRowLayout(MenuRowKind kind, const MenuRect& row, float value_w, bool restart,
                           float scale) {
    const float s = ValidScale(scale);
    const float pad = kMenuRowPad * s;
    LayoutMetrics m{};
    m.left = row.x0 + pad;
    m.right = row.x1 - pad;
    if (m.right < m.left) {
        m.left = 0.5f * (row.x0 + row.x1);
        m.right = m.left;
    }
    m.mid_y = 0.5f * (row.y0 + row.y1);
    m.inner = std::max(0.0f, m.right - m.left);
    m.limit = kMenuRightShare * m.inner;
    m.gap = kMenuPartGap * s;
    m.in_gap = kMenuInnerGap * s;
    m.mark = kMenuMarkSize * s;

    MenuRowParts parts{};
    parts.value = EmptyAt(m.right, m.mid_y);
    parts.control = EmptyAt(m.right, m.mid_y);
    parts.icon = EmptyAt(m.right, m.mid_y);
    parts.thumb = EmptyAt(m.right, m.mid_y);
    LayoutRowParts(parts, row, m, s, kind, std::ceil(ValidWidth(value_w)), restart);
    if (!IsSlotKind(kind)) LayoutLabel(parts, row, m, restart);
    return parts;
}

float MenuRowMinHeight(MenuRowKind kind) {
    switch (kind) {
    case MenuRowKind::kSlotUsed:
    case MenuRowKind::kSlotEmpty:
    case MenuRowKind::kSlotAuto:
        return kMenuSlotRowMinHeight;
    case MenuRowKind::kSwitch:
    case MenuRowKind::kDropdown:
    case MenuRowKind::kSlider:
    case MenuRowKind::kNumber:
    case MenuRowKind::kText:
    case MenuRowKind::kAction:
    case MenuRowKind::kKeyBinding:
    case MenuRowKind::kPadBinding:
    case MenuRowKind::kValue:
        return kMenuRowMinHeight;
    }
    return kMenuRowMinHeight;
}

bool MenuSliderHit(const MenuRect& track, float x, float y, float scale) {
    if (!(track.x1 > track.x0)) return false;
    const float s = ValidScale(scale);
    if (std::isnan(x) || std::isnan(y)) return false;
    const float mid_y = 0.5f * (track.y0 + track.y1);
    const float half = 0.5f * kMenuHandleH * s;
    return x >= track.x0 && x <= track.x1 && y >= mid_y - half && y <= mid_y + half;
}

float MenuSliderFraction(const MenuRect& track, float x) {
    if (!(track.x1 > track.x0)) return 0.0f;
    if (std::isnan(x)) return 0.0f;
    const float fraction = (x - track.x0) / (track.x1 - track.x0);
    if (!(fraction > 0.0f)) return 0.0f;
    if (fraction > 1.0f) return 1.0f;
    return fraction;
}

int MenuSliderInt(float fraction, int lo, int hi, int step) {
    if (hi <= lo) return lo;
    if (fraction >= 1.0f) return hi;
    if (!(fraction > 0.0f)) fraction = 0.0f;
    const int64_t step64 = step <= 0 ? 1 : static_cast<int64_t>(step);
    const int64_t lo64 = static_cast<int64_t>(lo);
    const int64_t hi64 = static_cast<int64_t>(hi);
    const double scaled = static_cast<double>(fraction) * static_cast<double>(hi64 - lo64) /
                          static_cast<double>(step64);
    const int64_t steps = static_cast<int64_t>(std::llround(scaled));
    int64_t value = lo64 + steps * step64;
    if (value > hi64) value = hi64;
    if (value < lo64) value = lo64;
    return static_cast<int>(value);
}

float MenuSliderFloat(float fraction, float lo, float hi) {
    if (hi <= lo) return lo;
    if (fraction >= 1.0f) return hi;
    if (!(fraction > 0.0f)) fraction = 0.0f;
    if (fraction == 0.0f) return lo;
    return lo + fraction * (hi - lo);
}

int MenuStepInt(int value, int lo, int hi, int step, int direction) {
    if (hi <= lo) return lo;
    const int64_t step64 = step < 1 ? 1 : static_cast<int64_t>(step);
    const int64_t lo64 = static_cast<int64_t>(lo);
    const int64_t hi64 = static_cast<int64_t>(hi);
    int64_t next = static_cast<int64_t>(value);
    if (direction > 0)
        next += step64;
    else if (direction < 0)
        next -= step64;
    if (next > hi64) next = hi64;
    if (next < lo64) next = lo64;
    return static_cast<int>(next);
}

float MenuRoundFloat(float value, float lo, float hi) {
    if (!(hi >= lo)) return lo;
    if (std::isnan(value)) return lo;
    const float rounded = static_cast<float>(std::round(static_cast<double>(value) * 100.0) / 100.0);
    if (rounded < lo) return lo;
    if (rounded > hi) return hi;
    return rounded;
}

float MenuStepFloat(float value, float lo, float hi, int direction) {
    if (!(hi >= lo)) return lo;
    double step = (static_cast<double>(hi) - static_cast<double>(lo)) / 100.0;
    if (step < 0.01) step = 0.01;
    double next = static_cast<double>(value);
    if (direction > 0)
        next += step;
    else if (direction < 0)
        next -= step;
    return MenuRoundFloat(static_cast<float>(next), lo, hi);
}

MenuRect MenuPopupRect(const MenuRect& row, const MenuRect& window, float content_w,
                       float content_h, float scale) {
    const float s = ValidScale(scale);
    const float need_w = ValidWidth(content_w);
    const float need_h = ValidWidth(content_h);
    const float win_w = std::max(0.0f, window.x1 - window.x0);
    float width = std::max(kMenuPopupW * s, need_w);
    if (width > win_w) width = win_w;
    if (width < 0.0f) width = 0.0f;

    float x0 = row.x1 - width;
    float x1 = row.x1;
    if (x0 < window.x0) {
        x0 = window.x0;
        x1 = x0 + width;
    }
    if (x1 > window.x1) {
        x1 = window.x1;
        x0 = x1 - width;
    }

    const float gap = kMenuPopupGap * s;
    const float space_below = window.y1 - (row.y1 + gap);
    const float space_above = (row.y0 - gap) - window.y0;
    const bool fits_below = need_h <= space_below;
    const bool fits_above = need_h <= space_above;
    const bool below = fits_below || (!fits_above && space_below >= space_above);

    float y0 = 0.0f;
    float y1 = 0.0f;
    if (below) {
        const float height = fits_below ? need_h : std::max(0.0f, space_below);
        y0 = std::min(row.y1 + gap, window.y1);
        y1 = std::min(y0 + height, window.y1);
    } else {
        const float height = fits_above ? need_h : std::max(0.0f, space_above);
        y1 = std::max(row.y0 - gap, window.y0);
        y0 = std::max(y1 - height, window.y0);
    }
    return {x0, y0, x1, y1};
}

} // namespace menu
