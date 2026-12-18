// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The engine menu shell (docs/dev/engine/engine-menu.md). The open state, the
// choice of the menu of a run, the gamepad mapping and the finger pointer
// have no ImGui state of their own, so the pure test links this file with
// ENGINE_MENU_PURE_TEST.

#include "nx/gpu/vk/engine_menu.h"
#include "nx/gpu/vk/imgui_input.h"

#include <SDL3/SDL_gamepad.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#include "imgui.h"

namespace {

constexpr float kStickDeadzone = 0.5f;
constexpr int kMenuFirstPage = 0;
constexpr float kTriggerDown = 0.5f;

float AxisMagnitude(int value) {
    const float magnitude = std::fabs(static_cast<float>(value)) / 32767.0f;
    return magnitude > 1.0f ? 1.0f : magnitude;
}

// Fills the two events of a stick axis: out[0] toward the positive side, out[1] the other.
int Stick(int positive, float magnitude, int positive_key, int negative_key, EngineMenuPadEvent out[2]) {
    out[0] = {positive_key, 0, 0.0f};
    out[1] = {negative_key, 0, 0.0f};
    if (magnitude < kStickDeadzone) return 2;
    EngineMenuPadEvent& active = positive ? out[0] : out[1];
    active.down = 1;
    active.value = magnitude;
    return 2;
}

// The physical face positions, so gamepad_swap_ab does not apply in the menu.
int PadButton(int control, EngineMenuPadEvent out[2]) {
    int key = -1;
    switch (control) {
        case SDL_GAMEPAD_BUTTON_SOUTH: key = ImGuiKey_GamepadFaceDown; break;
        case SDL_GAMEPAD_BUTTON_EAST: key = ImGuiKey_GamepadFaceRight; break;
        case SDL_GAMEPAD_BUTTON_WEST: key = ImGuiKey_GamepadFaceLeft; break;
        case SDL_GAMEPAD_BUTTON_NORTH: key = ImGuiKey_GamepadFaceUp; break;
        case SDL_GAMEPAD_BUTTON_BACK: key = ImGuiKey_GamepadBack; break;
        case SDL_GAMEPAD_BUTTON_START: key = ImGuiKey_GamepadStart; break;
        case SDL_GAMEPAD_BUTTON_LEFT_STICK: key = ImGuiKey_GamepadL3; break;
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK: key = ImGuiKey_GamepadR3; break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: key = ImGuiKey_GamepadL1; break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: key = ImGuiKey_GamepadR1; break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP: key = ImGuiKey_GamepadDpadUp; break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: key = ImGuiKey_GamepadDpadDown; break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: key = ImGuiKey_GamepadDpadLeft; break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: key = ImGuiKey_GamepadDpadRight; break;
        default: return 0;
    }
    out[0] = {key, 1, 0.0f};
    return 1;
}

int PadAxis(int control, int value, EngineMenuPadEvent out[2]) {
    const float magnitude = AxisMagnitude(value);
    switch (control) {
        case SDL_GAMEPAD_AXIS_LEFTX:
            return Stick(value > 0, magnitude, ImGuiKey_GamepadLStickRight, ImGuiKey_GamepadLStickLeft, out);
        case SDL_GAMEPAD_AXIS_LEFTY:
            return Stick(value > 0, magnitude, ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickUp, out);
        case SDL_GAMEPAD_AXIS_RIGHTX:
            return Stick(value > 0, magnitude, ImGuiKey_GamepadRStickRight, ImGuiKey_GamepadRStickLeft, out);
        case SDL_GAMEPAD_AXIS_RIGHTY:
            return Stick(value > 0, magnitude, ImGuiKey_GamepadRStickDown, ImGuiKey_GamepadRStickUp, out);
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
            out[0] = {ImGuiKey_GamepadL2, magnitude >= kTriggerDown, magnitude};
            return 1;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
            out[0] = {ImGuiKey_GamepadR2, magnitude >= kTriggerDown, magnitude};
            return 1;
        default: return 0;
    }
}

} // namespace

extern "C" int engine_menu_choice(int state) {
    switch (state) {
        case IMGUI_INPUT_RUNNING: return ENGINE_MENU_ENGINE;
        case IMGUI_INPUT_REBUILDING: return ENGINE_MENU_REBUILDING;
        case IMGUI_INPUT_NOT_STARTED:
        case IMGUI_INPUT_FAILED:
        default: return ENGINE_MENU_NONE;
    }
}

void engine_menu_reset_state(int kind, EngineMenuResetState* state) {
    if (state == nullptr) return;
    state->selected_row = -1;
    state->focus_page = -1;
    state->scroll_target = 0.0f;
    state->scroll_animating = 0;
    if (kind == ENGINE_MENU_RESET_REBUILD) return;
    state->open = 0;
    state->page = kMenuFirstPage;
    menu::MenuSelectionReset(state->selection);
}

extern "C" int engine_menu_pad_events(int kind, int control, int value, EngineMenuPadEvent out[2]) {
    out[0] = {-1, 0, 0.0f};
    out[1] = {-1, 0, 0.0f};
    if (kind == ENGINE_MENU_PAD_BUTTON) {
        const int count = PadButton(control, out);
        if (count) out[0].down = value != 0;
        return count;
    }
    if (kind == ENGINE_MENU_PAD_AXIS) return PadAxis(control, value, out);
    return 0;
}

extern "C" EngineMenuPointer engine_menu_pointer(int phase, uint64_t id, float fx, float fy, int window_w,
                                                 int window_h, uint64_t* first) {
    EngineMenuPointer pointer = {ENGINE_MENU_POINTER_IGNORED, 0.0f, 0.0f};
    int action = ENGINE_MENU_POINTER_IGNORED;
    if (phase == ENGINE_MENU_FINGER_DOWN) {
        if (*first == 0) {
            *first = id;
            action = ENGINE_MENU_POINTER_PRESS;
        }
    } else if (*first == id) {
        if (phase == ENGINE_MENU_FINGER_MOTION) {
            action = ENGINE_MENU_POINTER_MOVE;
        } else if (phase == ENGINE_MENU_FINGER_UP || phase == ENGINE_MENU_FINGER_CANCELED) {
            *first = 0;
            action = ENGINE_MENU_POINTER_RELEASE;
        }
    }
    if (action == ENGINE_MENU_POINTER_IGNORED) return pointer;
    pointer.action = action;
    pointer.x = fx * (float)window_w;
    pointer.y = fy * (float)window_h;
    return pointer;
}

#ifndef ENGINE_MENU_PURE_TEST

#include <atomic>
#include <cfloat>
#include <cstdio>
#include <cstdlib>

#include "imgui_internal.h"
#include "nx/gpu/vk/debug_stats.h"
#include "nx/gpu/vk/engine_menu_about.h"
#include "nx/gpu/vk/engine_menu_controls.h"
#include "nx/gpu/vk/engine_menu_debug.h"
#include "nx/gpu/vk/engine_menu_game.h"
#include "nx/gpu/vk/engine_menu_input.h"
#include "nx/gpu/vk/imgui_events.h"
#include "nx/gpu/vk/imgui_settings.h"
#include "nx/gpu/vk/md3/md3_layout.h"
#include "nx/gpu/vk/md3/md3_motion.h"
#include "nx/gpu/vk/md3/md3_palette.h"
#include "nx/gpu/vk/md3/md3_scale.h"
#include "nx/gpu/vk/md3/md3_theme.h"
#include "nx/gpu/vk/md3/md3_widgets.h"
#include "nx/gpu/vk/menu_layout.h"
#include "nx/gpu/vk/menu_list.h"
#include "nx/gpu/vk/menu_pane.h"
#include "nx/gpu/vk/menu_settings.h"
// common.h, log.h and arceus_graphics.h hold C functions and have no extern "C" guard: a C++ unit needs the block.
extern "C" {
#include "common/utilities/common.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/input_mode.h"
#include "nx/runtime/arceus_graphics.h"
}
#include "nx/gpu/vk/upscaler_module.h"

// The menu's text field and its rows keep the same text limit.
static_assert(md3::kTextFieldMax == IMGUI_SETTING_TEXT_MAX, "the text field and the settings rows have one limit");

