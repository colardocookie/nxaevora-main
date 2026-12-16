// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The Game page of the engine menu (engine_menu_game.h). The card's labels, the play time, the title ID formats and
// the save states' texts are pure; the page builds its rows, pane, dialogs and requests on the thread that draws the
// menu.

#include "nx/gpu/vk/engine_menu_game.h"

#include <cstdio>
#include <cstring>

namespace {

const char* const kRowLabels[ENGINE_MENU_GAME_ROW_COUNT] = {
    "Title", "Version", "Title ID", "Content", "Play time", "Build",
};

// 1000000000 nanoseconds in a second, 60 seconds in a minute and 60 minutes in an hour.
constexpr uint64_t kNanosecondsPerSecond = 1000000000ull;
constexpr uint64_t kSecondsPerMinute = 60ull;
constexpr uint64_t kMinutesPerHour = 60ull;
constexpr uint64_t kSecondsPerHour = kSecondsPerMinute * kMinutesPerHour;

// The texts of the save states and their dialogs, as the mockup has them.
const char* const kSlotAutoName = "Auto";
const char* const kLoadBodyFirst = "The game goes back to that point.";
const char* const kLoadBodyBackup = "The Auto slot first keeps the current game.";
const char* const kSlotEmptyValue = "Empty";
const char* const kSlotCannotLoadValue = "Cannot be loaded";
// The Material Symbols codepoints of the slot row icons (md3_widgets.h icon::kImage, kAdd and kImageNotSupported).
constexpr uint32_t kSlotIconImage = 0xE3F4u;
constexpr uint32_t kSlotIconAdd = 0xE145u;
constexpr uint32_t kSlotIconImageNotSupported = 0xF116u;

} // namespace

const char* EngineMenuGameRowLabel(int row) {
    if (row < 0 || row >= ENGINE_MENU_GAME_ROW_COUNT) return "";
    return kRowLabels[row];
}

void EngineMenuGamePlayTime(uint64_t ns, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    const uint64_t seconds = ns / kNanosecondsPerSecond;
    std::snprintf(out, size, "%llu:%02llu:%02llu", (unsigned long long)(seconds / kSecondsPerHour),
                  (unsigned long long)(seconds / kSecondsPerMinute % kMinutesPerHour),
                  (unsigned long long)(seconds % kSecondsPerMinute));
}

void EngineMenuGameTitleId(uint64_t id, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    std::snprintf(out, size, "%016llX", (unsigned long long)id);
}

void EngineMenuGameSlotName(int slot, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    if (slot < 0 || slot >= STATE_SLOTS_MAX) {
        out[0] = '\0';
        return;
    }
    if (slot == 0)
        std::snprintf(out, size, "%s", kSlotAutoName);
    else
        std::snprintf(out, size, "Slot %d", slot);
}

int EngineMenuGameSlotActions(int slot, const StateSlot* copy, bool load_supported) {
    int actions = slot != 0 ? ENGINE_MENU_SLOT_SAVE : 0;
    if (copy == nullptr || copy->used == 0) return actions;
    actions |= ENGINE_MENU_SLOT_DELETE;
    if (load_supported && copy->why[0] == '\0') actions |= ENGINE_MENU_SLOT_LOAD;
    return actions;
}

unsigned EngineMenuGameSlotPossible(int actions) {
    unsigned possible = 0;
    if ((actions & ENGINE_MENU_SLOT_SAVE) != 0)
        possible |= menu::MenuActionBit(menu::MenuAction::kSave);
    if ((actions & ENGINE_MENU_SLOT_LOAD) != 0)
        possible |= menu::MenuActionBit(menu::MenuAction::kLoad);
    if ((actions & ENGINE_MENU_SLOT_DELETE) != 0)
        possible |= menu::MenuActionBit(menu::MenuAction::kDelete);
    return possible;
}

