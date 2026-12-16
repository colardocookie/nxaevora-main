// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The engine menu row model (src/nx/gpu/vk/menu_rows.cpp). Every expected
// value comes from the decisions of the engine menu brief.

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "nx/gpu/vk/menu_rows.h"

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

bool CheckIndex(const char* name, int got, int expected) {
    if (got != expected) {
        std::printf("FAIL %s: got %d, expected %d\n", name, got, expected);
        return false;
    }
    return true;
}

bool RectIs(const char* name, const menu::MenuRect& got, float x0, float y0, float x1, float y1) {
    return Near(name, got.x0, x0) && Near(name, got.y0, y0) && Near(name, got.x1, x1) &&
           Near(name, got.y1, y1);
}

bool IdCases() {
    if (!Check(menu::MenuRowId("a") == 0xE40C292Cu, "FNV-1a of a")) return false;
    if (!Check(menu::MenuRowId(nullptr) == 0, "NULL key has ID 0")) return false;
    if (!Check(menu::MenuRowId("") == 0, "empty key has ID 0")) return false;
    if (!Check(menu::MenuRowId("fps_limit") != menu::MenuRowId("slot-3"),
               "fps_limit and slot-3 differ")) {
        return false;
    }
    const menu::MenuRow row{};
    if (!Check(row.key == nullptr && row.group == nullptr && row.label == nullptr &&
                   row.kind == menu::MenuRowKind::kValue && row.enabled && !row.waiting &&
                   !row.restart && row.value == nullptr && row.setting == nullptr && row.arg == 0 &&
                   row.possible == 0 && row.icon == 0,
               "MenuRow defaults")) {
        return false;
    }
    return true;
}

menu::MenuRow Row(const char* key) {
    menu::MenuRow row{};
    row.key = key;
    return row;
}

bool SelectionCases() {
    const menu::MenuRow abcd[4] = {Row("a"), Row("b"), Row("c"), Row("d")};
    menu::MenuSelection sel{};

    if (!CheckIndex("first call gives a", menu::MenuSelectionResolve(sel, abcd, 4, 0, false), 0)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("a"), "first selection id is a")) return false;
    if (!Check(sel.order.size() == 4, "last order has four ids")) return false;

    if (!CheckIndex("nav c selects c",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("c"), false), 2)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("c"), "selected id is c")) return false;

    const menu::MenuRow reordered[4] = {abcd[2], abcd[0], abcd[1], abcd[3]};
    if (!CheckIndex("same key at a new place stays c",
                    menu::MenuSelectionResolve(sel, reordered, 4, 0, false), 0)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("c"), "reordered selection id is c")) return false;

    if (!CheckIndex("nav b selects b",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("b"), false), 1)) {
        return false;
    }
    const menu::MenuRow without_b[3] = {abcd[0], abcd[2], abcd[3]};
    if (!CheckIndex("remove b gives a", menu::MenuSelectionResolve(sel, without_b, 3, 0, false),
                    0)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("a"), "remove b selects a")) return false;

    if (!CheckIndex("nav d selects d",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("d"), false), 3)) {
        return false;
    }
    const menu::MenuRow without_cd[2] = {abcd[0], abcd[1]};
    if (!CheckIndex("remove c and d gives b",
                    menu::MenuSelectionResolve(sel, without_cd, 2, 0, false), 1)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("b"), "remove c and d selects b")) return false;

    if (!CheckIndex("nav a selects a",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("a"), false), 0)) {
        return false;
    }
    const menu::MenuRow without_a[3] = {abcd[1], abcd[2], abcd[3]};
    if (!CheckIndex("remove a gives b",
                    menu::MenuSelectionResolve(sel, without_a, 3, 0, false), 0)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("b"), "remove a selects b")) return false;

    sel.id = menu::MenuRowId("zzz");
    sel.order.clear();
    if (!CheckIndex("empty last order gives row 0",
                    menu::MenuSelectionResolve(sel, without_cd, 2, 0, false), 0)) {
        return false;
    }

    sel.id = menu::MenuRowId("c");
    sel.order.push_back(sel.id);
    if (!CheckIndex("empty list gives -1", menu::MenuSelectionResolve(sel, abcd, 0, 0, false),
                    -1)) {
        return false;
    }
    if (!Check(sel.id == 0 && sel.order.empty(), "empty list clears state")) return false;
    sel.id = menu::MenuRowId("c");
    sel.order.push_back(sel.id);
    if (!CheckIndex("NULL rows gives -1", menu::MenuSelectionResolve(sel, nullptr, 4, 0, false),
                    -1)) {
        return false;
    }
    if (!Check(sel.id == 0 && sel.order.empty(), "NULL rows clears state")) return false;
    if (!CheckIndex("next call gives row 0", menu::MenuSelectionResolve(sel, abcd, 4, 0, false),
                    0)) {
        return false;
    }

    if (!CheckIndex("nav c before frozen",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("c"), false), 2)) {
        return false;
    }
    if (!CheckIndex("frozen nav d stays c",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("d"), true), 2)) {
        return false;
    }
    const menu::MenuRow without_c[3] = {abcd[0], abcd[1], abcd[3]};
    if (!CheckIndex("frozen remove c gives b",
                    menu::MenuSelectionResolve(sel, without_c, 3, menu::MenuRowId("d"), true),
                    1)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("b"), "frozen remove c selects b")) return false;

    if (!CheckIndex("nav c again",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("c"), false), 2)) {
        return false;
    }
    if (!CheckIndex("unknown nav changes nothing",
                    menu::MenuSelectionResolve(sel, abcd, 4, 0x12345678u, false), 2)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("c"), "unknown nav keeps c")) return false;

    menu::MenuRow disabled[3] = {abcd[0], abcd[1], abcd[2]};
    disabled[1].enabled = false;
    if (!CheckIndex("disabled row can be selected",
                    menu::MenuSelectionResolve(sel, disabled, 3, menu::MenuRowId("b"), false),
                    1)) {
        return false;
    }

    if (!CheckIndex("nav d before two removals",
                    menu::MenuSelectionResolve(sel, abcd, 4, menu::MenuRowId("d"), false), 3)) {
        return false;
    }
    const menu::MenuRow without_d[3] = {abcd[0], abcd[1], abcd[2]};
    if (!CheckIndex("first removal gives c",
                    menu::MenuSelectionResolve(sel, without_d, 3, 0, false), 2)) {
        return false;
    }
    if (!CheckIndex("second removal gives b",
                    menu::MenuSelectionResolve(sel, without_cd, 2, 0, false), 1)) {
        return false;
    }

    // The order c a b d comes after a b c d, and only the newer one has c before a.
    if (!CheckIndex("full list before the new order",
                    menu::MenuSelectionResolve(sel, abcd, 4, 0, false), 1)) {
        return false;
    }
    if (!CheckIndex("nav a in the new order",
                    menu::MenuSelectionResolve(sel, reordered, 4, menu::MenuRowId("a"), false),
                    1)) {
        return false;
    }
    const menu::MenuRow bcd[3] = {abcd[1], abcd[2], abcd[3]};
    if (!CheckIndex("removal uses the newest order",
                    menu::MenuSelectionResolve(sel, bcd, 3, 0, false), 1)) {
        return false;
    }

    const menu::MenuRow duplicate[3] = {Row("x"), Row("x"), Row("b")};
    menu::MenuSelectionReset(sel);
    if (menu::MenuSelectionResolve(sel, duplicate, 3, menu::MenuRowId("b"), false) != 2) {
        return false;
    }
    const menu::MenuRow duplicate_only[2] = {duplicate[0], duplicate[1]};
    if (!CheckIndex("duplicate key uses the first",
                    menu::MenuSelectionResolve(sel, duplicate_only, 2, 0, false), 0)) {
        return false;
    }

    const menu::MenuRow with_null[3] = {Row(nullptr), Row("b"), Row("a")};
    menu::MenuSelectionReset(sel);
    if (!CheckIndex("NULL key is never selected",
                    menu::MenuSelectionResolve(sel, with_null, 3, 0, false), 1)) {
        return false;
    }
    if (!Check(sel.id == menu::MenuRowId("b"), "NULL key skips to b")) return false;

    const menu::MenuRow no_ids[2] = {Row(nullptr), Row("")};
    if (!CheckIndex("no row with an id gives -1",
                    menu::MenuSelectionResolve(sel, no_ids, 2, 0, false), -1)) {
        return false;
    }
    if (!Check(sel.id == 0 && sel.order.empty(), "no id clears state")) return false;

    sel.id = 123;
    sel.order.push_back(123);
    menu::MenuSelectionReset(sel);
    if (!Check(sel.id == 0 && sel.order.empty(), "selection reset clears both")) return false;
    return true;
}