namespace {

using menu::MenuControl;
using menu::MenuEvent;
using menu::MenuRow;

constexpr int kPageCount = 11;
constexpr int kPageGame = 0;
constexpr int kPageDisplay = 1;
constexpr int kPageVisuals = 2;
constexpr int kPageGraphics = 3;
constexpr int kPagePerformance = 4;
constexpr int kPageMouse = 5;
constexpr int kPageKeyboard = 6;
constexpr int kPageControllers = 7;
constexpr int kPageOnScreenControls = 8;
constexpr int kPageDebug = 9;
constexpr int kPageAbout = 10;

constexpr float kBottomBarHeightPx = 48.0f;
constexpr float kPanelPaddingPx = 24.0f;
// The panel content slides this far down at the start of the open and at the end of the close.
constexpr float kPanelSlidePx = 16.0f;
// The page content fades in and moves up by this distance on a page change.
constexpr float kPageSlidePx = 16.0f;
// The list page frame: the title top, the gap below it, and the scrollbar gap of the child width.
constexpr float kListTitleTopPx = 24.0f;
constexpr float kListTitleGapPx = 16.0f;
constexpr float kListScrollbarGapPx = 16.0f;
// The pane starts this far below the top of the body.
constexpr float kPaneTopPx = 24.0f;

// Rail padding, title and collapsed section gap, pixels at 1080p.
constexpr float kRailPaddingXPx = 12.0f;
constexpr float kRailPaddingYPx = 20.0f;
constexpr float kRailTitleInsetPx = 16.0f;
constexpr float kRailTitleLineHeightPx = 28.0f;
constexpr float kRailTitleGapPx = 12.0f;
constexpr float kRailSectionCollapsedPx = 12.0f;
const char* const kRailTitle = "Engine menu";

// Bottom bar glyphs, pixels at 1080p.
constexpr float kHintGlyphHeightPx = 24.0f;
constexpr float kHintGlyphPaddingPx = 8.0f;
constexpr float kHintGlyphGapPx = 8.0f;
constexpr float kHintGroupGapPx = 24.0f;

constexpr md3::TweenId kPanelAlphaTweenId = 0x4D440001u;
constexpr md3::TweenId kPanelOffsetTweenId = 0x4D440002u;
constexpr md3::TweenId kPageFadeTweenId = 0x4D440003u;
constexpr md3::TweenId kPageOffsetTweenId = 0x4D440004u;
constexpr md3::TweenId kPageScrollTweenId = 0x4D440005u;
constexpr md3::TweenId kHintFadeInTweenId = 0x4D440006u;
constexpr md3::TweenId kHintFadeOutTweenId = 0x4D440007u;

constexpr uint32_t kSeed = 0xF97316u;
constexpr ImGuiID kMenuKeyOwner = 0x454D4B31u;
// The software keyboard's dialog uses the md3 dialogs in the same ImGui context.
// The engine menu must leave it open when the menu closes.
constexpr const char* kKeyboardDialogId = "software_keyboard_dialog";
constexpr ImGuiKey kCaptureNavKeys[] = {
    ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown,
    ImGuiKey_LeftArrow,      ImGuiKey_RightArrow,      ImGuiKey_UpArrow,      ImGuiKey_DownArrow,
};

// U+E5D5 (Material Symbols Rounded, refresh) in UTF-8, for a restart hint.
const char* const kRestartMark = "\xEE\x97\x95";

// The settings model's pages that this menu shows, and the lines of a row.
constexpr const char* kDisplayPageName = "Display";
constexpr const char* kVisualsPageName = "Visuals";
constexpr const char* kGraphicsPageName = "Graphics";
constexpr const char* kPerformancePageName = "Performance";
constexpr const char* kMousePageName = "Mouse";
constexpr const char* kDlssModuleReason = "needs " SNX_MODULE_DLSS_FILE " beside the program";
constexpr size_t kUpscalerReasonSize = 160;
constexpr size_t kPaneRangeMax = 64;
constexpr size_t kPaneDefaultMax = 128;
constexpr const char* kTextOnlySupporting = "Edit it in the .ini file";
constexpr const char* kShadowQualityKey = "shadow_quality";
constexpr const char* kShadowDistanceKey = "shadow_draw_distance";
constexpr const char* kSharpRangeKey = "sharp_shadow_range";
constexpr const char* kShadowResolutionKey = "shadow_map_resolution";
constexpr const char* kShadowsGroup = "Shadows";
constexpr const char* kShadowQualityLabel = "Shadow quality";
constexpr const char* kShadowCustomLabel = "Custom";
constexpr const char* kShadowQualityHelp =
    "Sets the shadow draw distance, sharp range and map resolution together. The resolution applies at the next start.";
constexpr int kShadowValueTextMax = 16;
constexpr const char* kPaneNoteAtOnce = "Applies at once.";
constexpr const char* kPaneNoteAfterRestart = "Applies after a restart.";
constexpr const char* kPaneNoteSavedAfterRestart = "Saved. Applies after a restart.";
constexpr const char* kPaneNoteHeld =
    "The command line sets this value. It cannot change in this run.";
constexpr const char* kReduceMotionKey = "reduce_motion";
constexpr const char* kReduceMotionHelp = "Turns off the animations";
constexpr double kPresetEpsilon = 1e-6;

// FSR and XeSS are built on Windows only (engine/src/nx/CMakeLists.txt, upscaler_host.c): elsewhere they have no
// library, so their files are not tested or named and their values stay grey.
static constexpr bool UpscalerBuilt(int upscaler) {
#ifdef _WIN32
    (void)upscaler;
    return true;
#else
    return upscaler != ARCEUS_UPSCALER_FSR && upscaler != ARCEUS_UPSCALER_XESS;
#endif
}

// The library file of each upscaler that loads one, for the Upscaler row's test of the file beside the program.
struct UpscalerLibraryFile {
    int value;
    const char* file;
};
constexpr UpscalerLibraryFile kUpscalerLibraryFiles[] = {
    {ARCEUS_UPSCALER_DLSS, SNX_MODULE_DLSS_FILE},
    {ARCEUS_UPSCALER_FSR, SNX_MODULE_FSR_FILE},
    {ARCEUS_UPSCALER_XESS, SNX_MODULE_XESS_FILE},
};
constexpr int kUpscalerLibraryCount =
    static_cast<int>(sizeof kUpscalerLibraryFiles / sizeof kUpscalerLibraryFiles[0]);

// The row limits and right part sizes of the settings pages. The widths are
// the mockup's, the row count is above every page of the model, and a combo
// holds at most 40 values.
constexpr int kMenuRowMax = 64;
constexpr int kPaneButtonMax = 4;
constexpr int kMenuComboMax = 40;
constexpr int kMenuValueMax = 96;
constexpr int kMenuKeyMax = 128;
constexpr int kTextFieldLogMax = 1;

extern MenuRow g_menu_rows[kMenuRowMax];
extern int g_menu_count;

// The preset row whose Custom entry was picked: its number field stays below the
// dropdown, as in the old window, even when the value is one of the presets.
const char* g_custom_key = nullptr;

enum class InputDevice { Keyboard, Gamepad, Mouse };

InputDevice DeviceFromEvent(int device) {
    if (device == IMGUI_DEVICE_GAMEPAD) return InputDevice::Gamepad;
    if (device == IMGUI_DEVICE_MOUSE) return InputDevice::Mouse;
    return InputDevice::Keyboard;
}

// The hints follow the input mode, not the last device: the Controller mode shows the pad's while a pad has a player
// slot, else the keyboard's (the mouse has none).
InputDevice HintDeviceForInputMode() {
    return input_mode_accept(input_mode_current(), INPUT_CLASS_GAMEPAD) && input_mode_pad_connected()
               ? InputDevice::Gamepad
               : InputDevice::Keyboard;
}

const uint32_t kRailIcons[kPageCount] = {
    md3::icon::kGame,   md3::icon::kDisplay,   md3::icon::kVisibility, md3::icon::kGraphics,
    md3::icon::kPerformance, md3::icon::kMouse, md3::icon::kKeyboard, md3::icon::kControllers,
    md3::icon::kOnScreenControls, md3::icon::kDebug, md3::icon::kAbout,
};

const char* const kRailLabels[kPageCount] = {
    "Game", "Display", "Visuals", "Graphics", "Performance", "Mouse",
    "Keyboard", "Controllers", "On-screen controls", "Debug", "About",
};

// The section label that starts at each page, or NULL when it continues a section.
const char* const kRailSections[kPageCount] = {
    nullptr, "Picture", nullptr, nullptr, nullptr, "Input", nullptr, nullptr, nullptr, "System", nullptr,
};

enum { MENU_CLOSED, MENU_OPEN, MENU_CLOSING };

struct MenuState {
    float panel_alpha;
    float panel_offset;
    int page;
    int pending_page = -1;
    int anim_page;
    bool reduce_motion;
    bool was_visible;
    bool focus_panel;
    InputDevice last_device;
    InputDevice hint_device;
    InputDevice hint_old_device;
    bool hint_fading;
    md3::NavAnchor page_anchor;
    int focus_page;
    ImGuiWindow* page_window;
    int page_window_frame;
    float page_scroll_target;
    bool page_scroll_animating;
    int rail_page;
    int selected_row = -1;
    bool pane_focused_prev = false;
    menu::MenuSelection selection;
};

std::atomic<int> g_state{MENU_CLOSED};

// The frame thread moves the state only from the state it saw: a toggle of the main thread between its read and
// its write wins, so a reopen during the close is not lost.
bool StateMove(int from, int to) { return g_state.compare_exchange_strong(from, to, std::memory_order_acq_rel); }
float g_panel_alpha; /* the compositor's alpha of the last frame, on the GPU thread */
bool g_debug_page_shown; /* the Debug page drew in the last frame: the hardware poll needs it */
MenuState g_ui{};

// The hint texts use the label large role, so they draw and measure with its medium weight.
ImVec2 HintTextSize(const char* text, float px) {
    ImFont* font = md3::CurrentTheme().medium_font;
    if (font == nullptr || text == nullptr) return ImVec2(0.0f, px);
    return font->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
}

void DrawHintText(ImDrawList* draw, const char* text, ImVec2 pos, float px, ImU32 color, float alpha) {
    ImFont* font = md3::CurrentTheme().medium_font;
    if (draw == nullptr || font == nullptr || text == nullptr) return;
    draw->AddText(font, px, pos, md3::FadeColor(color, alpha), text);
}

float DrawRoundKey(ImDrawList* draw, const char* letter, float x, float center_y, const md3::Theme& theme,
                   float alpha) {
    const float diameter = kHintGlyphHeightPx * theme.scale;
    const ImU32 fill = md3::ToImU32(theme.scheme.on_surface_variant);
    const ImVec2 center(x + diameter * 0.5f, center_y);
    draw->AddCircleFilled(center, diameter * 0.5f, md3::FadeColor(fill, alpha), 0);
    const ImVec2 size = HintTextSize(letter, theme.label_large);
    DrawHintText(draw, letter, ImVec2(center.x - size.x * 0.5f, center.y - size.y * 0.5f), theme.label_large,
                 md3::ToImU32(theme.scheme.surface), alpha);
    return x + diameter;
}

float DrawPillKey(ImDrawList* draw, const char* text, float x, float center_y, const md3::Theme& theme,
                  bool outlined, float alpha) {
    const float height = kHintGlyphHeightPx * theme.scale;
    const float padding = kHintGlyphPaddingPx * theme.scale;
    const ImVec2 size = HintTextSize(text, theme.label_large);
    const float text_width = size.x + 2.0f * padding;
    const float width = text_width > height ? text_width : height;
    const ImRect box(ImVec2(x, center_y - height * 0.5f), ImVec2(x + width, center_y + height * 0.5f));
    const float rounding = height * 0.5f;
    if (outlined) {
        draw->AddRect(box.Min, box.Max, md3::FadeColor(md3::ToImU32(theme.scheme.outline), alpha), rounding, 0,
                      theme.scale);
    } else {
        draw->AddRectFilled(box.Min, box.Max, md3::FadeColor(md3::ToImU32(theme.scheme.on_surface_variant), alpha),
                            rounding);
    }
    DrawHintText(draw, text, ImVec2(box.Min.x + (width - size.x) * 0.5f, box.Min.y + (height - size.y) * 0.5f),
                 theme.label_large,
                 outlined ? md3::ToImU32(theme.scheme.on_surface_variant) : md3::ToImU32(theme.scheme.surface),
                 alpha);
    return x + width;
}

enum class HintKind { Round, Pill, Outline };

float DrawHintGroup(ImDrawList* draw, float x, float center_y, const char* glyph, const char* label, HintKind kind,
                    const md3::Theme& theme, float alpha) {
    const float gap = kHintGlyphGapPx * theme.scale;
    if (kind == HintKind::Round) {
        x = DrawRoundKey(draw, glyph, x, center_y, theme, alpha);
    } else {
        x = DrawPillKey(draw, glyph, x, center_y, theme, kind == HintKind::Outline, alpha);
    }
    if (label == nullptr) return x;
    const ImVec2 size = HintTextSize(label, theme.label_large);
    DrawHintText(draw, label, ImVec2(x + gap, center_y - size.y * 0.5f), theme.label_large,
                 md3::ToImU32(theme.scheme.on_surface_variant), alpha);
    return x + gap + size.x;
}

float DrawHintsForDevice(ImDrawList* draw, InputDevice device, float x, float center_y, float alpha,
                         const md3::Theme& theme, const menu::MenuRow* row, menu::MenuBarMode mode) {
    if (device == InputDevice::Mouse) return x;
    menu::MenuHint hints[menu::kMenuHintMax];
    const int count = menu::MenuBarHints(row, mode, hints);
    const float s = theme.scale;
    const float group_gap = kHintGroupGapPx * s;
    bool drawn = false;
    for (int i = 0; i < count; ++i) {
        const menu::MenuHint& hint = hints[i];
        if (device == InputDevice::Keyboard &&
            (hint.key == menu::MenuHintKey::kX || hint.key == menu::MenuHintKey::kY))
            continue;
        if (device == InputDevice::Gamepad && hint.key == menu::MenuHintKey::kActions) continue;
        // The edit fields commit on Enter or a focus loss, not on A.
        if (device == InputDevice::Gamepad && mode == menu::MenuBarMode::kEdit && hint.key == menu::MenuHintKey::kA)
            continue;
        if (drawn) x += group_gap;
        drawn = true;
        if (device == InputDevice::Gamepad) {
            if (hint.key == menu::MenuHintKey::kPage) {
                x = DrawHintGroup(draw, x, center_y, "LB", nullptr, HintKind::Pill, theme, alpha) +
                    kHintGlyphGapPx * s;
                x = DrawHintGroup(draw, x, center_y, "RB", hint.label, HintKind::Pill, theme, alpha);
                continue;
            }
            const char* glyph = nullptr;
            HintKind kind = HintKind::Round;
            switch (hint.key) {
            case menu::MenuHintKey::kA: glyph = "A"; break;
            case menu::MenuHintKey::kX: glyph = "X"; break;
            case menu::MenuHintKey::kY: glyph = "Y"; break;
            case menu::MenuHintKey::kB: glyph = "B"; break;
            case menu::MenuHintKey::kAdjust: glyph = "Left/Right"; kind = HintKind::Pill; break;
            case menu::MenuHintKey::kActions: break;
            case menu::MenuHintKey::kPage: break;
            }
            if (glyph != nullptr) x = DrawHintGroup(draw, x, center_y, glyph, hint.label, kind, theme, alpha);
        } else {
            const char* glyph = nullptr;
            switch (hint.key) {
            case menu::MenuHintKey::kA: glyph = "Enter"; break;
            case menu::MenuHintKey::kB: glyph = "Esc"; break;
            case menu::MenuHintKey::kPage: glyph = "Ctrl+Tab"; break;
            case menu::MenuHintKey::kAdjust: glyph = "Left/Right"; break;
            case menu::MenuHintKey::kActions: glyph = "Right"; break;
            case menu::MenuHintKey::kX:
            case menu::MenuHintKey::kY:
                break;
            }
            if (glyph != nullptr)
                x = DrawHintGroup(draw, x, center_y, glyph, hint.label, HintKind::Outline, theme, alpha);
        }
    }
    return x;
}

void FocusNavAnchor(const md3::NavAnchor& anchor) {
    if (anchor.id == 0 || anchor.window == nullptr) return;
    ImGuiWindow* window = anchor.window;
    ImGui::SetNavWindow(window);
    const ImRect rel = ImGui::WindowRectAbsToRel(window, ImRect(anchor.min, anchor.max));
    ImGui::SetNavID(anchor.id, ImGuiNavLayer_Main, window->NavRootFocusScopeId, rel);
    ImGui::NavMoveRequestCancel();
    ImGui::SetNavCursorVisible(g_ui.last_device != InputDevice::Mouse);
}

// The largest scroll of the window's content as it is this frame. ImGui writes
// ScrollMax at the next Begin from the last frame's content, so the engine
// computes the current maximum itself (decision 6, fault C3).
float PageScrollMax(ImGuiWindow* window) {
    if (window == nullptr) return 0.0f;
    const float content_height = window->DC.CursorMaxPos.y - window->DC.CursorStartPos.y;
    const float max_scroll =
        content_height + window->WindowPadding.y * 2.0f - window->InnerRect.GetHeight();
    return max_scroll > 0.0f ? max_scroll : 0.0f;
}

// True when nav_window is the page or a child of it, so the nav item is in the
// page's content. Other windows keep their own scroll.
bool NavWindowIsPageOrChild(ImGuiWindow* nav_window, ImGuiWindow* page) {
    for (ImGuiWindow* window = nav_window; window != nullptr; window = window->ParentWindow)
        if (window == page) return true;
    return false;
}

// The fallback rect of a nav item that is not an md3 row (a Selectable, a
// header): its screen rect from ImGui turned into the page's content
// coordinates. False for another nav window or a missing item rect.
bool NavItemContentRect(const ImGuiContext& context, ImGuiWindow* page, ImGuiID nav_id,
                        md3::ContentRect* out) {
    if (page == nullptr || out == nullptr || context.NavId != nav_id) return false;
    ImGuiWindow* nav_window = context.NavWindow;
    if (nav_window == nullptr || !NavWindowIsPageOrChild(nav_window, page)) return false;
    const ImRect nav_rel = nav_window->NavRectRel[context.NavLayer];
    if (nav_rel.IsInverted()) return false;
    const ImRect nav_abs = ImGui::WindowRectRelToAbs(nav_window, nav_rel);
    const float scroll = page->Scroll.y;
    *out = md3::ScreenRectToContent(
        {nav_abs.Min.y, nav_abs.Max.y, page->DC.CursorStartPos.y + scroll, scroll});
    return true;
}

void DrawBottomBar() {
    const md3::Theme& theme = md3::CurrentTheme();
    const float s = theme.scale;
    const float padding = kPanelPaddingPx * s;
    const float height = kBottomBarHeightPx * s;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("##bottom_bar", ImVec2(0.0f, height), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar);
    const ImVec2 origin = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    const float center_y = origin.y + height * 0.5f;

    const InputDevice hint_owner = HintDeviceForInputMode();
    if (hint_owner != g_ui.hint_device) {
        g_ui.hint_old_device = g_ui.hint_device;
        g_ui.hint_device = hint_owner;
        g_ui.hint_fading = true;
        md3::ResetTween(kHintFadeInTweenId, 0.0f);
        md3::ResetTween(kHintFadeOutTweenId, 1.0f);
    }
    const float hint_in = md3::Tween(kHintFadeInTweenId, 1.0f, md3::kDurationShortMs, md3::kCurveStandard);
    float hint_out = 0.0f;
    if (g_ui.hint_fading) {
        hint_out = md3::Tween(kHintFadeOutTweenId, 0.0f, md3::kDurationShortMs, md3::kCurveStandard);
        if (hint_out <= 0.0f) g_ui.hint_fading = false;
    }
    const menu::MenuRow* selected_row = nullptr;
    if (g_ui.selected_row >= 0 && g_ui.selected_row < g_menu_count)
        selected_row = &g_menu_rows[g_ui.selected_row];
    const menu::MenuBarMode bar_mode = md3::TextEditing()                ? menu::MenuBarMode::kEdit
                                       : md3::AnyPopupOpen()             ? menu::MenuBarMode::kPopup
                                       : EngineMenuCaptureActive()       ? menu::MenuBarMode::kCapture
                                       : menu::MenuPaneFocused()         ? menu::MenuBarMode::kPane
                                                                         : menu::MenuBarMode::kNormal;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float hint_x = origin.x + padding;
    float hints_end = hint_x;
    if (g_ui.hint_fading && hint_out > 0.0f) {
        hints_end = std::max(hints_end, DrawHintsForDevice(draw, g_ui.hint_old_device, hint_x, center_y,
                                                            hint_out, theme, selected_row, bar_mode));
    }
    if (hint_in > 0.0f) {
        hints_end = std::max(hints_end, DrawHintsForDevice(draw, g_ui.hint_device, hint_x, center_y, hint_in,
                                                            theme, selected_row, bar_mode));
    }

    md3::PushMediumFontSize(md3::kLabelLargePx);
    ImGui::PushStyleColor(ImGuiCol_Text, md3::ToImU32(theme.scheme.on_surface_variant));
    const float restart_width =
        ImGui::CalcTextSize(kRestartMark).x + ImGui::CalcTextSize(" = applies after a restart").x;
    const float legend_x = origin.x + size.x - padding - restart_width;
    if (legend_x - hints_end >= kHintGroupGapPx * s) {
        const float line_y = (size.y - ImGui::GetTextLineHeight()) * 0.5f;
        ImGui::SetCursorPos(ImVec2(size.x - padding - restart_width, line_y));
        ImGui::Text("%s = applies after a restart", kRestartMark);
    }
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void DrawRail(float body_height, const menu::MenuColumns& columns) {
    const md3::Theme& theme = md3::CurrentTheme();
    const float s = theme.scale;
    const bool collapsed = !columns.wide;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(kRailPaddingXPx * s, kRailPaddingYPx * s));
    ImGui::BeginChild("##rail", ImVec2(columns.rail * s, body_height),
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    if (!collapsed) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float line_height = kRailTitleLineHeightPx * s;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImFont* font = ImGui::GetFont();
        if (draw != nullptr && font != nullptr) {
            const ImVec2 text_size = font->CalcTextSizeA(theme.title_large, FLT_MAX, 0.0f, kRailTitle);
            draw->AddText(font, theme.title_large,
                          ImVec2(origin.x + kRailTitleInsetPx * s,
                                 origin.y + (line_height - text_size.y) * 0.5f),
                          md3::FadeColor(md3::ToImU32(theme.scheme.on_surface)), kRailTitle);
        }
        ImGui::Dummy(ImVec2(0.0f, (kRailTitleLineHeightPx + kRailTitleGapPx) * s));
    }
    ImRect boxes[kPageCount];
    for (int page = 0; page < kPageCount; ++page) {
        const char* section = kRailSections[page];
        if (section != nullptr) {
            if (collapsed)
                ImGui::Dummy(ImVec2(0.0f, kRailSectionCollapsedPx * s));
            else
                md3::SectionLabel(section);
        }
        char id[32];
        std::snprintf(id, sizeof(id), "##rail_%d", page);
        const ImVec2 item_min = ImGui::GetCursorScreenPos();
        const ImVec2 item_size(ImGui::GetContentRegionAvail().x, md3::kRailItemHeightPx * s);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        const bool pressed =
            md3::NavItem(id, kRailIcons[page], kRailLabels[page], g_ui.page == page, collapsed);
        ImGui::PopItemFlag();
        boxes[page] = ImRect(item_min, ImVec2(item_min.x + item_size.x, item_min.y + item_size.y));
        if (pressed && page != g_ui.page) {
            if (md3::TextEditing())
                g_ui.pending_page = page;
            else
                g_ui.page = page;
        }
        // A page change with an edited field drops the field's focus so it commits: the nav focus leaves
        // the field and the active id clears, so a number or text field writes its line before the page
        // changes. This runs for LB/RB and Ctrl+Tab as well as a rail click.
        if (page == g_ui.pending_page && md3::TextEditing()) {
            ImGuiWindow* rail = ImGui::GetCurrentWindow();
            ImGui::SetNavWindow(rail);
            ImGui::SetNavID(0, ImGuiNavLayer_Main, rail->NavRootFocusScopeId, ImRect());
            ImGui::NavMoveRequestCancel();
            ImGui::ClearActiveID();
        }
    }
    // Keep the selected item fully visible after the page changes (LB/RB, Ctrl+Tab).
    if (g_ui.page >= 0 && g_ui.page < kPageCount && g_ui.page != g_ui.rail_page) {
        g_ui.rail_page = g_ui.page;
        ImGuiWindow* rail = ImGui::GetCurrentWindow();
        // The scroll counts from the top of the window padding, above the first item.
        const float content_top = rail->DC.CursorStartPos.y - rail->WindowPadding.y;
        const float top = boxes[g_ui.page].Min.y - content_top;
        const float bottom = boxes[g_ui.page].Max.y - content_top;
        const float target = md3::PageScrollTarget(
            {top, bottom, rail->InnerRect.GetHeight(), ImGui::GetScrollY(), PageScrollMax(rail),
             g_ui.page == 0, g_ui.page == kPageCount - 1});
        ImGui::SetScrollY(rail, target);
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

int SettingsPageByName(const char* name) {
    for (int page = 0; page < imgui_settings_pages(); ++page)
        if (std::strcmp(imgui_settings_page_name(page), name) == 0) return page;
    return -1;
}

int ReadSettingsRows(int page, ImguiSettingRow* rows, int max_rows) {
    int count = 0;
    while (count < max_rows && imgui_settings_row(page, count, &rows[count])) ++count;
    return count;
}

void SetSettingInt(const ImguiSettingRow& row, int value) {
    char text[16];
    std::snprintf(text, sizeof text, "%d", value);
    imgui_settings_set(row.key, text);
}

// 1 when the upscaler's library file is beside the program. Each answer is tested once for the session, and the
// file is not loaded.
bool UpscalerLibraryBesideProgram(int upscaler) {
    if (!UpscalerBuilt(upscaler)) return false;
    int slot = -1;
    for (int i = 0; i < kUpscalerLibraryCount; ++i)
        if (kUpscalerLibraryFiles[i].value == upscaler) slot = i;
    if (slot < 0) return true;
    static int present[kUpscalerLibraryCount];
    static bool tested[kUpscalerLibraryCount];
    if (tested[slot]) return present[slot] != 0;
    char* program = snx_executable(nullptr);
    char path[SNX_PATH_SIZE];
    const int named = snx_module_beside_path(program, kUpscalerLibraryFiles[slot].file, path, sizeof path);
    free(program);
    present[slot] = named == SNX_MODULE_PATH_OK && snx_is_file(path);
    tested[slot] = true;
    return present[slot] != 0;
}

// 1 when the upscaler's library file is missing from beside the program. A value of another platform is not missing.
static bool UpscalerLibraryMissing(int upscaler) {
    return UpscalerBuilt(upscaler) && !UpscalerLibraryBesideProgram(upscaler);
}

// The notice of the upscaler row when a library file is missing; NULL for another row or none missing.
const char* UpscalerMissingNotice(const ImguiSettingRow& row, char* out, size_t size) {
    if (row.key == nullptr || std::strcmp(row.key, "upscaler") != 0) return nullptr;
    if (!snx_module_missing_text(UpscalerLibraryMissing(ARCEUS_UPSCALER_DLSS),
                                 UpscalerLibraryMissing(ARCEUS_UPSCALER_FSR),
                                 UpscalerLibraryMissing(ARCEUS_UPSCALER_XESS), out, size))
        return nullptr;
    return out;
}

char g_pane_range[kPaneRangeMax];
char g_pane_default[kPaneDefaultMax];
char g_pane_notice[kUpscalerReasonSize];
menu::MenuPaneButton g_pane_buttons[kPaneButtonMax];

bool IsGameSettingsRow(const MenuRow& row) {
    return row.setting != nullptr || (row.key != nullptr && std::strcmp(row.key, kReduceMotionKey) == 0);
}

// Builds the pane buttons of a slot or binding row from its three actions, in the order A, X, Y,
// then the buttons that the page gave in content.
void BuildPaneButtons(const MenuRow& row, menu::MenuPaneContent& content) {
    const menu::MenuPaneButton* page_buttons = content.buttons;
    const int page_count = content.button_count > 0 ? content.button_count : 0;
    content.buttons = nullptr;
    content.button_count = 0;
    if (!menu::MenuRowHasPaneButtons(row.kind)) return;
    const menu::MenuRowActions actions = menu::MenuActionsOf(row);
    int count = 0;
    for (int b = 0; b < menu::kMenuButtonCount && count < kPaneButtonMax; ++b) {
        const menu::MenuButton button = static_cast<menu::MenuButton>(b);
        const menu::MenuRowAction& entry = actions.button[button];
        if (entry.action == menu::MenuAction::kNone) continue;
        const char* label = menu::MenuActionLabel(entry.action);
        if (label == nullptr) continue;
        menu::MenuPaneButton& out = g_pane_buttons[count];
        out = {};
        out.action = entry.action;
        out.label = label;
        out.enabled = entry.possible;
        if (entry.action == menu::MenuAction::kDelete)
            out.kind = md3::ButtonKind::ErrorOutlined;
        else if (button == menu::kMenuButtonA)
            out.kind = md3::ButtonKind::Filled;
        else if (button == menu::kMenuButtonX)
            out.kind = md3::ButtonKind::Tonal;
        else
            out.kind = md3::ButtonKind::Text;
        ++count;
    }
    for (int i = 0; i < page_count && page_buttons != nullptr && count < kPaneButtonMax; ++i)
        g_pane_buttons[count++] = page_buttons[i];
    content.buttons = count > 0 ? g_pane_buttons : nullptr;
    content.button_count = count;
}

const char* PaneNoteText(menu::MenuPaneNote note, bool dlss_missing) {
    switch (note) {
    case menu::MenuPaneNote::kAtOnce:
        return kPaneNoteAtOnce;
    case menu::MenuPaneNote::kAfterRestart:
        return kPaneNoteAfterRestart;
    case menu::MenuPaneNote::kSavedAfterRestart:
        return kPaneNoteSavedAfterRestart;
    case menu::MenuPaneNote::kHeld:
        return kPaneNoteHeld;
    case menu::MenuPaneNote::kBlocked:
        return dlss_missing ? kDlssModuleReason : kTextOnlySupporting;
    }
    return nullptr;
}

void BuildPaneChoices(const ImguiSettingRow& setting, menu::MenuPaneContent& content);

// The range of a setting whose shown number has a unit or an offset, such as 50% to 150% for the saved 0 to 100.
void BuildWordRange(const ImguiSettingRow& setting, int lo, int hi) {
    char low[kMenuValueMax];
    char high[kMenuValueMax];
    imgui_settings_word(setting.key, lo, low, sizeof low);
    imgui_settings_word(setting.key, hi, high, sizeof high);
    std::snprintf(g_pane_range, sizeof g_pane_range, "%s to %s", low, high);
}

// Fills the pane content of row; the strings point at the row data or the frame buffers above.
void BuildPaneContent(const MenuRow& row, const MenuControl& control, menu::MenuPaneContent& content) {
    content = menu::MenuPaneContent{};
    const ImguiSettingRow* setting = row.setting;
    content.row_id = menu::MenuRowId(row.key);
    content.title = row.label;
    if (setting != nullptr) {
        content.help = setting->help;
        content.notice = UpscalerMissingNotice(*setting, g_pane_notice, sizeof g_pane_notice);
        if (row.kind == menu::MenuRowKind::kDropdown) BuildPaneChoices(*setting, content);
        if (row.kind == menu::MenuRowKind::kSlider || row.kind == menu::MenuRowKind::kNumber) {
            if (row.kind == menu::MenuRowKind::kSlider && control.is_float)
                std::snprintf(g_pane_range, sizeof g_pane_range, "%.2f to %.2f", control.flo, control.fhi);
            else if (row.kind == menu::MenuRowKind::kSlider && setting->words != nullptr && setting->words[0] == '#')
                BuildWordRange(*setting, control.lo, control.hi);
            else
                std::snprintf(g_pane_range, sizeof g_pane_range, "%d to %d", control.lo, control.hi);
            content.range_text = g_pane_range;
        }
        if (imgui_settings_default_text(setting->key, g_pane_default, sizeof g_pane_default) != 0 &&
            g_pane_default[0] != '\0') {
            if (row.kind == menu::MenuRowKind::kSwitch) {
                const long value = setting->def != nullptr ? std::strtol(setting->def, nullptr, 10) : 0;
                content.default_text = value != 0 ? "On" : "Off";
            } else {
                content.default_text = g_pane_default;
            }
        }
    } else if (row.key != nullptr && std::strcmp(row.key, kReduceMotionKey) == 0) {
        content.help = kReduceMotionHelp;
    } else if (row.key != nullptr && std::strcmp(row.key, kShadowQualityKey) == 0) {
        content.help = kShadowQualityHelp;
    }
    if (IsGameSettingsRow(row) || g_ui.page != kPageGame) {
        const bool dlss_missing = setting != nullptr && setting->key != nullptr &&
                                  std::strcmp(setting->key, "dlss_preset") == 0 &&
                                  !UpscalerLibraryBesideProgram(ARCEUS_UPSCALER_DLSS);
        const bool blocked = dlss_missing || row.kind == menu::MenuRowKind::kValue;
        const ImguiSettingRow* note_row = setting;
        ImguiSettingRow shadow_note{};
        if (setting == nullptr && row.key != nullptr && std::strcmp(row.key, kShadowQualityKey) == 0) {
            ImguiSettingRow distance{}, sharp_range{}, resolution{};
            if (imgui_settings_row_key(kShadowDistanceKey, &distance) &&
                imgui_settings_row_key(kSharpRangeKey, &sharp_range) &&
                imgui_settings_row_key(kShadowResolutionKey, &resolution)) {
                shadow_note.flags = distance.flags | sharp_range.flags | resolution.flags;
                note_row = &shadow_note;
            }
        }
        content.note = PaneNoteText(menu::MenuPaneNoteOf(note_row, blocked), dlss_missing);
    }
    if (g_ui.page == kPageGame)
        EngineMenuGamePane(row, content);
    else if (g_ui.page == kPageKeyboard)
        EngineMenuKeyboardPane(row, content);
    else if (g_ui.page == kPageControllers)
        EngineMenuControllersPane(row, content);
    else if (g_ui.page == kPageOnScreenControls)
        EngineMenuOnScreenControlsPane(row, content);
    else if (g_ui.page == kPageDebug)
        EngineMenuDebugPane(row, content);
    else if (g_ui.page == kPageAbout)
        EngineMenuAboutPane(row, content);
    BuildPaneButtons(row, content);
}

struct RowChoices {
    char values[kMenuComboMax][kMenuValueMax];
    char labels[kMenuComboMax][kMenuValueMax];
    const char* items[kMenuComboMax];
    int disabled[kMenuComboMax];
    int count = 0;
    int index = 0;
    int disabled_count = 0;
    int word_count = 0;
    int custom_index = 0;
    bool custom_on = false;
};

// Filled by FillMenuChoiceFacts in each page row build. The page row build and the choice builders that read
// these facts run on the thread that builds the menu now.
menu::MenuChoiceFacts g_menu_choice_facts{};

// Fills the choice facts from the runtime: the libraries beside the program and the render_resolution row.
void FillMenuChoiceFacts() {
    g_menu_choice_facts = menu::MenuChoiceFacts{};
    for (int value = 0; value < menu::kMenuUpscalerValueCount; ++value)
        g_menu_choice_facts.upscaler_library[value] = UpscalerLibraryBesideProgram(value);
    g_menu_choice_facts.render_resolution = 1; /* 1080p, the row's default */
    ImguiSettingRow render_row{};
    if (imgui_settings_row_key("render_resolution", &render_row))
        g_menu_choice_facts.render_resolution = render_row.ivalue;
}

// The item list of an int whose values are words, with its disabled items from the choice rules.
void BuildIntWordsChoices(const ImguiSettingRow& row, RowChoices& out) {
    out = RowChoices{};
    const int step = row.step > 0 ? row.step : 1;
    const int lo = static_cast<int>(row.lo);
    int count = static_cast<int>((row.hi - row.lo) / step) + 1;
    if (count < 1) count = 1;
    if (count > kMenuComboMax) count = kMenuComboMax;
    int index = 0;
    for (int i = 0; i < count; ++i) {
        const int value = lo + i * step;
        std::snprintf(out.values[i], kMenuValueMax, "%d", value);
        imgui_settings_word(row.key, value, out.labels[i], kMenuValueMax);
        out.items[i] = out.labels[i];
        if (value == row.ivalue) index = i;
    }
    int disabled_count = 0;
    for (int i = 0; i < count; ++i) {
        const int value = lo + i * step;
        if (menu::MenuChoiceDisabled(row.key, value, g_menu_choice_facts)) out.disabled[disabled_count++] = i;
    }
    out.count = count;
    out.index = index;
    out.disabled_count = disabled_count;
    out.word_count = count;
}

// The item list of a text whose values are words; an unknown value gets its "(custom)" item.
void BuildTextWordsChoices(const ImguiSettingRow& row, RowChoices& out) {
    out = RowChoices{};
    int count = 0;
    int index = -1;
    while (count < kMenuComboMax &&
           imgui_settings_text_word(row.key, count, out.values[count], kMenuValueMax, out.labels[count],
                                    kMenuValueMax)) {
        out.items[count] = out.labels[count];
        if (std::strcmp(out.values[count], row.text) == 0) index = count;
        ++count;
    }
    const int word_count = count;
    if (count == 0) return;
    if (index < 0 && count < kMenuComboMax) {
        std::snprintf(out.labels[count], kMenuValueMax, "%s (custom)", row.text);
        out.items[count] = out.labels[count];
        index = count;
        ++count;
    }
    if (index < 0) index = 0;
    out.count = count;
    out.index = index;
    out.word_count = word_count;
}

bool PresetShowsCustom(const ImguiSettingRow& row) {
    if (row.presets <= 0 || (row.flags & IMGUI_SETTING_CUSTOM) == 0) return false;
    if (g_custom_key != nullptr && std::strcmp(g_custom_key, row.key) == 0) return true;
    const double now = row.type == IMGUI_SETTING_FLOAT ? static_cast<double>(row.fvalue) : static_cast<double>(row.ivalue);
    for (int i = 0; i < row.presets; ++i) {
        char value[kMenuValueMax];
        char label[kMenuValueMax];
        double number = 0.0;
        if (!imgui_settings_preset(row.key, i, value, sizeof value, label, sizeof label, &number)) return false;
        if (std::fabs(number - now) < kPresetEpsilon) return false;
    }
    return true;
}

// The item list of a setting chosen from presets, with its Custom item.
void BuildPresetChoices(const ImguiSettingRow& row, RowChoices& out) {
    out = RowChoices{};
    int count = row.presets;
    if (count < 0) count = 0;
    if (count > kMenuComboMax - 1) count = kMenuComboMax - 1;
    const double now = row.type == IMGUI_SETTING_FLOAT ? static_cast<double>(row.fvalue) : static_cast<double>(row.ivalue);
    int at = -1;
    for (int i = 0; i < count; ++i) {
        double number = 0.0;
        if (!imgui_settings_preset(row.key, i, out.values[i], kMenuValueMax, out.labels[i], kMenuValueMax, &number)) {
            count = i;
            break;
        }
        out.items[i] = out.labels[i];
        if (std::fabs(number - now) < kPresetEpsilon) at = i;
    }
    const bool custom_row = (row.flags & IMGUI_SETTING_CUSTOM) != 0;
    const int custom_index = count;
    if (custom_row && count < kMenuComboMax) {
        out.items[count] = "Custom";
        ++count;
    }
    const bool custom_on = custom_row && PresetShowsCustom(row);
    out.count = count;
    out.index = custom_on ? custom_index : (at >= 0 ? at : 0);
    out.custom_index = custom_index;
    out.custom_on = custom_on;
    out.word_count = count;
}

void BuildChoices(const ImguiSettingRow& row, RowChoices& out) {
    if (row.presets > 0)
        BuildPresetChoices(row, out);
    else if (row.type == IMGUI_SETTING_TEXT)
        BuildTextWordsChoices(row, out);
    else
        BuildIntWordsChoices(row, out);
}

const ImguiSettingRow* FindSettingRow(const ImguiSettingRow* rows, int count, const char* key) {
    for (int i = 0; i < count; ++i)
        if (rows[i].key != nullptr && std::strcmp(rows[i].key, key) == 0) return &rows[i];
    return nullptr;
}

// The shown flag of each row: the upscaler rows are hidden unless their anti-aliasing and upscaler values apply.
void ReadSettingsShown(const ImguiSettingRow* rows, int count, int* shown) {
    const ImguiSettingRow* anti_aliasing = nullptr;
    const ImguiSettingRow* upscaler = nullptr;
    for (int i = 0; i < count; ++i) {
        if (rows[i].key == nullptr) continue;
        if (std::strcmp(rows[i].key, "anti_aliasing") == 0) anti_aliasing = &rows[i];
        if (std::strcmp(rows[i].key, "upscaler") == 0) upscaler = &rows[i];
    }
    for (int i = 0; i < count; ++i) shown[i] = menu_settings_row_shown(&rows[i], anti_aliasing, upscaler);
}

const char* const kWindowGroup = "Window";
const char* const kLanguageMotionGroup = "Language and motion";
const char* const kReduceMotionLabel = "Reduce motion";
const char* const kCustomFpsLabel = "Custom FPS limit";
const char* const kCustomValueLabel = "Custom value";

// The pane's choice list of a dropdown: built by BuildChoices and live until the end of the frame.
constexpr int kPaneChoiceMax = kMenuComboMax;
RowChoices g_pane_choices;
menu::MenuPaneChoice g_pane_choice_list[kPaneChoiceMax];

// The static storage of the lists of the five pages.
MenuRow g_menu_rows[kMenuRowMax];
MenuControl g_menu_controls[kMenuRowMax];
ImguiSettingRow g_menu_settings[kMenuRowMax];
int g_menu_shown[kMenuRowMax];
int g_menu_custom[kMenuRowMax];
menu::MenuModelRow g_menu_model[kMenuRowMax];
char g_menu_values[kMenuRowMax][md3::kTextFieldMax];
char g_menu_keys[kMenuRowMax][kMenuKeyMax];
RowChoices g_dropdown_choices;
const char* g_shadow_choices[kMenuComboMax];
int g_menu_count = 0;
const char* g_dropped_row_keys_logged[kMenuRowMax] = {};
int g_dropped_row_keys_logged_count = 0;

// The pane's choice list of a dropdown whose setting has choice texts, in the dropdown's order and with the same
// labels, saved values and active choice; no list for a dropdown that has none.
void BuildPaneChoices(const ImguiSettingRow& setting, menu::MenuPaneContent& content) {
    if (setting.key == nullptr) return;
    BuildChoices(setting, g_pane_choices);
    if (g_pane_choices.count <= 0 || g_pane_choices.count > kPaneChoiceMax) return;
    int texts = 0;
    for (int i = 0; i < g_pane_choices.count; ++i) {
        const char* value = g_pane_choices.values[i];
        menu::MenuPaneChoice& out = g_pane_choice_list[i];
        out = {};
        out.label = g_pane_choices.items[i];
        out.text = value[0] != '\0' ? imgui_settings_choice_text(setting.key, value) : nullptr;
        out.active = i == g_pane_choices.index;
        if (out.text != nullptr) ++texts;
    }
    if (texts == 0) return;
    content.choices = g_pane_choice_list;
    content.choice_count = g_pane_choices.count;
}

void BuildSettingMenuItem(int slot, const ImguiSettingRow& setting, bool custom, const char* group) {
    MenuRow row{};
    MenuControl control{};
    const bool locked = (setting.flags & IMGUI_SETTING_LOCKED) != 0;
    row.enabled = !(locked || menu::MenuRowDisabled(setting.key, g_menu_choice_facts));
    row.restart = (setting.flags & IMGUI_SETTING_STARTUP) != 0;
    row.setting = &setting;
    row.group = group;
    if (custom) {
        if (setting.key != nullptr)
            std::snprintf(g_menu_keys[slot], sizeof g_menu_keys[slot], "%s.custom", setting.key);
        else
            std::snprintf(g_menu_keys[slot], sizeof g_menu_keys[slot], "custom");
        row.key = g_menu_keys[slot];
        row.label = setting.key != nullptr && std::strcmp(setting.key, "fps_limit") == 0 ? kCustomFpsLabel
                                                                                         : kCustomValueLabel;
        row.kind = menu::MenuRowKind::kNumber;
        control.lo = static_cast<int>(setting.lo);
        control.hi = static_cast<int>(setting.hi);
        control.ivalue = setting.ivalue;
        if (control.ivalue < control.lo) control.ivalue = control.lo;
        if (control.ivalue > control.hi) control.ivalue = control.hi;
        control.step = setting.step > 0 ? setting.step : 1;
        std::snprintf(g_menu_values[slot], sizeof g_menu_values[slot], "%d", control.ivalue);
        row.value = g_menu_values[slot];
        g_menu_rows[slot] = row;
        g_menu_controls[slot] = control;
        return;
    }
    row.key = setting.key;
    row.label = setting.name != nullptr ? setting.name : setting.key;
    menu::MenuRowKind kind = menu::MenuRowKind::kValue;
    if (!menu::MenuRowKindOfSetting(&setting, &kind)) {
        row.kind = menu::MenuRowKind::kValue;
        g_menu_rows[slot] = row;
        g_menu_controls[slot] = control;
        return;
    }
    if (kind == menu::MenuRowKind::kText) {
        if (setting.key == nullptr || setting.text_size == 0 || setting.text_size > md3::kTextFieldMax ||
            !imgui_settings_text(setting.key, g_menu_values[slot], sizeof g_menu_values[slot])) {
            LOG_LIMIT(kTextFieldLogMax, "engine menu: %s has no text field of size %zu\n",
                      setting.key != nullptr ? setting.key : "", setting.text_size);
            kind = menu::MenuRowKind::kValue;
        } else {
            control.text = g_menu_values[slot];
            control.text_size = setting.text_size;
        }
    }
    if (kind == menu::MenuRowKind::kValue) {
        if (setting.key == nullptr || !imgui_settings_text(setting.key, g_menu_values[slot], sizeof g_menu_values[slot]))
            std::snprintf(g_menu_values[slot], sizeof g_menu_values[slot], "%s", setting.text);
    }
    row.kind = kind;
    switch (kind) {
    case menu::MenuRowKind::kSwitch:
        control.on = setting.ivalue != 0;
        break;
    case menu::MenuRowKind::kDropdown: {
        RowChoices choices;
        BuildChoices(setting, choices);
        if (choices.count > 0 && choices.index >= 0 && choices.index < choices.count &&
            choices.items[choices.index] != nullptr)
            std::snprintf(g_menu_values[slot], sizeof g_menu_values[slot], "%s", choices.items[choices.index]);
        row.value = g_menu_values[slot];
        break;
    }
    case menu::MenuRowKind::kSlider:
        if (menu_settings_widget(&setting) == MENU_WIDGET_SLIDER_FLOAT) {
            control.is_float = true;
            control.fvalue = setting.fvalue;
            control.flo = static_cast<float>(setting.lo);
            control.fhi = static_cast<float>(setting.hi);
            std::snprintf(g_menu_values[slot], sizeof g_menu_values[slot], "%.2f", control.fvalue);
        } else {
            control.ivalue = setting.ivalue;
            control.lo = static_cast<int>(setting.lo);
            control.hi = static_cast<int>(setting.hi);
            control.step = setting.step > 0 ? setting.step : 1;
            if (setting.words != nullptr)
                imgui_settings_word(setting.key, control.ivalue, g_menu_values[slot], sizeof g_menu_values[slot]);
            else
                std::snprintf(g_menu_values[slot], sizeof g_menu_values[slot], "%d", control.ivalue);
        }
        row.value = g_menu_values[slot];
        break;
    case menu::MenuRowKind::kNumber:
        control.ivalue = setting.ivalue;
        control.lo = static_cast<int>(setting.lo);
        control.hi = static_cast<int>(setting.hi);
        control.step = setting.step > 0 ? setting.step : 1;
        std::snprintf(g_menu_values[slot], sizeof g_menu_values[slot], "%d", control.ivalue);
        row.value = g_menu_values[slot];
        break;
    case menu::MenuRowKind::kText:
    case menu::MenuRowKind::kValue:
        row.value = g_menu_values[slot];
        break;
    case menu::MenuRowKind::kAction:
    case menu::MenuRowKind::kSlotUsed:
    case menu::MenuRowKind::kSlotEmpty:
    case menu::MenuRowKind::kSlotAuto:
    case menu::MenuRowKind::kKeyBinding:
    case menu::MenuRowKind::kPadBinding:
        break;
    }
    g_menu_rows[slot] = row;
    g_menu_controls[slot] = control;
}

// The index of the shadow preset whose values match the three settings rows, or -1.
int ShadowPresetIndex(const ImguiSettingRow* distance, const ImguiSettingRow* sharp_range,
                      const ImguiSettingRow* resolution) {
    if (distance == nullptr || sharp_range == nullptr || resolution == nullptr) return -1;
    return menu_shadow_preset_index(distance->fvalue, sharp_range->fvalue, resolution->ivalue);
}

// The value text of the Shadow quality row: the preset name, or Custom when no preset matches.
const char* ShadowPresetValue(const ImguiSettingRow* distance, const ImguiSettingRow* sharp_range,
                              const ImguiSettingRow* resolution) {
    const int index = ShadowPresetIndex(distance, sharp_range, resolution);
    if (index >= 0) {
        const char* name = nullptr;
        float value = 0.0f;
        float range = 0.0f;
        int choice = 0;
        if (menu_shadow_preset_get(index, &name, &value, &range, &choice) && name != nullptr) return name;
    }
    return kShadowCustomLabel;
}

// Fills the Shadow quality row of the settings list: its value, its restart mark and its locked state.
void BuildShadowPresetRow(int slot, const ImguiSettingRow& distance, const ImguiSettingRow& sharp_range,
                          const ImguiSettingRow& resolution, const char* group) {
    MenuRow row{};
    MenuControl control{};
    row.key = kShadowQualityKey;
    row.label = kShadowQualityLabel;
    row.kind = menu::MenuRowKind::kDropdown;
    row.group = group;
    row.value = ShadowPresetValue(&distance, &sharp_range, &resolution);
    const int flags = distance.flags | sharp_range.flags | resolution.flags;
    row.enabled = (flags & IMGUI_SETTING_LOCKED) == 0;
    row.restart = (resolution.flags & IMGUI_SETTING_STARTUP) != 0;
    row.setting = nullptr;
    g_menu_rows[slot] = row;
    g_menu_controls[slot] = control;
}

// 1 and the three rows when the page has all three shadow settings rows.
bool FindShadowRows(const ImguiSettingRow* rows, int count, const ImguiSettingRow** distance,
                    const ImguiSettingRow** sharp_range, const ImguiSettingRow** resolution) {
    *distance = FindSettingRow(rows, count, kShadowDistanceKey);
    *sharp_range = FindSettingRow(rows, count, kSharpRangeKey);
    *resolution = FindSettingRow(rows, count, kShadowResolutionKey);
    return *distance != nullptr && *sharp_range != nullptr && *resolution != nullptr;
}

// The choices of the Shadow quality row: the presets, and Custom when no preset matches.
menu::MenuChoices ShadowPresetChoices(void) {
    menu::MenuChoices result{};
    ImguiSettingRow distance{}, sharp_range{}, resolution{};
    if (!imgui_settings_row_key(kShadowDistanceKey, &distance) ||
        !imgui_settings_row_key(kSharpRangeKey, &sharp_range) ||
        !imgui_settings_row_key(kShadowResolutionKey, &resolution))
        return result;
    const int preset_count = menu_shadow_preset_count();
    int count = 0;
    for (int i = 0; i < preset_count && count < kMenuComboMax; ++i) {
        const char* name = nullptr;
        float value = 0.0f;
        float range = 0.0f;
        int choice = 0;
        if (!menu_shadow_preset_get(i, &name, &value, &range, &choice)) break;
        g_shadow_choices[count++] = name;
    }
    const int index = ShadowPresetIndex(&distance, &sharp_range, &resolution);
    const int custom_index = count;
    if (index < 0 && count < kMenuComboMax) g_shadow_choices[count++] = kShadowCustomLabel;
    result.items = g_shadow_choices;
    result.count = count;
    result.index = index < 0 ? custom_index : index;
    if (result.index >= result.count) result.index = 0;
    return result;
}

// Applies a shadow preset to its three settings, as the old combo did.
void ApplyShadowPreset(int index) {
    const char* name = nullptr;
    float distance = 0.0f;
    float sharp_range = 0.0f;
    int resolution = 0;
    if (!menu_shadow_preset_get(index, &name, &distance, &sharp_range, &resolution)) return;
    char distance_text[kShadowValueTextMax];
    char sharp_range_text[kShadowValueTextMax];
    char resolution_text[kShadowValueTextMax];
    std::snprintf(distance_text, sizeof distance_text, "%.6g", static_cast<double>(distance));
    std::snprintf(sharp_range_text, sizeof sharp_range_text, "%.6g", static_cast<double>(sharp_range));
    std::snprintf(resolution_text, sizeof resolution_text, "%d", resolution);
    imgui_settings_set(kShadowDistanceKey, distance_text);
    imgui_settings_set(kSharpRangeKey, sharp_range_text);
    imgui_settings_set(kShadowResolutionKey, resolution_text);
}

int BuildModelRowsListAt(const char* page_name, bool display_groups, const char* fixed_group, int base) {
    const int page = SettingsPageByName(page_name);
    if (page < 0 || base < 0 || base >= kMenuRowMax) return 0;
    const int count = ReadSettingsRows(page, g_menu_settings + base, kMenuRowMax - base);
    ReadSettingsShown(g_menu_settings + base, count, g_menu_shown);
    for (int i = 0; i < count; ++i) {
        const ImguiSettingRow& setting = g_menu_settings[base + i];
        g_menu_custom[i] = (g_menu_shown[i] && setting.key != nullptr &&
                            menu_settings_widget(&setting) == MENU_WIDGET_COMBO && PresetShowsCustom(setting))
                               ? 1
                               : 0;
    }
    const char* dropped_keys[kMenuRowMax] = {};
    menu::MenuModelDrops drops{dropped_keys, kMenuRowMax, 0};
    const int model_count = menu::MenuModelRows(g_menu_settings + base, g_menu_shown, g_menu_custom, count,
                                                g_menu_model, kMenuRowMax, &drops);
    for (int i = 0; i < drops.count; ++i) {
        const char* key = dropped_keys[i] != nullptr ? dropped_keys[i] : "";
        bool logged = false;
        for (int k = 0; k < g_dropped_row_keys_logged_count; ++k)
            if (std::strcmp(g_dropped_row_keys_logged[k], key) == 0) {
                logged = true;
                break;
            }
        if (logged) continue;
        if (g_dropped_row_keys_logged_count >= kMenuRowMax) break;
        g_dropped_row_keys_logged[g_dropped_row_keys_logged_count++] = key;
        LOG("engine menu: %s has no widget for this row type\n", key);
    }
    int out = 0;
    bool language_started = false;
    bool shadow_added = false;
    for (int m = 0; m < model_count && base + out < kMenuRowMax; ++m) {
        const menu::MenuModelRow& entry = g_menu_model[m];
        const ImguiSettingRow& setting = g_menu_settings[base + entry.index];
        const char* group = entry.group;
        if (fixed_group != nullptr) {
            group = out == 0 ? fixed_group : nullptr;
        } else if (display_groups) {
            if (entry.custom) {
                group = nullptr;
            } else if (setting.key != nullptr && std::strcmp(setting.key, "fullscreen") == 0) {
                group = kWindowGroup;
            } else if (!language_started) {
                group = kLanguageMotionGroup;
                language_started = true;
            } else {
                group = nullptr;
            }
        }
        if (!entry.custom && entry.group != nullptr && !shadow_added &&
            std::strcmp(entry.group, kShadowsGroup) == 0) {
            const ImguiSettingRow *distance = nullptr, *sharp_range = nullptr, *resolution = nullptr;
            if (FindShadowRows(g_menu_settings + base, count, &distance, &sharp_range, &resolution)) {
                BuildShadowPresetRow(base + out, *distance, *sharp_range, *resolution, entry.group);
                shadow_added = true;
                ++out;
                if (base + out >= kMenuRowMax) break;
                group = nullptr;
            }
        }
        BuildSettingMenuItem(base + out, setting, entry.custom, group);
        ++out;
    }
    if (display_groups && fixed_group == nullptr && base + out < kMenuRowMax) {
        const int slot = base + out;
        MenuRow row{};
        MenuControl control{};
        row.key = kReduceMotionKey;
        row.label = kReduceMotionLabel;
        row.kind = menu::MenuRowKind::kSwitch;
        row.enabled = true;
        row.restart = false;
        row.value = nullptr;
        row.setting = nullptr;
        row.group = nullptr;
        control.on = g_ui.reduce_motion;
        g_menu_rows[slot] = row;
        g_menu_controls[slot] = control;
        ++out;
    }
    return out;
}

int BuildModelRowsList(const char* page_name, bool display_groups) {
    return BuildModelRowsListAt(page_name, display_groups, nullptr, 0);
}

void BuildListPageRows(int page, bool menu_open, const ImguiFrame* frame) {
    g_menu_count = 0;
    FillMenuChoiceFacts();
    if (page == kPageGame) {
        EngineMenuGameBuildRows();
        return;
    }
    if (page == kPageKeyboard) {
        EngineMenuKeyboardBuildRows(menu_open);
        return;
    }
    if (page == kPageControllers) {
        EngineMenuControllersBuildRows(menu_open);
        return;
    }
    if (page == kPageOnScreenControls) {
        EngineMenuOnScreenControlsBuildRows();
        return;
    }
    if (page == kPageDebug) {
        EngineMenuDebugBuildRows(frame);
        return;
    }
    if (page == kPageAbout) {
        EngineMenuAboutBuildRows();
        return;
    }
    int count = 0;
    if (page == kPageDisplay)
        count = BuildModelRowsList(kDisplayPageName, true);
    else if (page == kPageVisuals)
        count = BuildModelRowsList(kVisualsPageName, false);
    else if (page == kPageGraphics)
        count = BuildModelRowsList(kGraphicsPageName, false);
    else if (page == kPagePerformance)
        count = BuildModelRowsList(kPerformancePageName, false);
    else if (page == kPageMouse)
        count = BuildModelRowsList(kMousePageName, false);
    g_menu_count = count;
}

menu::MenuChoices ListChoices(int row) {
    menu::MenuChoices result{};
    if (row < 0 || row >= g_menu_count) return result;
    const MenuRow& item = g_menu_rows[row];
    if (item.setting == nullptr) {
        if (g_ui.page == kPageControllers) return EngineMenuControllersChoices(item);
        if (item.key != nullptr && std::strcmp(item.key, kShadowQualityKey) == 0) return ShadowPresetChoices();
        return result;
    }
    BuildChoices(*item.setting, g_dropdown_choices);
    result.items = g_dropdown_choices.items;
    result.count = g_dropdown_choices.count;
    result.index = g_dropdown_choices.index;
    result.disabled = g_dropdown_choices.disabled;
    result.disabled_count = g_dropdown_choices.disabled_count;
    return result;
}

void RunSettingAction(const MenuRow& row, menu::MenuAction action) {
    if (action != menu::MenuAction::kToggle) return;
    if (row.setting != nullptr) {
        imgui_settings_set(row.setting->key, row.setting->ivalue != 0 ? "0" : "1");
        return;
    }
    if (row.key != nullptr && std::strcmp(row.key, kReduceMotionKey) == 0)
        g_ui.reduce_motion = !g_ui.reduce_motion;
}

// The one path that runs an action of a row, from the row, X/Y or a pane button.
void RunRowAction(const MenuRow& row, menu::MenuAction action) {
    if (action == menu::MenuAction::kNone) return;
    if (g_ui.page == kPageOnScreenControls && EngineMenuOnScreenControlsTakesAction(row.key)) {
        EngineMenuOnScreenControlsRunAction(row, action);
        return;
    }
    if (row.setting != nullptr || (row.key != nullptr && std::strcmp(row.key, kReduceMotionKey) == 0)) {
        RunSettingAction(row, action);
        return;
    }
    if (g_ui.page == kPageGame)
        EngineMenuGameRunAction(row, action);
    else if (g_ui.page == kPageKeyboard)
        EngineMenuKeyboardRunAction(row, action);
    else if (g_ui.page == kPageControllers)
        EngineMenuControllersRunAction(row, action);
    else if (g_ui.page == kPageOnScreenControls)
        EngineMenuOnScreenControlsRunAction(row, action);
    else if (g_ui.page == kPageDebug)
        EngineMenuDebugRunAction(row, action);
    else if (g_ui.page == kPageAbout)
        EngineMenuAboutRunAction(row, action);
}

void HandleRowXY(const MenuRow& row) {
    const bool popup = md3::AnyPopupOpen();
    const bool edit = md3::TextEditing() || menu::MenuListBusy();
    if (menu::MenuBackTargetOf(popup, edit, EngineMenuCaptureActive(), menu::MenuPaneFocused()) !=
        menu::MenuBackTarget::kMenu)
        return;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) {
        const menu::MenuAction action = menu::MenuActionFor(row, menu::kMenuButtonX);
        if (action != menu::MenuAction::kNone) RunRowAction(row, action);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) {
        const menu::MenuAction action = menu::MenuActionFor(row, menu::kMenuButtonY);
        if (action != menu::MenuAction::kNone) RunRowAction(row, action);
    }
}

void ApplyListEvent(const MenuEvent& event) {
    if (event.type == menu::MenuEventType::kNone) return;
    if (event.row < 0 || event.row >= g_menu_count) return;
    const MenuRow& row = g_menu_rows[event.row];
    const MenuControl& control = g_menu_controls[event.row];
    const ImguiSettingRow* setting = row.setting;
    switch (event.type) {
    case menu::MenuEventType::kNone:
        return;
    case menu::MenuEventType::kAction:
        RunRowAction(row, event.action);
        return;
    case menu::MenuEventType::kEnterPane:
        if (menu::MenuRowCanEnterPane(row)) menu::MenuPaneEnter();
        return;
    case menu::MenuEventType::kChoice: {
        if (setting == nullptr) {
            if (g_ui.page == kPageControllers)
                EngineMenuControllersChoice(row, event.ivalue);
            else if (row.key != nullptr && std::strcmp(row.key, kShadowQualityKey) == 0)
                ApplyShadowPreset(event.ivalue);
            return;
        }
        RowChoices choices;
        BuildChoices(*setting, choices);
        if (event.ivalue < 0 || event.ivalue >= choices.count) return;
        if (setting->presets > 0) {
            if (event.ivalue == choices.custom_index) {
                g_custom_key = setting->key;
            } else if (event.ivalue < choices.custom_index) {
                g_custom_key = nullptr;
                imgui_settings_set(setting->key, choices.values[event.ivalue]);
            }
        } else if (setting->type == IMGUI_SETTING_TEXT) {
            if (event.ivalue < choices.word_count)
                imgui_settings_set(setting->key, choices.values[event.ivalue]);
        } else {
            const int step = setting->step > 0 ? setting->step : 1;
            const int value = static_cast<int>(setting->lo) + event.ivalue * step;
            if (value != setting->ivalue) SetSettingInt(*setting, value);
        }
        return;
    }
    case menu::MenuEventType::kInt:
        if (setting != nullptr) {
            if (event.ivalue != setting->ivalue) SetSettingInt(*setting, event.ivalue);
        } else if (g_ui.page == kPageControllers) {
            EngineMenuControllersInt(row, event.ivalue);
        }
        return;
    case menu::MenuEventType::kFloat:
        if (setting != nullptr) {
            float value = event.fvalue;
            const float lo = static_cast<float>(setting->lo);
            const float hi = static_cast<float>(setting->hi);
            if (value < lo) value = lo;
            if (value > hi) value = hi;
            if (value == setting->fvalue) return;
            char text[16];
            std::snprintf(text, sizeof text, "%.6g", static_cast<double>(value));
            imgui_settings_set(setting->key, text);
        }
        return;
    case menu::MenuEventType::kText:
        if (setting != nullptr && control.text != nullptr) imgui_settings_set(setting->key, control.text);
        return;
    }
}

// The waiting capture takes the D-pad from the pane's own focus move.
void HoldCaptureNavKeys() {
    if (!EngineMenuCaptureActive()) return;
    for (ImGuiKey key : kCaptureNavKeys)
        ImGui::SetKeyOwner(key, kMenuKeyOwner, ImGuiInputFlags_LockThisFrame);
}

bool DrawListPage(int page, bool menu_open, const ImguiFrame* frame, float width_px, bool focus_selected,
                  bool nav_cursor, menu::MenuListFocus* focus_out) {
    EngineMenuInputPage(page == kPageKeyboard, page == kPageControllers);
    BuildListPageRows(page, menu_open, frame);
    HoldCaptureNavKeys();
    const bool frozen = !menu_open || md3::AnyPopupOpen() || md3::TextEditing() || menu::MenuListBusy() ||
                        menu::MenuPaneFocused() || EngineMenuCaptureActive();
    int selected = -1;
    menu::MenuListFocus focus{};
    const menu::MenuEvent event =
        menu::MenuListDraw(g_ui.selection, g_menu_rows, g_menu_controls, g_menu_count, width_px, frozen,
                           focus_selected, nav_cursor, &ListChoices, &selected, &focus);
    if (menu_open) ApplyListEvent(event);
    // The panel still draws while it closes: no action may start then.
    if (menu_open && selected >= 0 && selected < g_menu_count) HandleRowXY(g_menu_rows[selected]);
    if (focus_out != nullptr) *focus_out = focus;
    g_ui.selected_row = selected;
    return page == kPageDebug;
}

bool DrawPanel(bool menu_open, const ImguiFrame* frame) {
    const md3::Theme& theme = md3::CurrentTheme();
    const float s = theme.scale;
    const menu::MenuColumns columns = menu::ComputeMenuColumns(frame->window_w, theme.scale);
    ImGuiViewport* viewport = ImGui::GetMainViewport();

    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    if (g_ui.focus_panel) {
        ImGui::SetNextWindowFocus();
        g_ui.focus_panel = false;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, md3::ToImU32(theme.scheme.surface));
    ImGui::Begin("##panel", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    if (g_ui.panel_offset > 0.0f) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + g_ui.panel_offset * s);

    float body_height = ImGui::GetContentRegionAvail().y - kBottomBarHeightPx * s - ImGui::GetStyle().ItemSpacing.y;
    if (body_height < 1.0f) body_height = 1.0f;

    const ImVec2 body_origin = ImGui::GetCursorScreenPos();
    DrawRail(body_height, columns);
    ImGui::SameLine(0.0f, 0.0f);

    const bool page_changed = g_ui.page != g_ui.anim_page;
    if (page_changed) {
        g_ui.anim_page = g_ui.page;
        md3::ResetTween(kPageFadeTweenId, 0.0f);
        md3::ResetTween(kPageOffsetTweenId, kPageSlidePx);
        menu::MenuSelectionReset(g_ui.selection);
        menu::MenuListReset();
        menu::MenuPaneLeave();
    }
    const bool pane_focus_start = menu::MenuPaneFocused();
    const bool pane_left = g_ui.pane_focused_prev && !pane_focus_start;
    const float page_fade =
        md3::Tween(kPageFadeTweenId, 1.0f, md3::kDurationMediumMs, md3::kCurveEmphasizedDecelerate);
    const float page_offset =
        md3::Tween(kPageOffsetTweenId, 0.0f, md3::kDurationMediumMs, md3::kCurveEmphasizedDecelerate);

    const bool page_known = g_ui.page_window != nullptr && g_ui.page_window_frame >= ImGui::GetFrameCount() - 1;
    const bool wheel = ImGui::GetIO().MouseWheel != 0.0f;
    if (page_changed) {
        g_ui.page_scroll_target = 0.0f;
        g_ui.page_scroll_animating = false;
        md3::ResetTween(kPageScrollTweenId, 0.0f);
        if (page_known) ImGui::SetScrollY(g_ui.page_window, 0.0f);
    } else if (page_known) {
        // The wheel keeps its own target. A nav move uses the row rule after the
        // page is drawn, so its keep-visible target is dropped here.
        const float pending = g_ui.page_window->ScrollTarget.y;
        if (pending < FLT_MAX && wheel) {
            const float ratio = g_ui.page_window->ScrollTargetCenterRatio.y;
            float wanted = pending - ratio * g_ui.page_window->SizeFull.y;
            wanted = g_ui.page_scroll_target + (wanted - g_ui.page_window->Scroll.y);
            md3::ResetTween(kPageScrollTweenId, g_ui.page_window->Scroll.y);
            g_ui.page_scroll_target = wanted;
        }
        g_ui.page_window->ScrollTarget.y = FLT_MAX;
    }
    if (page_known) {
        const float scroll =
            md3::Tween(kPageScrollTweenId, g_ui.page_scroll_target, md3::kDurationShortLongMs, md3::kCurveStandard);
        const bool running = scroll != g_ui.page_scroll_target;
        if (running || g_ui.page_scroll_animating) ImGui::SetScrollY(g_ui.page_window, scroll);
        g_ui.page_scroll_animating = running;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, page_fade);
    menu::MenuListFocus list_focus{};
    {
        const char* title = kRailLabels[g_ui.page];
        const ImVec2 title_size = md3::TextSize(title, theme.headline_medium);
        md3::DrawTextAt(title,
                        ImVec2(body_origin.x + columns.list_x * s,
                               body_origin.y + (kListTitleTopPx + page_offset) * s),
                        theme.headline_medium, md3::ToImU32(theme.scheme.on_surface));
        const float child_x = body_origin.x + columns.list_x * s;
        const float child_y = body_origin.y + kListTitleTopPx * s + title_size.y + kListTitleGapPx * s;
        const float child_w = (columns.list_w + kListScrollbarGapPx) * s;
        const float child_h = std::max(1.0f, body_origin.y + body_height - child_y);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::SetCursorScreenPos(ImVec2(child_x, child_y));
        ImGui::BeginChild("##page", ImVec2(child_w, child_h),
                          ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_None);
        ImGui::SetCursorPos(ImVec2(0.0f, page_offset * s));
    }
    ImGuiWindow* page_window = ImGui::GetCurrentWindow();
    g_ui.page_window = page_window;
    g_ui.page_window_frame = ImGui::GetFrameCount();
    if (menu::MenuPaneFocused() && !md3::AnyPopupOpen() && !md3::TextEditing() &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) && page_window != nullptr &&
        page_window->Rect().Contains(ImGui::GetIO().MousePos))
        menu::MenuPaneLeave();
    if (!page_known) {
        md3::ResetTween(kPageScrollTweenId, ImGui::GetScrollY());
        g_ui.page_scroll_target = ImGui::GetScrollY();
    }
    if (ImGui::GetCurrentContext()->ActiveId == ImGui::GetWindowScrollbarID(page_window, ImGuiAxis_Y)) {
        md3::ResetTween(kPageScrollTweenId, ImGui::GetScrollY());
        g_ui.page_scroll_target = ImGui::GetScrollY();
        g_ui.page_scroll_animating = false;
    }
    md3::BeginNavAnchorCapture();
    const bool focus_selected =
        (g_ui.focus_page != g_ui.page || pane_left) && !md3::AnyPopupOpen();
    const bool debug_page = DrawListPage(g_ui.page, menu_open, frame, columns.list_w * s, focus_selected,
                                         g_ui.last_device != InputDevice::Mouse, &list_focus);
    g_ui.page_anchor = md3::EndNavAnchorCapture();
    if (g_ui.focus_page != g_ui.page && !md3::AnyPopupOpen()) {
        FocusNavAnchor(g_ui.page_anchor);
        g_ui.focus_page = g_ui.page;
    }

    // Decision 5: a nav move scrolls the page by the whole focused row box.
    // Decision 6: the clamp uses this frame's content maximum.
    const float max_scroll = PageScrollMax(page_window);
    ImGuiContext* context = ImGui::GetCurrentContext();
    const ImGuiID nav_moved = context != nullptr ? context->NavJustMovedToId : 0;
    float row_top = 0.0f;
    float row_bottom = 0.0f;
    bool first_row = false;
    bool last_row = false;
    bool have_row = false;
    if (list_focus.id != 0 && nav_moved != 0 && nav_moved == list_focus.id) {
        row_top = list_focus.box.Min.y - page_window->DC.CursorStartPos.y;
        row_bottom = list_focus.box.Max.y - page_window->DC.CursorStartPos.y;
        first_row = list_focus.first;
        last_row = list_focus.last;
        have_row = true;
    }
    if (!have_row && nav_moved != 0 && context != nullptr) {
        // A nav item that no md3 row tracks (a Selectable, a header) still scrolls
        // the page by its own rect, so the focus never leaves the visible area.
        md3::ContentRect nav_row{};
        if (NavItemContentRect(*context, page_window, nav_moved, &nav_row)) {
            row_top = nav_row.top;
            row_bottom = nav_row.bottom;
            have_row = true;
        }
    }
    if (have_row) {
        const float scroll = ImGui::GetScrollY();
        md3::ResetTween(kPageScrollTweenId, scroll);
        g_ui.page_scroll_target = md3::PageScrollTarget(
            {row_top, row_bottom, page_window->InnerRect.GetHeight(), scroll, max_scroll, first_row, last_row});
        g_ui.page_scroll_animating = true;
    } else {
        g_ui.page_scroll_target = ImClamp(g_ui.page_scroll_target, 0.0f, max_scroll);
    }
    ImGui::EndChild();
    if (g_ui.selected_row < 0 && menu::MenuPaneFocused()) menu::MenuPaneLeave();
    const bool pane_focus_before_pane = menu::MenuPaneFocused();
    const ImVec2 after_child = ImGui::GetCursorScreenPos();
    if (g_ui.selected_row >= 0 && g_ui.selected_row < g_menu_count) {
        const int selected = g_ui.selected_row;
        menu::MenuPaneContent content{};
        BuildPaneContent(g_menu_rows[selected], g_menu_controls[selected], content);
        const float pane_top = body_origin.y + kPaneTopPx * s;
        const ImRect pane_box(
            ImVec2(body_origin.x + columns.pane_x * s, pane_top),
            ImVec2(body_origin.x + (columns.pane_x + columns.pane_w) * s,
                   body_origin.y + body_height));
        const menu::MenuAction pane_action = menu::MenuPaneDraw(content, pane_box);
        if (menu_open && pane_action != menu::MenuAction::kNone) RunRowAction(g_menu_rows[selected], pane_action);
        const ImGuiWindowFlags pane_flags = ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus;
        if (context != nullptr && g_ui.page_window != nullptr && context->NavWindow != nullptr &&
            context->NavWindow != g_ui.page_window &&
            context->NavWindow->ParentWindow == ImGui::GetCurrentWindow() &&
            (context->NavWindow->Flags & pane_flags) == pane_flags && !md3::AnyPopupOpen() &&
            !md3::TextEditing() && !menu::MenuPaneFocused())
            ImGui::FocusWindow(g_ui.page_window);
    }
    g_ui.pane_focused_prev = pane_focus_before_pane;
    if (g_ui.page == kPageGame)
        EngineMenuGameDrawDialogs();
    else if (g_ui.page == kPageControllers)
        EngineMenuControllersDrawDialogs();
    else if (g_ui.page == kPageOnScreenControls)
        EngineMenuOnScreenControlsDrawDialogs();
    ImGui::PopStyleVar(2);
    ImGui::SetCursorScreenPos(ImVec2(body_origin.x, after_child.y));
    DrawBottomBar();
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    return debug_page;
}

bool HandlePageKeys() {
    if (md3::AnyPopupOpen()) return false;
    ImGuiIO& io = ImGui::GetIO();
    const int previous_page = g_ui.page;
    int target_page = previous_page;
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
        if (io.KeyShift)
            target_page = (target_page + kPageCount - 1) % kPageCount;
        else
            target_page = (target_page + 1) % kPageCount;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false))
        target_page = (target_page + 1) % kPageCount;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false))
        target_page = (target_page + kPageCount - 1) % kPageCount;
    if (target_page == previous_page) return false;
    if (md3::TextEditing())
        g_ui.pending_page = target_page;
    else
        g_ui.page = target_page;
    return g_ui.page != previous_page;
}