menu::MenuRowKind EngineMenuGameSlotKind(int slot, const StateSlot* copy) {
    if (slot == 0) return menu::MenuRowKind::kSlotAuto;
    return copy != nullptr && copy->used != 0 ? menu::MenuRowKind::kSlotUsed : menu::MenuRowKind::kSlotEmpty;
}

void EngineMenuGameSlotValue(int slot, const StateSlot* copy, char* out, size_t size) {
    (void)slot;
    if (out == nullptr || size == 0) return;
    if (copy == nullptr || copy->used == 0) {
        std::snprintf(out, size, "%s", kSlotEmptyValue);
        return;
    }
    if (copy->why[0] != '\0') {
        std::snprintf(out, size, "%s", kSlotCannotLoadValue);
        return;
    }
    std::snprintf(out, size, "%s", copy->when);
}

uint32_t EngineMenuGameSlotIcon(int slot, const StateSlot* copy) {
    if (copy != nullptr && copy->used != 0) return kSlotIconImage;
    if (slot == 0) return kSlotIconImageNotSupported;
    return kSlotIconAdd;
}

bool EngineMenuGameSaveNeedsConfirm(const StateSlot* copy) {
    return copy != nullptr && copy->used != 0;
}

bool EngineMenuGameSlotHasPicture(const StateSlot* slot) {
    return slot != nullptr && slot->used != 0 && slot->thumb != nullptr;
}

void EngineMenuGameLoadTitle(int slot, char* out, size_t size) {
    char name[16];
    if (out == nullptr || size == 0) return;
    EngineMenuGameSlotName(slot, name, sizeof name);
    std::snprintf(out, size, "Load %s?", name);
}

void EngineMenuGameDeleteTitle(int slot, char* out, size_t size) {
    char name[16];
    if (out == nullptr || size == 0) return;
    EngineMenuGameSlotName(slot, name, sizeof name);
    std::snprintf(out, size, "Delete %s?", name);
}

void EngineMenuGameOverwriteTitle(int slot, char* out, size_t size) {
    char name[16];
    if (out == nullptr || size == 0) return;
    EngineMenuGameSlotName(slot, name, sizeof name);
    std::snprintf(out, size, "Overwrite %s?", name);
}

void EngineMenuGameLoadBody(int slot, int auto_backup, char* out, size_t size) {
    int written;
    if (out == nullptr || size == 0) return;
    written = std::snprintf(out, size, "%s", kLoadBodyFirst);
    if (written < 0 || static_cast<size_t>(written) >= size) return;
    if (auto_backup != 0 && slot != 0)
        std::snprintf(out + written, size - static_cast<size_t>(written), "\n%s", kLoadBodyBackup);
}

void EngineMenuGameCellUv(int cell, float* u0, float* v0, float* u1, float* v1) {
    int column, row;
    if (u0 == nullptr || v0 == nullptr || u1 == nullptr || v1 == nullptr) return;
    *u0 = 0.0f;
    *v0 = 0.0f;
    *u1 = 0.0f;
    *v1 = 0.0f;
    if (cell < 0 || cell >= ENGINE_MENU_THUMB_CELLS) return;
    column = cell % ENGINE_MENU_THUMB_COLUMNS;
    row = cell / ENGINE_MENU_THUMB_COLUMNS;
    *u0 = static_cast<float>(column) / static_cast<float>(ENGINE_MENU_THUMB_COLUMNS);
    *v0 = static_cast<float>(row) / static_cast<float>(ENGINE_MENU_THUMB_ROWS);
    *u1 = static_cast<float>(column + 1) / static_cast<float>(ENGINE_MENU_THUMB_COLUMNS);
    *v1 = static_cast<float>(row + 1) / static_cast<float>(ENGINE_MENU_THUMB_ROWS);
}

#ifndef ENGINE_MENU_PURE_TEST

