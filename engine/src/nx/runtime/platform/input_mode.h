/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The input mode (settings.txt: input_mode): the Auto resolution and the input classes that a mode takes (input_mode.c).
   The gates of the game and of the UI ask input_mode_accept; none copies its rule. */
#ifndef SNX_INPUT_MODE_H
#define SNX_INPUT_MODE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Carry a short digital press across polls until one HID sample reads it.
   Defaults on for macOS and off on other platforms; "1" enables and "0" or invalid disables everywhere. */
static inline int input_mac_taps_enabled_for(const char* value, int default_on) {
    if (!value) return default_on ? 1 : 0;
    return value[0] == '1' && !value[1];
}

static inline int input_mac_taps_enabled(const char* value) {
#ifdef __APPLE__
    return input_mac_taps_enabled_for(value, 1);
#else
    return input_mac_taps_enabled_for(value, 0);
#endif
}

/* the input_mode setting (0..2): Auto resolves to one of the resolved modes. On Apple, Auto resolves to BOTH */
enum {
    INPUT_MODE_AUTO = 0,
    INPUT_MODE_KEYBOARD_MOUSE = 1,
    INPUT_MODE_CONTROLLER = 2,
    INPUT_MODE_BOTH = 3,
};
/* the classes of input that a gate asks about: the fingers and the engine's hotkeys work in every mode */
enum { INPUT_CLASS_KEY, INPUT_CLASS_MOUSE, INPUT_CLASS_GAMEPAD, INPUT_CLASS_FINGER, INPUT_CLASS_HOTKEY };

/* player 1's inputs to merge in video_poll: keyboard/mouse/script/vpad beside slot 0's physical gamepad */
typedef struct {
    uint64_t nonpad_buttons;
    uint64_t pad0_buttons;
    int32_t key_sticks[4];
    int32_t pad0_sticks[4];
    int32_t mouse_rx;
    int32_t mouse_ry;
    int mouse_used;
    int32_t vpad_sticks[4];
    int press_listening;
    int menu_active;
    int capture_pad;
} InputPlayer1MergeIn;

typedef struct {
    uint64_t buttons;
    int32_t lx;
    int32_t ly;
    int32_t rx;
    int32_t ry;
    int clamp_right;
} InputPlayer1MergeOut;

/* the setting's mode with explicit platform policy: auto_both = 1 resolves Auto to BOTH, 0 picks Controller with a pad
   and Keyboard and mouse without one. Explicit single-device modes stay as picked */
int input_mode_resolve_for_platform(int setting, int pad_connected, int auto_both);
/* the host's resolver: Apple passes auto_both = 1, other platforms 0 */
int input_mode_resolve(int setting, int pad_connected);
/* resolved mode after a gamepad connects or disconnects: Auto re-resolves for the new pad presence, while explicit
   modes and Apple Auto (BOTH) stay unchanged. Writes 1 to *release_out when the resolved mode changed */
int input_mode_pad_change_for_platform(int setting, int current_mode, int pad_connected, int auto_both,
                                       int* release_out);
/* host wrapper for input_mode_pad_change_for_platform */
int input_mode_pad_change(int setting, int current_mode, int pad_connected, int* release_out);
/* 1 when the mode takes the input class: keys and mouse in Keyboard and mouse, gamepad in Controller, all in BOTH, and
   fingers and hotkeys in every mode */
int input_mode_accept(int mode, int input_class);
/* 1 when the menu takes the input class: as input_mode_accept, but the engine menu and the software keyboard dialog
   take the keys and the mouse when no gamepad has a player slot, so Controller mode keeps a way back */
int input_mode_menu_accept(int mode, int input_class, int pad_connected);
/* 1 when the mode hides the pointer from the ImGui windows (Controller-only mode while a gamepad has a player slot) */
int input_mode_hides_imgui_mouse(int mode, int pad_connected);
/* 1 when SDL relative mouse mode should be active: Controller-only hides the pointer unless Alt is held or a menu is
   open with no gamepad. Modes accepting the mouse capture only for focused gameplay mouse look */
int input_mode_want_mouse_capture(int mode, int pad_connected, int mouse_look, int use_mouse, int headless,
                                  int menu_shown, int alt_held, int has_focus);
/* 1 when gamepad input should clear g_use_mouse and release mouse capture (Controller-only mode). Simultaneous BOTH
   mode keeps mouse capture active so held mouse buttons and mouse look work beside active gamepad input */
int input_mode_pad_releases_mouse(int mode);
/* merges player 1's nonpad and pad0 buttons and sticks, updating per-source menu-held suppression masks */
void input_mode_merge_player1(const InputPlayer1MergeIn* in, uint64_t* menu_held_nonpad, uint64_t* menu_held_pad0,
                              InputPlayer1MergeOut* out);
/* the mode of this moment, resolved by the frontend after gamepad_scan, on hot-plug/unplug, and on a change of the
   setting; the frontend writes it and the frontend and the renderer read it, atomically */
int input_mode_current(void);
/* 1 when a gamepad has a player slot: the frontend updates it on a pad's add or remove and on a resolve, atomically */
int input_mode_pad_connected(void);

#ifdef __cplusplus
}
#endif

#endif