void ResetUiState(int kind) {
    EngineMenuResetState state{};
    state.open = g_state.load(std::memory_order_acquire) != MENU_CLOSED;
    state.page = g_ui.page;
    state.selection = g_ui.selection;
    state.selected_row = g_ui.selected_row;
    state.focus_page = g_ui.focus_page;
    state.scroll_target = g_ui.page_scroll_target;
    state.scroll_animating = g_ui.page_scroll_animating ? 1 : 0;
    state.reduce_motion = g_ui.reduce_motion ? 1 : 0;
    engine_menu_reset_state(kind, &state);
    if (!state.open) g_state.store(MENU_CLOSED, std::memory_order_release);
    md3::CancelTextEditing();
    md3::CancelDialogs(kKeyboardDialogId);
    EngineMenuGameResetDialogs();
    EngineMenuControllersResetDialogs();
    EngineMenuOnScreenControlsResetDialogs();
    EngineMenuDebugReset();
    g_ui.panel_alpha = 0.0f;
    g_ui.panel_offset = 0.0f;
    g_ui.page = state.page;
    g_ui.pending_page = -1;
    g_ui.anim_page = state.page;
    g_ui.reduce_motion = state.reduce_motion != 0;
    g_ui.was_visible = false;
    g_ui.focus_panel = false;
    g_ui.hint_fading = false;
    g_ui.hint_device = InputDevice::Keyboard;
    g_ui.hint_old_device = InputDevice::Keyboard;
    g_ui.last_device = InputDevice::Keyboard;
    g_ui.page_anchor = md3::NavAnchor{};
    g_ui.focus_page = state.focus_page;
    g_ui.page_window = nullptr;
    g_ui.page_window_frame = 0;
    g_ui.page_scroll_target = state.scroll_target;
    g_ui.page_scroll_animating = state.scroll_animating != 0;
    g_ui.rail_page = -1;
    g_ui.selected_row = state.selected_row;
    g_ui.pane_focused_prev = false;
    g_ui.selection = state.selection;
    menu::MenuListReset();
    menu::MenuPaneLeave();
    g_custom_key = nullptr;
    EngineMenuAboutReset();
}