#include "imgui.h"
#include "nx/gpu/vk/engine_menu.h"
#include "nx/gpu/vk/imgui_glue.h"
#include "nx/gpu/vk/imgui_settings.h"
#include "nx/gpu/vk/md3/md3_theme.h"
#include "nx/gpu/vk/md3/md3_widgets.h"
#include "nx/gpu/vk/menu_pane.h"
// The runtime's headers hold C functions and have no extern "C" guard: a C++ unit needs the block. The other runtime
// headers cannot be included here, because cpu.h is C only: engine_menu_game.h declares the calls instead.
extern "C" {
#include "nx/runtime/platform/log.h"
#include "common/utilities/build_info.h"
}

namespace {

// The largest value text of the card, and a line of a label and a value.
constexpr int kTextMax = 256;
constexpr int kVersionMax = 16;
constexpr int kBuildMax = 192;
// 16 hex digits and the 0 after them.
constexpr int kTitleIdMax = 17;
// A play time of many hours still has room, with the colons and the two-digit minutes and seconds.
constexpr int kPlayTimeMax = 32;
constexpr int kSlotKeyMax = 16;
constexpr int kSlotNameMax = 16;
constexpr int kSlotValueMax = 64;

const char* const kUnknown = "Unknown";
const char* const kBaseGame = "Base game";
const char* const kExitDialogId = "exit_dialog";
const char* const kExitHeader = "Exit the game?";
const char* const kExitBody = "The game closes. Unsaved progress is lost.";
constexpr float kDialogWidthPx = 300.0f;

// The texts and keys of the Game page rows.
const char* const kSessionGroup = "Session";
const char* const kSaveStatesGroup = "Save states";
const char* const kSaveStateOptionsGroup = "Save state options";
const char* const kPauseKey = "pause";
const char* const kPauseLabel = "Pause";
const char* const kPauseHelp = "Freezes the game behind the panel";
const char* const kCloseKey = "close_menu";
const char* const kCloseLabel = "Close engine menu";
const char* const kCloseHelp = "Closes this menu. The game goes on.";
const char* const kExitKey = "exit_game";
const char* const kExitLabel = "Exit game";
const char* const kExitHelp = "Closes the game. Unsaved progress is lost.";
const char* const kGameDetailsKey = "game_details";
const char* const kGameDetailsLabel = "Game details";
const char* const kSlotPrefix = "slot-";
constexpr size_t kSlotPrefixLen = 5;
const char* const kSlotEmptyHelp = "This slot is empty.";
const char* const kAutoNotice = "Before a load, this slot keeps the current game.";
const char* const kHotkeyHint = "F7 saves, F8 loads and F9 selects the next slot.";
const char* const kLoadUnsupportedNote = "Loading save states isn't available on Windows yet";

// The save states' dialogs, in the mockup's texts.
const char* const kSlotLoadLabel = "Load";
const char* const kSlotDeleteLabel = "Delete";
const char* const kSlotOverwriteLabel = "Overwrite";
const char* const kSlotCancelLabel = "Cancel";
const char* const kSlotDeleteBody = "This cannot be undone.";
const char* const kSlotSaveBody = "The saved state in this slot is replaced. This cannot be undone.";
const char* const kSlotLoadDialogId = "slot_load_dialog";
const char* const kSlotDeleteDialogId = "slot_delete_dialog";
const char* const kSlotSaveDialogId = "slot_save_dialog";
const char* const kStateSlotsKey = "state_slots";
const char* const kStateSlotsLabel = "Slots";
const char* const kStateSlotsHelp = "The number of save state slots";
const char* const kAutoBackupKey = "state_auto_backup";
const char* const kAutoBackupLabel = "Auto backup";
const char* const kAutoBackupHelp = "Before a load, the Auto slot keeps the current game";
constexpr float kSlotDialogWidthPx = 340.0f;

// The Input card: the input_mode setting row (settings.txt: g_game_ini).
const char* const kInputModeKey = "input_mode";

constexpr int kSlotTitleMax = 32;
constexpr int kSlotBodyMax = 160;
constexpr int kSlotsLogMax = 1;

// The values of the card that do not change during a run, read at its first draw.
struct GameInfo {
    bool loaded;
    char title[kTextMax];
    char version[kVersionMax];
    char title_id[kTitleIdMax];
    char content[kTextMax];
    char build[kBuildMax];
};

GameInfo g_info;

// The held block, which the page keeps while the menu is closed, and the setting that the copy follows.
const StateSlots* g_held = nullptr;
unsigned g_slots_generation;
int g_slot_count;
int g_slots_setting = -1; // the state_slots value of the last copy: -1 asks the first one

// The dialog that the page asked for and the slot it was opened for.
enum class SlotDialog { None, Load, Delete, Save };
SlotDialog g_slot_dialog = SlotDialog::None;
int g_dialog_slot = -1;
bool g_dialog_open_request = false;
bool g_exit_open_request = false;

struct SlotDialogSpec {
    const char* dialog_id;
    const char* cancel_id;
    const char* confirm_id;
    const char* confirm_label;
    int needed;
    int request;
};

SlotDialogSpec DialogSpec(SlotDialog dialog) {
    switch (dialog) {
    case SlotDialog::Load:
        return {kSlotLoadDialogId, "##slot_load_cancel", "##slot_load_confirm", kSlotLoadLabel,
                ENGINE_MENU_SLOT_LOAD, STATE_LOAD};
    case SlotDialog::Delete:
        return {kSlotDeleteDialogId, "##slot_delete_cancel", "##slot_delete_confirm",
                kSlotDeleteLabel, ENGINE_MENU_SLOT_DELETE, STATE_DELETE};
    case SlotDialog::Save:
        return {kSlotSaveDialogId, "##slot_save_cancel", "##slot_save_confirm", kSlotOverwriteLabel,
                ENGINE_MENU_SLOT_SAVE, STATE_SAVE};
    case SlotDialog::None:
        return {nullptr, nullptr, nullptr, nullptr, 0, 0};
    }
    return {nullptr, nullptr, nullptr, nullptr, 0, 0};
}

// The strings of the row list and the pane, alive until the end of the frame.
char g_slot_keys[STATE_SLOTS_MAX][kSlotKeyMax];
char g_slot_names[STATE_SLOTS_MAX][kSlotNameMax];
char g_slot_values[STATE_SLOTS_MAX][kSlotValueMax];
char g_play_time[kPlayTimeMax];
menu::MenuPaneFact g_game_facts[ENGINE_MENU_GAME_ROW_COUNT];

const char* TextOrUnknown(const char* text) {
    return text != nullptr && text[0] != '\0' ? text : kUnknown;
}

void LoadGameInfo(GameInfo* info) {
    EngineMenuGameCard game{};
    EngineMenuGameCardLoad(&game);
    std::snprintf(info->title, sizeof info->title, "%s", TextOrUnknown(game.title));
    std::snprintf(info->version, sizeof info->version, "%s", TextOrUnknown(game.version));
    if (game.title_id != 0)
        EngineMenuGameTitleId(game.title_id, info->title_id, sizeof info->title_id);
    else
        std::snprintf(info->title_id, sizeof info->title_id, "%s", kUnknown);
    std::snprintf(info->content, sizeof info->content, "%s", game.content[0] != '\0' ? game.content : kBaseGame);
    std::snprintf(info->build, sizeof info->build, "%s", TextOrUnknown(snx_build_info()));
    info->loaded = true;
}

const GameInfo& GameInfoNow() {
    if (!g_info.loaded) LoadGameInfo(&g_info);
    return g_info;
}

// The runtime's slots taken by reference when it publishes a newer list: no bytes are copied. Its cells are marked
// before the old block is released, so none points into a freed block. A NULL acquire is no new block.
void CopySlots() {
    const StateSlots* next = EngineMenuStateSlotsAcquire(g_slots_generation);
    if (next == nullptr) return;
    imgui_state_thumbs_forget();
    for (int i = 0; i < next->n; ++i)
        if (next->slot[i].used) imgui_state_thumbs_dirty(i, next->slot[i].thumb);
    if (g_held != nullptr) EngineMenuStateSlotsRelease(g_held);
    g_held = next;
    g_slots_generation = next->gen;
    g_slot_count = next->n;
}

void AddSlotRows(bool* first) {
    if (g_held == nullptr || g_slot_count <= 0) return;
    int count = g_slot_count;
    if (count > STATE_SLOTS_MAX) count = STATE_SLOTS_MAX;
    const bool load_supported = EngineMenuStateLoadSupported() != 0;
    for (int i = 0; i < count; ++i) {
        const StateSlot& slot = g_held->slot[i];
        menu::MenuRow row{};
        std::snprintf(g_slot_keys[i], sizeof g_slot_keys[i], "%s%d", kSlotPrefix, i);
        EngineMenuGameSlotName(i, g_slot_names[i], sizeof g_slot_names[i]);
        EngineMenuGameSlotValue(i, &slot, g_slot_values[i], sizeof g_slot_values[i]);
        row.key = g_slot_keys[i];
        row.label = g_slot_names[i];
        row.kind = EngineMenuGameSlotKind(i, &slot);
        row.arg = i;
        row.value = g_slot_values[i];
        row.icon = EngineMenuGameSlotIcon(i, &slot);
        row.possible = EngineMenuGameSlotPossible(
            EngineMenuGameSlotActions(i, &slot, load_supported));
        if (*first) {
            row.group = kSaveStatesGroup;
            *first = false;
        }
        EngineMenuAddRow(row, menu::MenuControl{});
    }
}

void AddSettingByKey(const char* key, const char* name, const char* help, const char* group,
                     bool* first, bool refresh_slots) {
    ImguiSettingRow row{};
    if (!imgui_settings_row_key(key, &row)) {
        LOG_LIMIT(kSlotsLogMax, "engine menu: the settings have no %s row\n", key);
        return;
    }
    if (refresh_slots && row.ivalue != g_slots_setting) {
        g_slots_setting = row.ivalue;
        EngineMenuStateRefresh();
    }
    if (name != nullptr) row.name = name;
    if (help != nullptr) row.help = help;
    EngineMenuAddSettingRow(row, *first ? group : nullptr);
    *first = false;
}

} // namespace

