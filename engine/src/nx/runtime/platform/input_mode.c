/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The input mode's pure rules (input_mode.h): the Auto resolution and the input classes that a mode takes. No SDL, so
   the host test links this file alone. */
#include "nx/runtime/platform/input_mode.h"

int input_mode_resolve_for_platform(int setting, int pad_connected, int auto_both) {
    if (setting == INPUT_MODE_KEYBOARD_MOUSE || setting == INPUT_MODE_CONTROLLER) return setting;
    if (auto_both) return INPUT_MODE_BOTH;
    return pad_connected ? INPUT_MODE_CONTROLLER : INPUT_MODE_KEYBOARD_MOUSE;
}

int input_mode_resolve(int setting, int pad_connected) {
#ifdef __APPLE__
    return input_mode_resolve_for_platform(setting, pad_connected, 1);
#else
    return input_mode_resolve_for_platform(setting, pad_connected, 0);
#endif
}

int input_mode_pad_change_for_platform(int setting, int current_mode, int pad_connected, int auto_both,
                                       int* release_out) {
    int next = input_mode_resolve_for_platform(setting, pad_connected, auto_both);
    if (release_out) *release_out = next != current_mode;
    return next;
}

int input_mode_pad_change(int setting, int current_mode, int pad_connected, int* release_out) {
#ifdef __APPLE__
    return input_mode_pad_change_for_platform(setting, current_mode, pad_connected, 1, release_out);
#else
    return input_mode_pad_change_for_platform(setting, current_mode, pad_connected, 0, release_out);
#endif
}

int input_mode_accept(int mode, int input_class) {
    if (input_class == INPUT_CLASS_FINGER || input_class == INPUT_CLASS_HOTKEY) return 1;
    if (input_class == INPUT_CLASS_GAMEPAD) return mode == INPUT_MODE_CONTROLLER || mode == INPUT_MODE_BOTH;
    return mode == INPUT_MODE_KEYBOARD_MOUSE || mode == INPUT_MODE_BOTH; /* the keys and the mouse */
}

int input_mode_menu_accept(int mode, int input_class, int pad_connected) {
    if (input_class == INPUT_CLASS_KEY || input_class == INPUT_CLASS_MOUSE)
        return !pad_connected || input_mode_accept(mode, input_class); /* no pad: the menu keeps a way back */
    return input_mode_accept(mode, input_class);
}

int input_mode_hides_imgui_mouse(int mode, int pad_connected) {
    return !input_mode_accept(mode, INPUT_CLASS_MOUSE) && pad_connected != 0;
}

int input_mode_want_mouse_capture(int mode, int pad_connected, int mouse_look, int use_mouse, int headless,
                                  int menu_shown, int alt_held, int has_focus) {
    if (headless || alt_held) return 0;
    if (!input_mode_accept(mode, INPUT_CLASS_MOUSE)) return !(menu_shown && !pad_connected);
    return mouse_look && use_mouse && !menu_shown && has_focus;
}

int input_mode_pad_releases_mouse(int mode) {
    return input_mode_accept(mode, INPUT_CLASS_GAMEPAD) && !input_mode_accept(mode, INPUT_CLASS_MOUSE);
}

void input_mode_merge_player1(const InputPlayer1MergeIn* in, uint64_t* menu_held_nonpad, uint64_t* menu_held_pad0,
                              InputPlayer1MergeOut* out) {
    int32_t lx = in->key_sticks[0], ly = in->key_sticks[1];
    int32_t rx = in->key_sticks[2], ry = in->key_sticks[3];
    int mouse_used = in->mouse_used && (in->mouse_rx != 0 || in->mouse_ry != 0);
    uint64_t b;
    if (!lx && !ly) {
        lx = in->pad0_sticks[0];
        ly = in->pad0_sticks[1];
    }
    if (!rx && !ry) {
        rx = in->pad0_sticks[2];
        ry = in->pad0_sticks[3];
    }
    if (mouse_used) {
        rx = in->mouse_rx;
        ry = in->mouse_ry;
    }
    if (in->vpad_sticks[0] || in->vpad_sticks[1]) {
        lx = in->vpad_sticks[0];
        ly = in->vpad_sticks[1];
    }
    if (in->vpad_sticks[2] || in->vpad_sticks[3]) {
        rx = in->vpad_sticks[2];
        ry = in->vpad_sticks[3];
    }
    if (in->press_listening) *menu_held_pad0 |= in->pad0_buttons;
    if (in->menu_active) {
        *menu_held_nonpad = in->nonpad_buttons;
        *menu_held_pad0 = in->pad0_buttons;
        b = 0;
        lx = ly = rx = ry = 0;
    } else {
        *menu_held_nonpad &= in->nonpad_buttons;
        *menu_held_pad0 &= in->pad0_buttons;
        b = (in->nonpad_buttons & ~*menu_held_nonpad) | (in->pad0_buttons & ~*menu_held_pad0);
    }
    if (in->capture_pad) {
        b = 0;
        lx = ly = rx = ry = 0;
    }
    out->buttons = b;
    out->lx = lx;
    out->ly = ly;
    out->rx = rx;
    out->ry = ry;
    out->clamp_right = !mouse_used;
}