void ResetMenu(int kind) {
    g_panel_alpha = 0.0f;
    g_debug_page_shown = false;
    ResetUiState(kind);
}

} // namespace

extern "C" void engine_menu_toggle(void) {
    const int state = g_state.load(std::memory_order_acquire);
    g_state.store(state == MENU_OPEN ? MENU_CLOSING : MENU_OPEN, std::memory_order_release);
}

extern "C" void engine_menu_close(void) { StateMove(MENU_OPEN, MENU_CLOSING); }

extern "C" int engine_menu_active(void) { return g_state.load(std::memory_order_acquire) != MENU_CLOSED; }

extern "C" float engine_menu_panel_alpha(void) { return g_panel_alpha; }

uint32_t engine_menu_scheme_seed(void) { return kSeed; }

bool engine_menu_reduce_motion(void) { return g_ui.reduce_motion; }

bool engine_menu_debug_shown(void) { return g_debug_page_shown; }

extern "C" void engine_menu_reset(void) { ResetMenu(ENGINE_MENU_RESET_HARD); }

extern "C" void engine_menu_reset_rebuild(void) { ResetMenu(ENGINE_MENU_RESET_REBUILD); }

extern "C" void engine_menu_gamepad_button(int sdl_button, int down) {
    EngineMenuPadEvent events[2];
    if (!engine_menu_active() || !engine_menu_pad_events(ENGINE_MENU_PAD_BUTTON, sdl_button, down, events)) return;
    for (int i = 0; i < 2 && events[i].key >= 0; ++i) {
        ImguiEvent e = {.type = IMGUI_EV_GAMEPAD, .down = events[i].down, .key = events[i].key};
        imgui_input_push(&e);
    }
}