bool CheckAction(const char* name, const menu::MenuRowAction& got, menu::MenuAction action,
                 bool possible) {
    if (!Check(got.action == action, name)) return false;
    if (!Check(got.possible == possible, name)) return false;
    return true;
}

bool CheckActionSet(const char* name, menu::MenuRowKind kind, unsigned possible,
                    menu::MenuAction a, bool a_possible, menu::MenuAction x, bool x_possible,
                    menu::MenuAction y, bool y_possible) {
    menu::MenuRow row{};
    row.kind = kind;
    row.possible = possible;
    const menu::MenuRowActions got = menu::MenuActionsOf(row);
    if (!CheckAction(name, got.button[menu::kMenuButtonA], a, a_possible)) return false;
    if (!CheckAction(name, got.button[menu::kMenuButtonX], x, x_possible)) return false;
    if (!CheckAction(name, got.button[menu::kMenuButtonY], y, y_possible)) return false;
    if (!Check(menu::MenuActionFor(row, menu::kMenuButtonA) ==
                   (a_possible ? a : menu::MenuAction::kNone),
               name)) {
        return false;
    }
    if (!Check(menu::MenuActionFor(row, menu::kMenuButtonX) ==
                   (x_possible ? x : menu::MenuAction::kNone),
               name)) {
        return false;
    }
    if (!Check(menu::MenuActionFor(row, menu::kMenuButtonY) ==
                   (y_possible ? y : menu::MenuAction::kNone),
               name)) {
        return false;
    }
    return true;
}