const menu::MenuPaneFact* EngineMenuGameDetailsFacts(int* count) {
    const GameInfo& info = GameInfoNow();
    EngineMenuGamePlayTime(EngineMenuGameElapsedNs(), g_play_time, sizeof g_play_time);
    const char* values[ENGINE_MENU_GAME_ROW_COUNT] = {info.title,     info.version, info.title_id,
                                                      info.content, g_play_time,  info.build};
    for (int i = 0; i < ENGINE_MENU_GAME_ROW_COUNT; ++i) {
        g_game_facts[i].name = EngineMenuGameRowLabel(i);
        g_game_facts[i].value = values[i];
    }
    if (count != nullptr) *count = ENGINE_MENU_GAME_ROW_COUNT;
    return g_game_facts;
}

void EngineMenuGameBuildRows(void) {
    bool session_first = true;
    AddSettingByKey(kInputModeKey, nullptr, nullptr, kSessionGroup, &session_first, false);
    {
        menu::MenuRow row{};
        menu::MenuControl control{};
        row.key = kPauseKey;
        row.label = kPauseLabel;
        row.kind = menu::MenuRowKind::kSwitch;
        if (session_first) {
            row.group = kSessionGroup;
            session_first = false;
        }
        control.on = EngineMenuGamePlayerPaused() != 0;
        EngineMenuAddRow(row, control);
    }
    {
        menu::MenuRow row{};
        row.key = kCloseKey;
        row.label = kCloseLabel;
        row.kind = menu::MenuRowKind::kAction;
        row.icon = md3::icon::kLogout;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    {
        menu::MenuRow row{};
        row.key = kExitKey;
        row.label = kExitLabel;
        row.kind = menu::MenuRowKind::kAction;
        row.icon = md3::icon::kLogout;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    {
        menu::MenuRow row{};
        row.key = kGameDetailsKey;
        row.label = kGameDetailsLabel;
        row.kind = menu::MenuRowKind::kValue;
        row.value = GameInfoNow().title;
        EngineMenuAddRow(row, menu::MenuControl{});
    }

    EngineMenuStateSlotsWant();
    CopySlots();
    bool slots_first = true;
    AddSlotRows(&slots_first);

    bool options_first = true;
    AddSettingByKey(kStateSlotsKey, kStateSlotsLabel, kStateSlotsHelp, kSaveStateOptionsGroup, &options_first,
                    true);
    AddSettingByKey(kAutoBackupKey, kAutoBackupLabel, kAutoBackupHelp, kSaveStateOptionsGroup, &options_first,
                    false);
}

void EngineMenuGameRunAction(const menu::MenuRow& row, menu::MenuAction action) {
    if (row.key == nullptr || action == menu::MenuAction::kNone) return;
    if (action == menu::MenuAction::kToggle && std::strcmp(row.key, kPauseKey) == 0) {
        EngineMenuGameAction(ENGINE_MENU_GAME_PAUSE);
        return;
    }
    if (action == menu::MenuAction::kRun) {
        if (std::strcmp(row.key, kCloseKey) == 0)
            engine_menu_close();
        else if (std::strcmp(row.key, kExitKey) == 0)
            g_exit_open_request = true;
        return;
    }
    if (row.kind != menu::MenuRowKind::kSlotUsed && row.kind != menu::MenuRowKind::kSlotEmpty &&
        row.kind != menu::MenuRowKind::kSlotAuto)
        return;
    const int slot = row.arg;
    if (slot < 0 || slot >= STATE_SLOTS_MAX || g_held == nullptr || slot >= g_slot_count) return;
    if (action == menu::MenuAction::kSave) {
        if (EngineMenuGameSaveNeedsConfirm(&g_held->slot[slot])) {
            g_slot_dialog = SlotDialog::Save;
            g_dialog_slot = slot;
            g_dialog_open_request = true;
        } else {
            EngineMenuStateRequest(STATE_SAVE, slot);
        }
    } else if (action == menu::MenuAction::kLoad) {
        g_slot_dialog = SlotDialog::Load;
        g_dialog_slot = slot;
        g_dialog_open_request = true;
    } else if (action == menu::MenuAction::kDelete) {
        g_slot_dialog = SlotDialog::Delete;
        g_dialog_slot = slot;
        g_dialog_open_request = true;
    }
}

void EngineMenuGamePane(const menu::MenuRow& row, menu::MenuPaneContent& content) {
    if (row.setting != nullptr || row.key == nullptr) return;
    if (std::strcmp(row.key, kPauseKey) == 0) {
        content.help = kPauseHelp;
        return;
    }
    if (std::strcmp(row.key, kCloseKey) == 0) {
        content.help = kCloseHelp;
        return;
    }
    if (std::strcmp(row.key, kExitKey) == 0) {
        content.help = kExitHelp;
        return;
    }
    if (std::strcmp(row.key, kGameDetailsKey) == 0) {
        int count = 0;
        content.facts = EngineMenuGameDetailsFacts(&count);
        content.fact_count = count;
        content.note = nullptr;
        return;
    }
    if (std::strncmp(row.key, kSlotPrefix, kSlotPrefixLen) != 0) return;
    const int slot = row.arg;
    if (slot < 0 || slot >= STATE_SLOTS_MAX || g_held == nullptr || slot >= g_slot_count) return;
    const StateSlot& copy = g_held->slot[slot];
    const bool has_picture = EngineMenuGameSlotHasPicture(&copy);
    content.picture = true;
    content.picture_empty = !has_picture;
    if (has_picture) {
        const unsigned long long texture = imgui_state_thumbs_texture();
        content.texture = ImTextureRef(static_cast<ImTextureID>(texture));
        float u0, v0, u1, v1;
        EngineMenuGameCellUv(slot, &u0, &v0, &u1, &v1);
        content.uv0 = ImVec2(u0, v0);
        content.uv1 = ImVec2(u1, v1);
    }
    content.help = copy.used != 0 ? copy.when : kSlotEmptyHelp;
    if (slot == 0) content.notice = kAutoNotice;
    if (copy.why[0] != '\0')
        content.note = copy.why;
    else if (copy.used != 0 && EngineMenuStateLoadSupported() == 0)
        content.note = kLoadUnsupportedNote;
    else
        content.note = kHotkeyHint;
}

// Clears the dialog that the page asked for and the open request.
void EngineMenuGameResetDialogs(void) {
    g_slot_dialog = SlotDialog::None;
    g_dialog_slot = -1;
    g_dialog_open_request = false;
    g_exit_open_request = false;
}

void EngineMenuGameDrawDialogs(void) {
    const float scale = md3::CurrentTheme().scale;
    if (g_exit_open_request) {
        md3::DialogOpen(kExitDialogId);
        g_exit_open_request = false;
    }
    const bool exit_open = md3::DialogBegin(kExitDialogId, kExitHeader, kDialogWidthPx * scale);
    if (exit_open) {
        md3::BodyText(kExitBody);
        ImGui::Spacing();
        if (md3::Button("##exit_cancel", "Cancel", md3::ButtonKind::Text)) md3::DialogClose();
        // The dialog opens with the focus on Cancel, so a stray press does not exit.
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (md3::Button("##exit_confirm", "Exit", md3::ButtonKind::Filled)) {
            EngineMenuGameAction(ENGINE_MENU_GAME_EXIT);
            md3::DialogClose();
        }
    }
    md3::DialogEnd(exit_open);

    if (g_slot_dialog == SlotDialog::None) return;
    const SlotDialogSpec spec = DialogSpec(g_slot_dialog);
    if (g_dialog_open_request) {
        md3::DialogOpen(spec.dialog_id);
        g_dialog_open_request = false;
    }
    const int slot = g_dialog_slot;
    bool possible = g_held != nullptr && slot >= 0 && slot < STATE_SLOTS_MAX && slot < g_slot_count &&
                    (EngineMenuGameSlotActions(slot, &g_held->slot[slot],
                                               EngineMenuStateLoadSupported() != 0) &
                     spec.needed) != 0;
    char title[kSlotTitleMax];
    char body[kSlotBodyMax];
    const char* body_text = kSlotDeleteBody;
    if (g_slot_dialog == SlotDialog::Load) {
        EngineMenuGameLoadTitle(slot, title, sizeof title);
        EngineMenuGameLoadBody(slot, EngineMenuStateAutoBackup(), body, sizeof body);
        body_text = body;
    } else if (g_slot_dialog == SlotDialog::Delete) {
        EngineMenuGameDeleteTitle(slot, title, sizeof title);
    } else {
        EngineMenuGameOverwriteTitle(slot, title, sizeof title);
        body_text = kSlotSaveBody;
    }
    const bool open = md3::DialogBegin(spec.dialog_id, title, kSlotDialogWidthPx * scale);
    if (open) {
        md3::BodyText(body_text);
        ImGui::Spacing();
        if (md3::Button(spec.cancel_id, kSlotCancelLabel, md3::ButtonKind::Text))
            md3::DialogClose();
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (md3::Button(spec.confirm_id, spec.confirm_label, md3::ButtonKind::Filled)) {
            if (possible) {
                EngineMenuStateRequest(spec.request, slot);
                md3::DialogClose();
            } else {
                md3::DialogClose();
            }
        }
        if (!possible) md3::DialogClose();
    }
    md3::DialogEnd(open);
    if (!ImGui::IsPopupOpen(spec.dialog_id, ImGuiPopupFlags_None)) {
        g_slot_dialog = SlotDialog::None;
        g_dialog_slot = -1;
    }
}

#endif // ENGINE_MENU_PURE_TEST