extern "C" void engine_menu_gamepad_axis(int sdl_axis, int value) {
    EngineMenuPadEvent events[2];
    if (!engine_menu_active() || !engine_menu_pad_events(ENGINE_MENU_PAD_AXIS, sdl_axis, value, events)) return;
    for (int i = 0; i < 2 && events[i].key >= 0; ++i) {
        ImguiEvent e = {.type = IMGUI_EV_GAMEPAD_AXIS, .down = events[i].down, .key = events[i].key, .value = events[i].value};
        imgui_input_push(&e);
    }
}

bool engine_menu_visible(void) { return g_state.load(std::memory_order_acquire) != MENU_CLOSED; }

bool engine_menu_draw(ImguiFrame* f) {
    int state = g_state.load(std::memory_order_acquire);
    if (state == MENU_CLOSED) return false;

    const float scale = md3::MenuScale(f->window_w, f->window_h, f->display_scale);
    const md3::Scheme scheme = md3::SchemeFromSeed(kSeed);
    ImGuiStyle saved = ImGui::GetStyle();
    md3::ApplyTheme(scheme, scale);
    md3::SetReduceMotion(g_ui.reduce_motion);
    g_ui.last_device = DeviceFromEvent(imgui_events_last_device());

    if (!g_ui.was_visible) { /* the first frame after closed: the panel starts down and transparent */
        g_ui.was_visible = true;
        g_ui.focus_panel = true;
        g_ui.focus_page = -1;
        g_ui.rail_page = -1;
        md3::ResetTween(kPanelAlphaTweenId, 0.0f);
        md3::ResetTween(kPanelOffsetTweenId, kPanelSlidePx);
    }

    // The gamepad's X and Y belong to the rows of the menu, not to ImGui's navigation.
    ImGui::SetKeyOwner(ImGuiKey_GamepadFaceLeft, kMenuKeyOwner);
    ImGui::SetKeyOwner(ImGuiKey_GamepadFaceUp, kMenuKeyOwner);

    const bool open = state == MENU_OPEN;
    if (open) {
        if (g_ui.pending_page >= 0) {
            g_ui.page = g_ui.pending_page;
            g_ui.pending_page = -1;
        }
        HandlePageKeys();
        const bool back_pressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                                  ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
        if (back_pressed) {
            const bool edit = md3::TextEditing() || menu::MenuListBusy();
            switch (menu::MenuBackTargetOf(md3::AnyPopupOpen(), edit, EngineMenuCaptureActive(),
                                           menu::MenuPaneFocused())) {
            case menu::MenuBackTarget::kMenu:
                if (StateMove(MENU_OPEN, MENU_CLOSING)) state = MENU_CLOSING;
                break;
            case menu::MenuBackTarget::kCapture:
                EngineMenuCaptureCancel();
                break;
            case menu::MenuBackTarget::kPane:
                menu::MenuPaneLeave();
                break;
            case menu::MenuBackTarget::kPopup:
            case menu::MenuBackTarget::kEdit:
                break;
            }
        }
    } else {
        // A closing panel runs nothing: drop its dialogs, page requests and capture now,
        // even when the fade ends and DrawPanel no longer runs.
        md3::CancelTextEditing();
        menu::MenuListReset();
        menu::MenuPaneLeave();
        md3::CancelDialogs(kKeyboardDialogId);
        EngineMenuGameResetDialogs();
        EngineMenuControllersResetDialogs();
        EngineMenuOnScreenControlsResetDialogs();
        EngineMenuCaptureCancel();
        g_ui.pending_page = -1;
    }

    const bool closing = state != MENU_OPEN;
    const int duration = closing ? md3::kDurationShortLongMs : md3::kDurationMediumMs;
    const md3::MotionCurve& curve = closing ? md3::kCurveEmphasizedAccelerate : md3::kCurveEmphasizedDecelerate;
    g_ui.panel_alpha = md3::Tween(kPanelAlphaTweenId, closing ? 0.0f : 1.0f, duration, curve);
    g_ui.panel_offset = md3::Tween(kPanelOffsetTweenId, closing ? kPanelSlidePx : 0.0f, duration, curve);

    const bool show_panel = g_ui.panel_alpha > 0.0f;
    bool debug_page = false;
    if (show_panel) debug_page = DrawPanel(state == MENU_OPEN, f);
    g_debug_page_shown = debug_page;
    g_panel_alpha = g_ui.panel_alpha;
    if (closing && g_ui.panel_alpha <= 0.0f && StateMove(MENU_CLOSING, MENU_CLOSED)) g_ui.was_visible = false;

    ImGui::GetStyle() = saved;
    return show_panel;
}