bool ActionCases() {
    using menu::MenuAction;
    using menu::MenuRowKind;

    if (!Check(menu::MenuActionBit(MenuAction::kNone) == 0, "action bit of none is 0")) {
        return false;
    }
    const MenuAction all_actions[] = {
        MenuAction::kToggle,  MenuAction::kOpen, MenuAction::kEdit,    MenuAction::kRun,
        MenuAction::kLoad,    MenuAction::kSave, MenuAction::kDelete,  MenuAction::kBind,
        MenuAction::kUnbind,  MenuAction::kDefault, MenuAction::kClear,
    };
    unsigned all = 0;
    for (MenuAction action : all_actions) {
        const unsigned bit = menu::MenuActionBit(action);
        if (!Check(bit != 0 && (bit & (bit - 1)) == 0 && (all & bit) == 0,
                   "action bit is one unique bit")) {
            return false;
        }
        all |= bit;
    }

    if (!CheckActionSet("switch actions", MenuRowKind::kSwitch, all, MenuAction::kToggle, true,
                        MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("dropdown actions", MenuRowKind::kDropdown, all, MenuAction::kOpen, true,
                        MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("number actions", MenuRowKind::kNumber, all, MenuAction::kEdit, true,
                        MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("text actions", MenuRowKind::kText, all, MenuAction::kEdit, true,
                        MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("action row actions", MenuRowKind::kAction, all, MenuAction::kRun, true,
                        MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("slider actions", MenuRowKind::kSlider, all, MenuAction::kNone, false,
                        MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("value actions", MenuRowKind::kValue, all, MenuAction::kNone, false,
                        MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("slot used actions", MenuRowKind::kSlotUsed, all, MenuAction::kLoad,
                        true, MenuAction::kSave, true, MenuAction::kDelete, true)) {
        return false;
    }
    if (!CheckActionSet("slot empty actions", MenuRowKind::kSlotEmpty, all, MenuAction::kSave,
                        true, MenuAction::kNone, false, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("slot auto actions", MenuRowKind::kSlotAuto, all, MenuAction::kLoad,
                        true, MenuAction::kNone, false, MenuAction::kDelete, true)) {
        return false;
    }
    if (!CheckActionSet("key binding actions", MenuRowKind::kKeyBinding, all, MenuAction::kBind,
                        true, MenuAction::kUnbind, true, MenuAction::kDefault, true)) {
        return false;
    }
    if (!CheckActionSet("pad binding actions", MenuRowKind::kPadBinding, all, MenuAction::kBind,
                        true, MenuAction::kClear, true, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("pad binding bind and clear", MenuRowKind::kPadBinding, 128u | 1024u,
                        MenuAction::kBind, true, MenuAction::kClear, true, MenuAction::kNone, false)) {
        return false;
    }
    if (!CheckActionSet("pad binding bind only", MenuRowKind::kPadBinding, 128u, MenuAction::kBind,
                        true, MenuAction::kClear, false, MenuAction::kNone, false)) {
        return false;
    }

    const MenuRowKind slots_and_bindings[] = {
        MenuRowKind::kSlotUsed, MenuRowKind::kSlotEmpty, MenuRowKind::kSlotAuto,
        MenuRowKind::kKeyBinding, MenuRowKind::kPadBinding,
    };
    for (MenuRowKind kind : slots_and_bindings) {
        menu::MenuRow row{};
        row.kind = kind;
        const menu::MenuRowActions got = menu::MenuActionsOf(row);
        for (int i = 0; i < menu::kMenuButtonCount; ++i) {
            if (!Check(!got.button[i].possible, "possible 0 gives impossible action")) return false;
            if (!Check(menu::MenuActionFor(row, static_cast<menu::MenuButton>(i)) ==
                           MenuAction::kNone,
                       "possible 0 gives MenuActionFor none")) {
                return false;
            }
        }
        if (kind == MenuRowKind::kSlotUsed &&
            !Check(got.button[menu::kMenuButtonA].action == MenuAction::kLoad &&
                       got.button[menu::kMenuButtonX].action == MenuAction::kSave &&
                       got.button[menu::kMenuButtonY].action == MenuAction::kDelete,
                   "slot used actions stay with possible 0")) {
            return false;
        }
        if (kind == MenuRowKind::kSlotEmpty &&
            !Check(got.button[menu::kMenuButtonA].action == MenuAction::kSave &&
                       got.button[menu::kMenuButtonX].action == MenuAction::kNone &&
                       got.button[menu::kMenuButtonY].action == MenuAction::kNone,
                   "slot empty actions stay with possible 0")) {
            return false;
        }
        if (kind == MenuRowKind::kSlotAuto &&
            !Check(got.button[menu::kMenuButtonA].action == MenuAction::kLoad &&
                       got.button[menu::kMenuButtonX].action == MenuAction::kNone &&
                       got.button[menu::kMenuButtonY].action == MenuAction::kDelete,
                   "slot auto actions stay with possible 0")) {
            return false;
        }
        if (kind == MenuRowKind::kKeyBinding &&
            !Check(got.button[menu::kMenuButtonA].action == MenuAction::kBind &&
                       got.button[menu::kMenuButtonX].action == MenuAction::kUnbind &&
                       got.button[menu::kMenuButtonY].action == MenuAction::kDefault,
                   "key binding actions stay with possible 0")) {
            return false;
        }
        if (kind == MenuRowKind::kPadBinding &&
            !Check(got.button[menu::kMenuButtonA].action == MenuAction::kBind &&
                       got.button[menu::kMenuButtonX].action == MenuAction::kClear &&
                       got.button[menu::kMenuButtonY].action == MenuAction::kNone,
                   "pad binding actions stay with possible 0")) {
            return false;
        }
    }

    const unsigned save_delete =
        menu::MenuActionBit(MenuAction::kSave) | menu::MenuActionBit(MenuAction::kDelete);
    if (!CheckActionSet("slot used without load", MenuRowKind::kSlotUsed, save_delete,
                        MenuAction::kLoad, false, MenuAction::kSave, true, MenuAction::kDelete,
                        true)) {
        return false;
    }
    if (!CheckActionSet("slot empty all bits has no delete", MenuRowKind::kSlotEmpty, all,
                        MenuAction::kSave, true, MenuAction::kNone, false, MenuAction::kNone,
                        false)) {
        return false;
    }

    const MenuRowKind every_kind[] = {
        MenuRowKind::kSwitch,   MenuRowKind::kDropdown, MenuRowKind::kSlider,
        MenuRowKind::kNumber,   MenuRowKind::kText,     MenuRowKind::kAction,
        MenuRowKind::kSlotUsed, MenuRowKind::kSlotEmpty, MenuRowKind::kSlotAuto,
        MenuRowKind::kKeyBinding, MenuRowKind::kPadBinding, MenuRowKind::kValue,
    };
    for (MenuRowKind kind : every_kind) {
        menu::MenuRow row{};
        row.kind = kind;
        row.enabled = false;
        row.possible = all;
        const menu::MenuRowActions got = menu::MenuActionsOf(row);
        for (int i = 0; i < menu::kMenuButtonCount; ++i) {
            if (!Check(got.button[i].action == MenuAction::kNone && !got.button[i].possible,
                       "disabled row gives no action")) {
                return false;
            }
            if (!Check(menu::MenuActionFor(row, static_cast<menu::MenuButton>(i)) ==
                           MenuAction::kNone,
                       "disabled row MenuActionFor gives none")) {
                return false;
            }
        }
    }

    menu::MenuRow row{};
    row.kind = MenuRowKind::kSwitch;
    if (!Check(menu::MenuActionFor(row, static_cast<menu::MenuButton>(-1)) == MenuAction::kNone,
               "button below range gives none")) {
        return false;
    }
    if (!Check(menu::MenuActionFor(row, menu::kMenuButtonCount) == MenuAction::kNone,
               "button above range gives none")) {
        return false;
    }
    return true;
}

bool WaitingActionCases() {
    using menu::MenuAction;
    using menu::MenuRowKind;
    const MenuRowKind binding_kinds[] = {MenuRowKind::kKeyBinding, MenuRowKind::kPadBinding};
    const unsigned possible_masks[] = {0u, 0xFFFFFFFFu};
    for (MenuRowKind kind : binding_kinds) {
        menu::MenuRow row{};
        row.kind = kind;
        row.waiting = true;
        for (unsigned possible : possible_masks) {
            row.possible = possible;
            const menu::MenuRowActions got = menu::MenuActionsOf(row);
            if (!CheckAction("waiting binding A cancel possible", got.button[menu::kMenuButtonA],
                             MenuAction::kCancel, true))
                return false;
            if (!CheckAction("waiting binding X none", got.button[menu::kMenuButtonX],
                             MenuAction::kNone, false))
                return false;
            if (!CheckAction("waiting binding Y none", got.button[menu::kMenuButtonY],
                             MenuAction::kNone, false))
                return false;
            if (!Check(menu::MenuActionFor(row, menu::kMenuButtonA) == MenuAction::kCancel,
                       "waiting binding A action"))
                return false;
            if (!Check(menu::MenuActionFor(row, menu::kMenuButtonX) == MenuAction::kNone &&
                           menu::MenuActionFor(row, menu::kMenuButtonY) == MenuAction::kNone,
                       "waiting binding X and Y actions"))
                return false;
        }
        row.possible = 0;
        if (!Check(menu::MenuRowCanEnterPane(row), "waiting binding enters the pane")) return false;
        row.enabled = false;
        row.possible = 0xFFFFFFFFu;
        const menu::MenuRowActions got = menu::MenuActionsOf(row);
        for (int i = 0; i < menu::kMenuButtonCount; ++i) {
            if (!CheckAction("disabled waiting binding has no action", got.button[i],
                             MenuAction::kNone, false))
                return false;
        }
    }
    {
        menu::MenuRow row{};
        row.kind = MenuRowKind::kSlotUsed;
        row.waiting = true;
        row.possible = 0xFFFFFFFFu;
        const menu::MenuRowActions got = menu::MenuActionsOf(row);
        if (!CheckAction("slot used with waiting A load", got.button[menu::kMenuButtonA],
                         MenuAction::kLoad, true))
            return false;
        if (!CheckAction("slot used with waiting X save", got.button[menu::kMenuButtonX],
                         MenuAction::kSave, true))
            return false;
        if (!CheckAction("slot used with waiting Y delete", got.button[menu::kMenuButtonY],
                         MenuAction::kDelete, true))
            return false;
    }
    return true;
}

bool ActionLabelCases() {
    using menu::MenuAction;
    if (!Check(menu::MenuActionLabel(MenuAction::kCancel) != nullptr &&
                   std::strcmp(menu::MenuActionLabel(MenuAction::kCancel), "Cancel") == 0,
               "cancel action label"))
        return false;
    if (!Check(menu::MenuActionLabel(MenuAction::kResetAll) == nullptr, "reset all has no label"))
        return false;
    if (!Check(menu::MenuActionBit(MenuAction::kToggle) == 1u, "toggle action bit is 1")) return false;
    if (!Check(menu::MenuActionBit(MenuAction::kClear) == 1024u, "clear action bit is 1024")) return false;
    if (!Check(menu::MenuActionBit(MenuAction::kCancel) == 2048u, "cancel action bit is 2048")) return false;
    if (!Check(menu::MenuActionBit(MenuAction::kResetAll) == 4096u, "reset all action bit is 4096"))
        return false;
    return true;
}

struct RowCase {
    const char* name;
    menu::MenuRowKind kind;
    float value_w;
    menu::MenuRect label;
    menu::MenuRect value;
    menu::MenuRect control;
    menu::MenuRect icon;
    menu::MenuRect thumb;
};

const RowCase kRowCases[] = {
    {"switch",
     menu::MenuRowKind::kSwitch,
     0.0f,
     {272.0f, 100.0f, 780.0f, 152.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {792.0f, 110.0f, 844.0f, 142.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"dropdown",
     menu::MenuRowKind::kDropdown,
     100.0f,
     {272.0f, 100.0f, 704.0f, 152.0f},
     {716.0f, 100.0f, 816.0f, 152.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {820.0f, 114.0f, 844.0f, 138.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"slider",
     menu::MenuRowKind::kSlider,
     30.0f,
     {272.0f, 100.0f, 572.0f, 152.0f},
     {796.0f, 100.0f, 844.0f, 152.0f},
     {584.0f, 118.0f, 784.0f, 134.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"number",
     menu::MenuRowKind::kNumber,
     100.0f,
     {272.0f, 100.0f, 592.0f, 152.0f},
     {722.0f, 100.0f, 822.0f, 152.0f},
     {604.0f, 100.0f, 844.0f, 152.0f},
     {826.0f, 117.0f, 844.0f, 135.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"text",
     menu::MenuRowKind::kText,
     100.0f,
     {272.0f, 100.0f, 592.0f, 152.0f},
     {722.0f, 100.0f, 822.0f, 152.0f},
     {604.0f, 100.0f, 844.0f, 152.0f},
     {826.0f, 117.0f, 844.0f, 135.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"action",
     menu::MenuRowKind::kAction,
     0.0f,
     {272.0f, 100.0f, 808.0f, 152.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {820.0f, 114.0f, 844.0f, 138.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"key binding",
     menu::MenuRowKind::kKeyBinding,
     40.0f,
     {272.0f, 100.0f, 768.0f, 152.0f},
     {792.0f, 100.0f, 832.0f, 152.0f},
     {780.0f, 110.0f, 844.0f, 142.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"pad binding",
     menu::MenuRowKind::kPadBinding,
     40.0f,
     {272.0f, 100.0f, 768.0f, 152.0f},
     {792.0f, 100.0f, 832.0f, 152.0f},
     {780.0f, 110.0f, 844.0f, 142.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"value",
     menu::MenuRowKind::kValue,
     100.0f,
     {272.0f, 100.0f, 732.0f, 152.0f},
     {744.0f, 100.0f, 844.0f, 152.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f}},
    {"slot used",
     menu::MenuRowKind::kSlotUsed,
     100.0f,
     {356.0f, 104.0f, 844.0f, 128.0f},
     {356.0f, 128.0f, 844.0f, 148.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {264.0f, 103.5f, 344.0f, 148.5f}},
    {"slot empty",
     menu::MenuRowKind::kSlotEmpty,
     100.0f,
     {356.0f, 104.0f, 844.0f, 128.0f},
     {356.0f, 128.0f, 844.0f, 148.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {264.0f, 103.5f, 344.0f, 148.5f}},
    {"slot auto",
     menu::MenuRowKind::kSlotAuto,
     100.0f,
     {356.0f, 104.0f, 844.0f, 128.0f},
     {356.0f, 128.0f, 844.0f, 148.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {844.0f, 126.0f, 844.0f, 126.0f},
     {264.0f, 103.5f, 344.0f, 148.5f}},
};

bool CheckParts(const char* name, const menu::MenuRowParts& got, const RowCase& expect) {
    if (!RectIs(name, got.label, expect.label.x0, expect.label.y0, expect.label.x1,
                expect.label.y1)) {
        return false;
    }
    if (!RectIs(name, got.value, expect.value.x0, expect.value.y0, expect.value.x1,
                expect.value.y1)) {
        return false;
    }
    if (!RectIs(name, got.control, expect.control.x0, expect.control.y0, expect.control.x1,
                expect.control.y1)) {
        return false;
    }
    if (!RectIs(name, got.icon, expect.icon.x0, expect.icon.y0, expect.icon.x1, expect.icon.y1)) {
        return false;
    }
    if (!RectIs(name, got.thumb, expect.thumb.x0, expect.thumb.y0, expect.thumb.x1,
                expect.thumb.y1)) {
        return false;
    }
    return true;
}

bool RowPartsCases() {
    const menu::MenuRect row{256.0f, 100.0f, 860.0f, 152.0f};
    for (const RowCase& test : kRowCases) {
        const menu::MenuRowParts got =
            menu::MenuRowLayout(test.kind, row, test.value_w, false, 1.0f);
        if (!CheckParts(test.name, got, test)) return false;
    }

    const menu::MenuRowParts restart =
        menu::MenuRowLayout(menu::MenuRowKind::kSwitch, row, 0.0f, true, 1.0f);
    if (!RectIs("switch restart label", restart.label, 272.0f, 100.0f, 750.0f, 152.0f)) {
        return false;
    }
    if (!RectIs("switch restart control", restart.control, 792.0f, 110.0f, 844.0f, 142.0f)) {
        return false;
    }

    const menu::MenuRowParts long_value =
        menu::MenuRowLayout(menu::MenuRowKind::kDropdown, row, 1000.0f, false, 1.0f);
    if (!RectIs("dropdown long value", long_value.value, 500.8f, 100.0f, 816.0f, 152.0f)) {
        return false;
    }

    const menu::MenuRect narrow{104.0f, 0.0f, 344.0f, 52.0f};
    const menu::MenuRowParts narrow_slider =
        menu::MenuRowLayout(menu::MenuRowKind::kSlider, narrow, 30.0f, false, 1.0f);
    if (!RectIs("narrow slider value", narrow_slider.value, 280.0f, 0.0f, 328.0f, 52.0f)) {
        return false;
    }
    if (!RectIs("narrow slider track", narrow_slider.control, 203.2f, 18.0f, 268.0f, 34.0f)) {
        return false;
    }
    if (!RectIs("narrow slider label", narrow_slider.label, 120.0f, 0.0f, 191.2f, 52.0f)) {
        return false;
    }
    const menu::MenuRowParts narrow_text =
        menu::MenuRowLayout(menu::MenuRowKind::kText, narrow, 100.0f, false, 1.0f);
    if (!RectIs("narrow text control", narrow_text.control, 203.2f, 0.0f, 328.0f, 52.0f)) {
        return false;
    }
    return true;
}

bool MinHeightCases() {
    struct KindHeight {
        menu::MenuRowKind kind;
        float height;
    };
    const KindHeight cases[] = {
        {menu::MenuRowKind::kSwitch, 52.0f},    {menu::MenuRowKind::kDropdown, 52.0f},
        {menu::MenuRowKind::kSlider, 52.0f},    {menu::MenuRowKind::kNumber, 52.0f},
        {menu::MenuRowKind::kText, 52.0f},      {menu::MenuRowKind::kAction, 52.0f},
        {menu::MenuRowKind::kSlotUsed, 61.0f},  {menu::MenuRowKind::kSlotEmpty, 61.0f},
        {menu::MenuRowKind::kSlotAuto, 61.0f},  {menu::MenuRowKind::kKeyBinding, 52.0f},
        {menu::MenuRowKind::kPadBinding, 52.0f}, {menu::MenuRowKind::kValue, 52.0f},
    };
    for (const KindHeight& c : cases) {
        if (!Near("row min height", menu::MenuRowMinHeight(c.kind), c.height)) return false;
    }
    return true;
}

bool SlotLayoutCases() {
    const menu::MenuRowKind kinds[] = {menu::MenuRowKind::kSlotUsed, menu::MenuRowKind::kSlotEmpty,
                                       menu::MenuRowKind::kSlotAuto};
    const menu::MenuRect row{0.0f, 0.0f, 604.0f, 61.0f};
    const float widths[] = {0.0f, 400.0f};
    for (menu::MenuRowKind kind : kinds) {
        for (float value_w : widths) {
            const menu::MenuRowParts got = menu::MenuRowLayout(kind, row, value_w, false, 1.0f);
            if (!RectIs("slot thumb", got.thumb, 8.0f, 8.0f, 88.0f, 53.0f)) return false;
            if (!RectIs("slot label", got.label, 100.0f, 8.5f, 588.0f, 32.5f)) return false;
            if (!RectIs("slot value", got.value, 100.0f, 32.5f, 588.0f, 52.5f)) return false;
        }
        const menu::MenuRect scaled_row{0.0f, 0.0f, 906.0f, 91.5f};
        const menu::MenuRowParts scaled =
            menu::MenuRowLayout(kind, scaled_row, 0.0f, false, 1.5f);
        if (!RectIs("scaled slot thumb", scaled.thumb, 12.0f, 12.0f, 132.0f, 79.5f)) {
            return false;
        }
        if (!RectIs("scaled slot label", scaled.label, 150.0f, 12.75f, 882.0f, 48.75f)) {
            return false;
        }
        if (!RectIs("scaled slot value", scaled.value, 150.0f, 48.75f, 882.0f, 78.75f)) {
            return false;
        }
        const menu::MenuRowParts plain = menu::MenuRowLayout(kind, row, 0.0f, false, 1.0f);
        const menu::MenuRowParts restart = menu::MenuRowLayout(kind, row, 0.0f, true, 1.0f);
        const menu::MenuRowParts value_plain =
            menu::MenuRowLayout(menu::MenuRowKind::kValue, row, 0.0f, false, 1.0f);
        const menu::MenuRowParts value_restart =
            menu::MenuRowLayout(menu::MenuRowKind::kValue, row, 0.0f, true, 1.0f);
        if (!Near("slot restart label change", plain.label.x1 - restart.label.x1,
                  value_plain.label.x1 - value_restart.label.x1)) {
            return false;
        }
        if (!RectIs("slot restart label", restart.label, 100.0f, 8.5f, 558.0f, 32.5f)) {
            return false;
        }
        if (!RectIs("slot restart value", restart.value, plain.value.x0, plain.value.y0,
                    plain.value.x1, plain.value.y1)) {
            return false;
        }
    }
    const menu::MenuRect narrow{0.0f, 0.0f, 60.0f, 61.0f};
    for (menu::MenuRowKind kind : kinds) {
        const menu::MenuRowParts got = menu::MenuRowLayout(kind, narrow, 0.0f, false, 1.0f);
        const menu::MenuRect parts[] = {got.label, got.value, got.control, got.icon, got.thumb};
        for (const menu::MenuRect& part : parts) {
            if (!Check(part.x1 <= 44.0f, "narrow slot part ends at the right inner edge")) {
                return false;
            }
            if (!Check(part.x1 >= part.x0, "narrow slot part has no negative size")) return false;
        }
    }
    return true;
}

bool ValueWidthCases() {
    const menu::MenuRect row{256.3f, 100.0f, 1000.0f, 152.0f};
    const menu::MenuRowKind kinds[] = {menu::MenuRowKind::kDropdown, menu::MenuRowKind::kValue};
    const float scales[] = {1.0f, 1.5f};
    for (menu::MenuRowKind kind : kinds) {
        for (float scale : scales) {
            const menu::MenuRowParts got =
                menu::MenuRowLayout(kind, row, 37.3f, false, scale);
            const float width = got.value.x1 - got.value.x0;
            if (!Check(width >= 37.3f, "value part is not narrower than its text")) return false;
            if (!Near("value part width rounds up to 38", width, 38.0)) return false;
        }
    }
    return true;
}

bool ScaleCases() {
    const menu::MenuRect row{256.0f, 100.0f, 860.0f, 152.0f};
    const menu::MenuRect scaled_row{384.0f, 150.0f, 1290.0f, 228.0f};
    for (const RowCase& test : kRowCases) {
        const menu::MenuRowParts got =
            menu::MenuRowLayout(test.kind, scaled_row, test.value_w * 1.5f, false, 1.5f);
        RowCase scaled = test;
        scaled.label = {test.label.x0 * 1.5f, test.label.y0 * 1.5f, test.label.x1 * 1.5f,
                        test.label.y1 * 1.5f};
        scaled.value = {test.value.x0 * 1.5f, test.value.y0 * 1.5f, test.value.x1 * 1.5f,
                        test.value.y1 * 1.5f};
        scaled.control = {test.control.x0 * 1.5f, test.control.y0 * 1.5f, test.control.x1 * 1.5f,
                          test.control.y1 * 1.5f};
        scaled.icon = {test.icon.x0 * 1.5f, test.icon.y0 * 1.5f, test.icon.x1 * 1.5f,
                       test.icon.y1 * 1.5f};
        scaled.thumb = {test.thumb.x0 * 1.5f, test.thumb.y0 * 1.5f, test.thumb.x1 * 1.5f,
                        test.thumb.y1 * 1.5f};
        if (!CheckParts("scale 1.5", got, scaled)) return false;

        const float bad_scales[] = {0.0f, -1.0f, std::nanf(""),
                                    std::numeric_limits<float>::infinity()};
        for (float scale : bad_scales) {
            const menu::MenuRowParts bad =
                menu::MenuRowLayout(test.kind, row, test.value_w, false, scale);
            if (!CheckParts("bad scale equals 1", bad, test)) return false;
        }
    }
    return true;
}

bool PartFits(const menu::MenuRect& part, const menu::MenuRect& row) {
    if (!Check(part.x1 >= part.x0 && part.y1 >= part.y0, "narrow part has no negative size")) {
        return false;
    }
    if (!Check(part.x0 >= row.x0 && part.x1 <= row.x1, "narrow part stays inside the row")) {
        return false;
    }
    return true;
}

bool NarrowCases() {
    const int widths[] = {0, 20, 40, 60};
    for (int width : widths) {
        const menu::MenuRect row{100.0f, 100.0f, 100.0f + static_cast<float>(width), 152.0f};
        for (const RowCase& test : kRowCases) {
            const menu::MenuRowParts got =
                menu::MenuRowLayout(test.kind, row, 100.0f, false, 1.0f);
            if (!PartFits(got.label, row)) return false;
            if (!PartFits(got.value, row)) return false;
            if (!PartFits(got.control, row)) return false;
            if (!PartFits(got.icon, row)) return false;
            if (!PartFits(got.thumb, row)) return false;
        }
    }
    return true;
}

bool SliderCases() {
    const menu::MenuRect track{584.0f, 118.0f, 784.0f, 134.0f};
    if (!Check(menu::MenuSliderHit(track, 584.0f, 126.0f, 1.0f), "hit left end")) return false;
    if (!Check(menu::MenuSliderHit(track, 784.0f, 126.0f, 1.0f), "hit right end")) return false;
    if (!Check(!menu::MenuSliderHit(track, 583.0f, 126.0f, 1.0f), "miss left of track")) {
        return false;
    }
    if (!Check(!menu::MenuSliderHit(track, 785.0f, 126.0f, 1.0f), "miss right of track")) {
        return false;
    }
    if (!Check(menu::MenuSliderHit(track, 684.0f, 110.0f, 1.0f), "hit handle top")) return false;
    if (!Check(menu::MenuSliderHit(track, 684.0f, 142.0f, 1.0f), "hit handle bottom")) {
        return false;
    }
    if (!Check(!menu::MenuSliderHit(track, 684.0f, 109.0f, 1.0f), "miss above handle")) {
        return false;
    }
    if (!Check(!menu::MenuSliderHit(track, 684.0f, 143.0f, 1.0f), "miss below handle")) {
        return false;
    }
    if (!Check(!menu::MenuSliderHit(track, 300.0f, 126.0f, 1.0f), "label point misses track")) {
        return false;
    }
    const menu::MenuRect flat{584.0f, 118.0f, 584.0f, 134.0f};
    if (!Check(!menu::MenuSliderHit(flat, 584.0f, 126.0f, 1.0f), "no width track misses")) {
        return false;
    }

    if (!Near("fraction at x0", menu::MenuSliderFraction(track, 584.0f), 0.0)) return false;
    if (!Near("fraction at mid", menu::MenuSliderFraction(track, 684.0f), 0.5)) return false;
    if (!Near("fraction at x1", menu::MenuSliderFraction(track, 784.0f), 1.0)) return false;
    if (!Near("fraction clamps low", menu::MenuSliderFraction(track, 500.0f), 0.0)) return false;
    if (!Near("fraction clamps high", menu::MenuSliderFraction(track, 900.0f), 1.0)) return false;
    if (!Near("fraction no width", menu::MenuSliderFraction(flat, 600.0f), 0.0)) return false;
    if (!Near("fraction NaN", menu::MenuSliderFraction(track, std::nanf("")), 0.0)) return false;

    if (!Check(menu::MenuSliderInt(0.0f, 0, 10, 1) == 0, "int 0 -> 0")) return false;
    if (!Check(menu::MenuSliderInt(0.5f, 0, 10, 1) == 5, "int 0.5 -> 5")) return false;
    if (!Check(menu::MenuSliderInt(1.0f, 0, 10, 1) == 10, "int 1 -> 10")) return false;
    if (!Check(menu::MenuSliderInt(0.3f, 0, 10, 4) == 4, "int step 4 at 0.3 -> 4")) return false;
    if (!Check(menu::MenuSliderInt(0.7f, 0, 10, 4) == 8, "int step 4 at 0.7 -> 8")) return false;
    if (!Check(menu::MenuSliderInt(1.0f, 0, 10, 4) == 10, "int step 4 at 1 -> 10")) return false;
    if (!Check(menu::MenuSliderInt(0.0f, INT_MIN, INT_MAX, 1) == INT_MIN,
               "int range low end is exact")) {
        return false;
    }
    if (!Check(menu::MenuSliderInt(1.0f, INT_MIN, INT_MAX, 1) == INT_MAX,
               "int range high end is exact")) {
        return false;
    }
    if (!Check(menu::MenuSliderInt(0.5f, 0, 10, 0) == 5, "int step 0 counts as 1")) return false;
    if (!Check(menu::MenuSliderInt(0.5f, 5, 5, 1) == 5, "int hi <= lo gives lo")) return false;

    if (!Near("float at 0", menu::MenuSliderFloat(0.0f, 0.5f, 2.5f), 0.5)) return false;
    if (!Near("float at 0.5", menu::MenuSliderFloat(0.5f, 0.5f, 2.5f), 1.5)) return false;
    if (!Near("float at 1", menu::MenuSliderFloat(1.0f, 0.5f, 2.5f), 2.5)) return false;
    if (!Near("float clamps low", menu::MenuSliderFloat(-0.5f, 0.5f, 2.5f), 0.5)) return false;
    if (!Near("float clamps high", menu::MenuSliderFloat(1.5f, 0.5f, 2.5f), 2.5)) return false;
    if (!Near("float NaN is 0", menu::MenuSliderFloat(std::nanf(""), 0.5f, 2.5f), 0.5)) {
        return false;
    }
    return true;
}

bool PopupCases() {
    const menu::MenuRect window{0.0f, 0.0f, 1280.0f, 720.0f};
    const menu::MenuRect row{256.0f, 100.0f, 860.0f, 152.0f};

    const menu::MenuRect below = menu::MenuPopupRect(row, window, 300.0f, 200.0f, 1.0f);
    if (!RectIs("popup below", below, 560.0f, 156.0f, 860.0f, 356.0f)) return false;

    const menu::MenuRect slight =
        menu::MenuPopupRect(row, window, 100.0f, 200.0f, 1.0f);
    if (!RectIs("popup min width", slight, 640.0f, 156.0f, 860.0f, 356.0f)) return false;

    const menu::MenuRect upper_row{256.0f, 600.0f, 860.0f, 652.0f};
    const menu::MenuRect above = menu::MenuPopupRect(upper_row, window, 300.0f, 200.0f, 1.0f);
    if (!RectIs("popup above", above, 560.0f, 396.0f, 860.0f, 596.0f)) return false;

    const menu::MenuRect tall_below = menu::MenuPopupRect(row, window, 300.0f, 700.0f, 1.0f);
    if (!RectIs("popup tall below", tall_below, 560.0f, 156.0f, 860.0f, 720.0f)) return false;

    const menu::MenuRect tall_above =
        menu::MenuPopupRect(upper_row, window, 300.0f, 700.0f, 1.0f);
    if (!RectIs("popup tall above", tall_above, 560.0f, 0.0f, 860.0f, 596.0f)) return false;

    const menu::MenuRect left_row{0.0f, 100.0f, 100.0f, 152.0f};
    const menu::MenuRect moved_left = menu::MenuPopupRect(left_row, window, 300.0f, 200.0f, 1.0f);
    if (!RectIs("popup moved inside left", moved_left, 0.0f, 156.0f, 300.0f, 356.0f)) {
        return false;
    }

    const menu::MenuRect wide = menu::MenuPopupRect(row, window, 2000.0f, 200.0f, 1.0f);
    if (!RectIs("popup limited to window", wide, 0.0f, 156.0f, 1280.0f, 356.0f)) return false;
    return true;
}

struct HintCase {
    menu::MenuHintKey key;
    const char* label;
};

bool CheckBar(const char* name, const menu::MenuRow* row, menu::MenuBarMode mode,
              const HintCase* want, int want_count) {
    menu::MenuHint got[menu::kMenuHintMax]{};
    const int count = menu::MenuBarHints(row, mode, got);
    if (!CheckIndex(name, count, want_count)) return false;
    for (int i = 0; i < count; ++i) {
        if (!Check(got[i].key == want[i].key, name)) return false;
        if (!Check(got[i].label != nullptr && want[i].label != nullptr &&
                       std::strcmp(got[i].label, want[i].label) == 0,
                   name)) {
            return false;
        }
    }
    return true;
}

bool BackTargetCases() {
    using menu::MenuBackTarget;
    // Bit 0 popup, bit 1 edit, bit 2 capture, bit 3 pane; the first true one wins in that order.
    const MenuBackTarget want[16] = {
        MenuBackTarget::kMenu,  MenuBackTarget::kPopup, MenuBackTarget::kEdit,  MenuBackTarget::kPopup,
        MenuBackTarget::kCapture, MenuBackTarget::kPopup, MenuBackTarget::kEdit,  MenuBackTarget::kPopup,
        MenuBackTarget::kPane,  MenuBackTarget::kPopup, MenuBackTarget::kEdit,  MenuBackTarget::kPopup,
        MenuBackTarget::kCapture, MenuBackTarget::kPopup, MenuBackTarget::kEdit,  MenuBackTarget::kPopup,
    };
    for (int mask = 0; mask < 16; ++mask) {
        const bool popup = (mask & 1) != 0;
        const bool edit = (mask & 2) != 0;
        const bool capture = (mask & 4) != 0;
        const bool pane = (mask & 8) != 0;
        if (!Check(menu::MenuBackTargetOf(popup, edit, capture, pane) == want[mask],
                   "MenuBackTargetOf first true in order popup, edit, capture, pane, menu")) {
            return false;
        }
    }
    return true;
}

bool BarCases() {
    using menu::MenuBarMode;
    using menu::MenuHintKey;
    using menu::MenuRow;
    using menu::MenuRowKind;

    const unsigned all_actions =
        menu::MenuActionBit(menu::MenuAction::kToggle) | menu::MenuActionBit(menu::MenuAction::kOpen) |
        menu::MenuActionBit(menu::MenuAction::kEdit) | menu::MenuActionBit(menu::MenuAction::kRun) |
        menu::MenuActionBit(menu::MenuAction::kLoad) | menu::MenuActionBit(menu::MenuAction::kSave) |
        menu::MenuActionBit(menu::MenuAction::kDelete) | menu::MenuActionBit(menu::MenuAction::kBind) |
        menu::MenuActionBit(menu::MenuAction::kUnbind) | menu::MenuActionBit(menu::MenuAction::kDefault) |
        menu::MenuActionBit(menu::MenuAction::kClear);

    {
        MenuRow row = Row("switch");
        row.kind = MenuRowKind::kSwitch;
        const HintCase want[] = {
            {MenuHintKey::kA, "Change"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar switch", &row, MenuBarMode::kNormal, want, 3)) return false;
    }
    {
        MenuRow row = Row("dropdown");
        row.kind = MenuRowKind::kDropdown;
        const HintCase want[] = {
            {MenuHintKey::kA, "Choose"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar dropdown", &row, MenuBarMode::kNormal, want, 3)) return false;
    }
    {
        MenuRow row = Row("slider");
        row.kind = MenuRowKind::kSlider;
        const HintCase want[] = {
            {MenuHintKey::kAdjust, "Adjust"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar slider", &row, MenuBarMode::kNormal, want, 3)) return false;
    }
    {
        MenuRow row = Row("number");
        row.kind = MenuRowKind::kNumber;
        const HintCase want[] = {
            {MenuHintKey::kA, "Edit"},
            {MenuHintKey::kAdjust, "Adjust"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar number", &row, MenuBarMode::kNormal, want, 4)) return false;
    }
    {
        MenuRow row = Row("value");
        const HintCase want[] = {
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar value", &row, MenuBarMode::kNormal, want, 2)) return false;
    }
    {
        MenuRow row = Row("disabled number");
        row.kind = MenuRowKind::kNumber;
        row.enabled = false;
        const HintCase want[] = {
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar disabled number", &row, MenuBarMode::kNormal, want, 2)) return false;
    }
    {
        MenuRow row = Row("slot used");
        row.kind = MenuRowKind::kSlotUsed;
        row.possible = all_actions;
        const HintCase want[] = {
            {MenuHintKey::kA, "Load"},
            {MenuHintKey::kX, "Save"},
            {MenuHintKey::kY, "Delete"},
            {MenuHintKey::kActions, "Actions"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar slot used", &row, MenuBarMode::kNormal, want, 6)) return false;
    }
    {
        MenuRow row = Row("pad binding");
        row.kind = MenuRowKind::kPadBinding;
        row.possible = all_actions;
        const HintCase want[] = {
            {MenuHintKey::kA, "Bind"},
            {MenuHintKey::kX, "Clear"},
            {MenuHintKey::kActions, "Actions"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar pad binding", &row, MenuBarMode::kNormal, want, 5)) return false;
    }
    {
        MenuRow row = Row("waiting key binding");
        row.kind = MenuRowKind::kKeyBinding;
        row.waiting = true;
        row.possible = all_actions;
        const HintCase want[] = {
            {MenuHintKey::kA, "Cancel"},
            {MenuHintKey::kActions, "Actions"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar waiting key binding", &row, MenuBarMode::kNormal, want, 4)) return false;
    }
    {
        MenuRow row = Row("waiting pad binding");
        row.kind = MenuRowKind::kPadBinding;
        row.waiting = true;
        row.possible = all_actions;
        const HintCase want[] = {
            {MenuHintKey::kA, "Cancel"},
            {MenuHintKey::kActions, "Actions"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar waiting pad binding", &row, MenuBarMode::kNormal, want, 4)) return false;
    }
    {
        MenuRow row = Row("capture");
        row.kind = MenuRowKind::kKeyBinding;
        const HintCase want[] = {
            {MenuHintKey::kB, "Cancel"},
        };
        if (!CheckBar("bar capture binding", &row, MenuBarMode::kCapture, want, 1)) return false;
        if (!CheckBar("bar capture null", nullptr, MenuBarMode::kCapture, want, 1)) return false;
    }
    {
        MenuRow row = Row("slot save only");
        row.kind = MenuRowKind::kSlotUsed;
        row.possible = menu::MenuActionBit(menu::MenuAction::kSave);
        const HintCase want[] = {
            {MenuHintKey::kX, "Save"},
            {MenuHintKey::kActions, "Actions"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar slot save only", &row, MenuBarMode::kNormal, want, 4)) return false;
    }
    {
        MenuRow row = Row("slot empty save");
        row.kind = MenuRowKind::kSlotEmpty;
        row.possible = menu::MenuActionBit(menu::MenuAction::kSave);
        const HintCase want[] = {
            {MenuHintKey::kA, "Save"},
            {MenuHintKey::kActions, "Actions"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar slot empty save", &row, MenuBarMode::kNormal, want, 4)) return false;
    }
    {
        MenuRow row = Row("slot nothing");
        row.kind = MenuRowKind::kSlotUsed;
        row.possible = 0;
        const HintCase want[] = {
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar slot nothing", &row, MenuBarMode::kNormal, want, 2)) return false;
    }
    {
        MenuRow row = Row("pad nothing");
        row.kind = MenuRowKind::kPadBinding;
        row.possible = 0;
        const HintCase want[] = {
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar pad nothing", &row, MenuBarMode::kNormal, want, 2)) return false;
    }
    {
        MenuRow row = Row("slot disabled");
        row.kind = MenuRowKind::kSlotUsed;
        row.enabled = false;
        row.possible = all_actions;
        const HintCase want[] = {
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar slot disabled", &row, MenuBarMode::kNormal, want, 2)) return false;
    }
    {
        MenuRow row = Row("pad disabled");
        row.kind = MenuRowKind::kPadBinding;
        row.enabled = false;
        row.possible = all_actions;
        const HintCase want[] = {
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar pad disabled", &row, MenuBarMode::kNormal, want, 2)) return false;
    }
    {
        MenuRow row = Row("slot pane");
        row.kind = MenuRowKind::kSlotUsed;
        row.possible = all_actions;
        const HintCase want[] = {
            {MenuHintKey::kA, "Select"},
            {MenuHintKey::kB, "Back"},
        };
        if (!CheckBar("bar pane slot", &row, MenuBarMode::kPane, want, 2)) return false;
        if (!CheckBar("bar pane null", nullptr, MenuBarMode::kPane, want, 2)) return false;
    }
    {
        const HintCase want[] = {
            {MenuHintKey::kA, "Select"},
            {MenuHintKey::kB, "Close"},
            {MenuHintKey::kPage, "Page"},
        };
        if (!CheckBar("bar null row", nullptr, MenuBarMode::kNormal, want, 3)) return false;
    }
    {
        MenuRow row = Row("slider");
        row.kind = MenuRowKind::kSlider;
        const HintCase want[] = {
            {MenuHintKey::kA, "Choose"},
            {MenuHintKey::kB, "Cancel"},
        };
        if (!CheckBar("bar popup slider", &row, MenuBarMode::kPopup, want, 2)) return false;
        if (!CheckBar("bar popup null", nullptr, MenuBarMode::kPopup, want, 2)) return false;
    }
    {
        MenuRow row = Row("number");
        row.kind = MenuRowKind::kNumber;
        const HintCase want[] = {
            {MenuHintKey::kA, "Done"},
            {MenuHintKey::kB, "Cancel"},
        };
        if (!CheckBar("bar edit number", &row, MenuBarMode::kEdit, want, 2)) return false;
    }
    return true;
}

bool StepCases() {
    if (!CheckIndex("step int 5 up 1", menu::MenuStepInt(5, 0, 10, 1, 1), 6)) return false;
    if (!CheckIndex("step int 5 down 1", menu::MenuStepInt(5, 0, 10, 1, -1), 4)) return false;
    if (!CheckIndex("step int 10 up clamps", menu::MenuStepInt(10, 0, 10, 1, 1), 10)) return false;
    if (!CheckIndex("step int 0 down clamps", menu::MenuStepInt(0, 0, 10, 1, -1), 0)) return false;
    if (!CheckIndex("step int 9 step 4 clamps", menu::MenuStepInt(9, 0, 10, 4, 1), 10)) return false;
    if (!CheckIndex("step int step 0 counts as 1", menu::MenuStepInt(5, 0, 10, 0, 1), 6)) return false;
    if (!CheckIndex("step int 20 down clamps", menu::MenuStepInt(20, 0, 10, 1, -1), 10)) return false;
    if (!CheckIndex("step int INT_MAX up", menu::MenuStepInt(INT_MAX, INT_MIN, INT_MAX, 1, 1), INT_MAX))
        return false;
    if (!CheckIndex("step int INT_MIN down", menu::MenuStepInt(INT_MIN, INT_MIN, INT_MAX, 1, -1), INT_MIN))
        return false;

    if (!Near("step float 1.0 up", menu::MenuStepFloat(1.0f, 0.5f, 2.5f, 1), 1.02)) return false;
    if (!Near("step float 1.0 down", menu::MenuStepFloat(1.0f, 0.5f, 2.5f, -1), 0.98)) return false;
    if (!Near("step float 2.5 up clamps", menu::MenuStepFloat(2.5f, 0.5f, 2.5f, 1), 2.5)) return false;
    if (!Near("step float 0.5 down clamps", menu::MenuStepFloat(0.5f, 0.5f, 2.5f, -1), 0.5)) return false;
    if (!Near("step float minimum step 0.01", menu::MenuStepFloat(0.1f, 0.0f, 0.2f, 1), 0.11)) return false;

    if (!Near("round float 1.234", menu::MenuRoundFloat(1.234f, 0.0f, 2.0f), 1.23)) return false;
    if (!Near("round float 1.236", menu::MenuRoundFloat(1.236f, 0.0f, 2.0f), 1.24)) return false;
    if (!Near("round float clamps high", menu::MenuRoundFloat(3.0f, 0.0f, 2.0f), 2.0)) return false;
    if (!Near("round float clamps low", menu::MenuRoundFloat(-1.0f, 0.0f, 2.0f), 0.0)) return false;
    return true;
}

} // namespace

static bool PaneButtonCases() {
    struct Case {
        menu::MenuRowKind kind;
        bool buttons;
    };
    const Case cases[] = {
        {menu::MenuRowKind::kSwitch, false},     {menu::MenuRowKind::kDropdown, false},
        {menu::MenuRowKind::kSlider, false},     {menu::MenuRowKind::kNumber, false},
        {menu::MenuRowKind::kText, false},       {menu::MenuRowKind::kAction, false},
        {menu::MenuRowKind::kSlotUsed, true},    {menu::MenuRowKind::kSlotEmpty, true},
        {menu::MenuRowKind::kSlotAuto, true},    {menu::MenuRowKind::kKeyBinding, true},
        {menu::MenuRowKind::kPadBinding, true},  {menu::MenuRowKind::kValue, false},
    };
    for (const Case& c : cases) {
        menu::MenuRow row{};
        row.kind = c.kind;
        row.possible = ~0u;
        if (!Check(menu::MenuRowHasPaneButtons(c.kind) == c.buttons, "the kinds with pane buttons")) return false;
        if (!Check(menu::MenuRowCanEnterPane(row) == c.buttons, "a possible action lets the focus in")) return false;
        row.possible = 0;
        if (!Check(!menu::MenuRowCanEnterPane(row), "no possible action keeps the focus out")) return false;
        row.possible = ~0u;
        row.enabled = false;
        if (!Check(!menu::MenuRowCanEnterPane(row), "a disabled row keeps the focus out")) return false;
    }
    return true;
}

int main() {
    if (!PaneButtonCases()) return 1;
    if (!IdCases()) return 1;
    if (!SelectionCases()) return 1;
    if (!ActionCases()) return 1;
    if (!WaitingActionCases()) return 1;
    if (!ActionLabelCases()) return 1;
    if (!MinHeightCases()) return 1;
    if (!RowPartsCases()) return 1;
    if (!SlotLayoutCases()) return 1;
    if (!ValueWidthCases()) return 1;
    if (!ScaleCases()) return 1;
    if (!NarrowCases()) return 1;
    if (!SliderCases()) return 1;
    if (!PopupCases()) return 1;
    if (!BackTargetCases()) return 1;
    if (!BarCases()) return 1;
    if (!StepCases()) return 1;

    std::printf("menu_rows_test: all cases passed\n");
    return 0;
}