// The row list helpers of the page files: the row and the settings row
// are appended to the list, up to kMenuRowMax.

void EngineMenuAddRow(const menu::MenuRow& row, const menu::MenuControl& control) {
    if (g_menu_count < 0 || g_menu_count >= kMenuRowMax) return;
    g_menu_rows[g_menu_count] = row;
    g_menu_controls[g_menu_count] = control;
    ++g_menu_count;
}

void EngineMenuAddSettingRow(const ImguiSettingRow& setting, const char* group) {
    if (g_menu_count < 0 || g_menu_count >= kMenuRowMax) return;
    const int slot = g_menu_count;
    g_menu_settings[slot] = setting;
    BuildSettingMenuItem(slot, g_menu_settings[slot], false, group);
    ++g_menu_count;
}

void EngineMenuAddModelRows(const char* page_name, const char* group) {
    if (page_name == nullptr || g_menu_count < 0 || g_menu_count >= kMenuRowMax) return;
    const int added = BuildModelRowsListAt(page_name, false, group, g_menu_count);
    g_menu_count += added;
}

const char* EngineMenuPaneNoteText(const ImguiSettingRow* setting) {
    return PaneNoteText(menu::MenuPaneNoteOf(setting, false), false);
}

#endif // ENGINE_MENU_PURE_TEST
