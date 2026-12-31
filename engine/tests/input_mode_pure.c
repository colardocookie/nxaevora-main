/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The input mode's pure rules (runtime/platform/input_mode.c): Auto resolution on macOS and other hosts, class and menu
   gates, pointer capture rules, and player-1 merging. */
#include "nx/runtime/platform/input_mode.h"
#include <stdio.h>
#include <stdlib.h>

static void check(int ok, const char* what) {
    if (ok) return;
    fprintf(stderr, "input_mode: FAILED: %s\n", what);
    exit(1);
}

static void test_resolve(void) {
    /* Non-Apple Auto: Controller when a pad has a player slot, else Keyboard and mouse */
    check(input_mode_resolve_for_platform(INPUT_MODE_AUTO, 1, 0) == INPUT_MODE_CONTROLLER, "non-Apple Auto with a pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_AUTO, 0, 0) == INPUT_MODE_KEYBOARD_MOUSE,
          "non-Apple Auto without a pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_KEYBOARD_MOUSE, 1, 0) == INPUT_MODE_KEYBOARD_MOUSE,
          "non-Apple explicit keyboard with a pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_CONTROLLER, 0, 0) == INPUT_MODE_CONTROLLER,
          "non-Apple explicit controller without a pad");

    /* Apple Auto: simultaneous mode with or without a pad at startup, explicit single-device modes preserved */
    check(input_mode_resolve_for_platform(INPUT_MODE_AUTO, 0, 1) == INPUT_MODE_BOTH, "Apple Auto without a pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_AUTO, 1, 1) == INPUT_MODE_BOTH, "Apple Auto with an idle pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_KEYBOARD_MOUSE, 0, 1) == INPUT_MODE_KEYBOARD_MOUSE,
          "Apple explicit keyboard without a pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_KEYBOARD_MOUSE, 1, 1) == INPUT_MODE_KEYBOARD_MOUSE,
          "Apple explicit keyboard with a pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_CONTROLLER, 0, 1) == INPUT_MODE_CONTROLLER,
          "Apple explicit controller without a pad");
    check(input_mode_resolve_for_platform(INPUT_MODE_CONTROLLER, 1, 1) == INPUT_MODE_CONTROLLER,
          "Apple explicit controller with a pad");

    /* Host default matches preprocessor platform */
#ifdef __APPLE__
    check(input_mode_resolve(INPUT_MODE_AUTO, 0) == INPUT_MODE_BOTH, "host Apple Auto without a pad");
    check(input_mode_resolve(INPUT_MODE_AUTO, 1) == INPUT_MODE_BOTH, "host Apple Auto with a pad");
#else
    check(input_mode_resolve(INPUT_MODE_AUTO, 1) == INPUT_MODE_CONTROLLER, "host Auto with a pad");
    check(input_mode_resolve(INPUT_MODE_AUTO, 0) == INPUT_MODE_KEYBOARD_MOUSE, "host Auto without a pad");
#endif
    check(input_mode_resolve(INPUT_MODE_KEYBOARD_MOUSE, 1) == INPUT_MODE_KEYBOARD_MOUSE, "host explicit keyboard");
    check(input_mode_resolve(INPUT_MODE_CONTROLLER, 0) == INPUT_MODE_CONTROLLER, "host explicit controller");
}

static void test_accept_and_menu(void) {
    /* Keyboard and mouse mode: keys and mouse, not gamepad */
    check(input_mode_accept(INPUT_MODE_KEYBOARD_MOUSE, INPUT_CLASS_KEY), "keyboard takes a key");
    check(input_mode_accept(INPUT_MODE_KEYBOARD_MOUSE, INPUT_CLASS_MOUSE), "keyboard takes the mouse");
    check(!input_mode_accept(INPUT_MODE_KEYBOARD_MOUSE, INPUT_CLASS_GAMEPAD), "keyboard refuses a pad");

    /* Controller mode: gamepad, not keys or mouse */
    check(!input_mode_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_KEY), "controller refuses a key");
    check(!input_mode_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_MOUSE), "controller refuses the mouse");
    check(input_mode_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_GAMEPAD), "controller takes a pad");

    /* Both mode (Mac Auto): keys, mouse and gamepad simultaneously */
    check(input_mode_accept(INPUT_MODE_BOTH, INPUT_CLASS_KEY), "both takes a key");
    check(input_mode_accept(INPUT_MODE_BOTH, INPUT_CLASS_MOUSE), "both takes the mouse");
    check(input_mode_accept(INPUT_MODE_BOTH, INPUT_CLASS_GAMEPAD), "both takes a pad");

    /* Menu acceptance: Controller keeps keys/mouse only when no pad has a slot. Both accepts all regardless of pad */
    check(input_mode_menu_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_KEY, 0) == 1, "menu takes a key with no pad");
    check(input_mode_menu_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_KEY, 1) == 0, "menu refuses a key with a pad");
    check(input_mode_menu_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_MOUSE, 0) == 1, "menu takes the mouse with no pad");
    check(input_mode_menu_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_MOUSE, 1) == 0, "menu refuses the mouse with a pad");
    check(input_mode_menu_accept(INPUT_MODE_KEYBOARD_MOUSE, INPUT_CLASS_GAMEPAD, 0) == 0,
          "menu refuses a pad with no pad");
    check(input_mode_menu_accept(INPUT_MODE_KEYBOARD_MOUSE, INPUT_CLASS_GAMEPAD, 1) == 0,
          "menu refuses a pad with a pad");
    check(input_mode_menu_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_HOTKEY, 0) == 1, "menu takes a hotkey");
    check(input_mode_menu_accept(INPUT_MODE_BOTH, INPUT_CLASS_KEY, 0) == 1, "both menu takes a key with no pad");
    check(input_mode_menu_accept(INPUT_MODE_BOTH, INPUT_CLASS_KEY, 1) == 1, "both menu takes a key with a pad");
    check(input_mode_menu_accept(INPUT_MODE_BOTH, INPUT_CLASS_MOUSE, 0) == 1, "both menu takes mouse with no pad");
    check(input_mode_menu_accept(INPUT_MODE_BOTH, INPUT_CLASS_MOUSE, 1) == 1, "both menu takes mouse with a pad");
    check(input_mode_menu_accept(INPUT_MODE_BOTH, INPUT_CLASS_GAMEPAD, 0) == 1, "both menu takes a pad with no pad");
    check(input_mode_menu_accept(INPUT_MODE_BOTH, INPUT_CLASS_GAMEPAD, 1) == 1, "both menu takes a pad with a pad");

    /* Fingers and hotkeys work in every resolved mode */
    check(input_mode_accept(INPUT_MODE_KEYBOARD_MOUSE, INPUT_CLASS_FINGER), "keyboard takes a finger");
    check(input_mode_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_FINGER), "controller takes a finger");
    check(input_mode_accept(INPUT_MODE_BOTH, INPUT_CLASS_FINGER), "both takes a finger");
    check(input_mode_accept(INPUT_MODE_KEYBOARD_MOUSE, INPUT_CLASS_HOTKEY), "keyboard takes a hotkey");
    check(input_mode_accept(INPUT_MODE_CONTROLLER, INPUT_CLASS_HOTKEY), "controller takes a hotkey");
    check(input_mode_accept(INPUT_MODE_BOTH, INPUT_CLASS_HOTKEY), "both takes a hotkey");
}

static void test_mouse_capture(void) {
    /* ImGui mouse suppression: Controller-only with a connected pad hides it. Both never hides it */
    check(input_mode_hides_imgui_mouse(INPUT_MODE_CONTROLLER, 1) == 1, "controller hides ImGui mouse with pad");
    check(input_mode_hides_imgui_mouse(INPUT_MODE_CONTROLLER, 0) == 0, "controller shows ImGui mouse without pad");
    check(input_mode_hides_imgui_mouse(INPUT_MODE_KEYBOARD_MOUSE, 1) == 0, "keyboard shows ImGui mouse with pad");
    check(input_mode_hides_imgui_mouse(INPUT_MODE_BOTH, 1) == 0, "both shows ImGui mouse with pad");
    check(input_mode_hides_imgui_mouse(INPUT_MODE_BOTH, 0) == 0, "both shows ImGui mouse without pad");

    /* Relative mouse capture: Both must NOT use Controller-only pointer hiding in menus, unfocused, or pad-active */
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 1, 1, 1, 0, 1, 0, 1) == 0, "both frees mouse in menu");
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 1, 1, 1, 0, 0, 0, 0) == 0, "both frees mouse without focus");
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 1, 0, 1, 0, 0, 0, 1) == 0,
          "both frees mouse with mouse_look off");
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 1, 1, 0, 0, 0, 0, 1) == 0, "both frees mouse while using pad");
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 1, 1, 1, 0, 0, 1, 1) == 0, "both frees mouse while Alt held");
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 1, 1, 1, 1, 0, 0, 1) == 0, "both frees mouse when headless");
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 1, 1, 1, 0, 0, 0, 1) == 1,
          "both captures mouse during focused mouse-look gameplay");
    check(input_mode_want_mouse_capture(INPUT_MODE_BOTH, 0, 1, 1, 0, 0, 0, 1) == 1,
          "both captures mouse without a pad during gameplay");

    /* Explicit Keyboard and mouse matches mouse-accepting rules */
    check(input_mode_want_mouse_capture(INPUT_MODE_KEYBOARD_MOUSE, 1, 1, 1, 0, 0, 0, 1) == 1,
          "keyboard captures mouse during gameplay");
    check(input_mode_want_mouse_capture(INPUT_MODE_KEYBOARD_MOUSE, 1, 1, 1, 0, 1, 0, 1) == 0,
          "keyboard frees mouse in menu");

    /* Explicit Controller preserves Controller-only pointer hiding */
    check(input_mode_want_mouse_capture(INPUT_MODE_CONTROLLER, 1, 0, 0, 0, 0, 0, 1) == 1,
          "controller hides pointer in gameplay");
    check(input_mode_want_mouse_capture(INPUT_MODE_CONTROLLER, 1, 0, 0, 0, 1, 0, 1) == 1,
          "controller hides pointer in menu with pad");
    check(input_mode_want_mouse_capture(INPUT_MODE_CONTROLLER, 0, 0, 0, 0, 1, 0, 1) == 0,
          "controller shows pointer in menu without pad");
    check(input_mode_want_mouse_capture(INPUT_MODE_CONTROLLER, 1, 0, 0, 0, 0, 1, 1) == 0,
          "controller shows pointer while Alt held");

    /* Simultaneous Both mode must NOT let gamepad buttons or sticks release mouse capture or wipe held mouse buttons */
    check(input_mode_pad_releases_mouse(INPUT_MODE_BOTH) == 0, "both keeps mouse capture across active pad input");
    check(input_mode_pad_releases_mouse(INPUT_MODE_KEYBOARD_MOUSE) == 0, "keyboard refuses pad mouse release");
    check(input_mode_pad_releases_mouse(INPUT_MODE_CONTROLLER) == 1, "controller keeps pad mouse release");
}

static void test_merge_player1(void) {
    uint64_t held_km = 0, held_pad = 0;
    InputPlayer1MergeOut out;

    /* Keyboard + mouse axes and buttons against an idle connected pad */
    {
        InputPlayer1MergeIn in = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = 0,
            .key_sticks = {0, 32767, 0, 0},
            .pad0_sticks = {0, 0, 0, 0},
            .mouse_rx = 14000,
            .mouse_ry = -6000,
            .mouse_used = 1,
        };
        input_mode_merge_player1(&in, &held_km, &held_pad, &out);
        check(out.buttons == 1ull, "key button passes with idle pad");
        check(out.lx == 0 && out.ly == 32767, "keyboard left stick passes with idle pad");
        check(out.rx == 14000 && out.ry == -6000 && out.clamp_right == 0, "mouse right stick passes with idle pad");
    }

    /* Active pad against idle keyboard and idle mouse */
    {
        InputPlayer1MergeIn in = {
            .pad0_buttons = 1ull << 1,
            .pad0_sticks = {18000, -9000, -15000, 11000},
            .mouse_rx = 0,
            .mouse_ry = 0,
            .mouse_used = 0,
        };
        input_mode_merge_player1(&in, &held_km, &held_pad, &out);
        check(out.buttons == (1ull << 1), "pad button passes with idle keyboard");
        check(out.lx == 18000 && out.ly == -9000, "pad left stick passes with idle keyboard");
        check(out.rx == -15000 && out.ry == 11000 && out.clamp_right == 1, "pad right stick passes with idle mouse");
    }

    /* Mixed axes: keyboard left stick + pad right stick, then pad left stick + mouse right stick */
    {
        InputPlayer1MergeIn in = {
            .key_sticks = {32767, 0, 0, 0},
            .pad0_sticks = {-5000, 5000, 12000, -8000},
        };
        input_mode_merge_player1(&in, &held_km, &held_pad, &out);
        check(out.lx == 32767 && out.ly == 0, "keyboard left stick overrides pad left stick");
        check(out.rx == 12000 && out.ry == -8000 && out.clamp_right == 1, "pad right stick active beside keyboard");
    }
    {
        InputPlayer1MergeIn in = {
            .pad0_sticks = {20000, 10000, 9000, 9000},
            .mouse_rx = -17000,
            .mouse_ry = 4000,
            .mouse_used = 1,
        };
        input_mode_merge_player1(&in, &held_km, &held_pad, &out);
        check(out.lx == 20000 && out.ly == 10000, "pad left stick active beside mouse");
        check(out.rx == -17000 && out.ry == 4000 && out.clamp_right == 0, "active mouse overrides pad right stick");
    }

    /* Simultaneous overlapping button press and single-source release, plus hotplug detach */
    {
        InputPlayer1MergeIn both = {.nonpad_buttons = 1ull << 0, .pad0_buttons = (1ull << 0) | (1ull << 1)};
        input_mode_merge_player1(&both, &held_km, &held_pad, &out);
        check(out.buttons == ((1ull << 0) | (1ull << 1)), "simultaneous key and pad buttons OR cleanly");

        InputPlayer1MergeIn key_up = {.nonpad_buttons = 0, .pad0_buttons = 1ull << 0};
        input_mode_merge_player1(&key_up, &held_km, &held_pad, &out);
        check(out.buttons == (1ull << 0), "releasing key keeps same button held on pad");

        InputPlayer1MergeIn pad_detached = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = 0,
            .key_sticks = {0, 32767, 0, 0},
        };
        input_mode_merge_player1(&pad_detached, &held_km, &held_pad, &out);
        check(out.buttons == (1ull << 0) && out.ly == 32767, "unplugging pad leaves held keyboard state intact");

        /* Overlapping key + held mouse button (ZR = bit 9) across active pad button + hard left stick, then mouse-up */
        InputPlayer1MergeIn km_and_pad = {
            .nonpad_buttons = (1ull << 0) | (1ull << 9),
            .pad0_buttons = 1ull << 14,
            .pad0_sticks = {32767, 0, 0, 0},
            .mouse_rx = 8000,
            .mouse_ry = -3000,
            .mouse_used = 1,
        };
        input_mode_merge_player1(&km_and_pad, &held_km, &held_pad, &out);
        check(out.buttons == ((1ull << 0) | (1ull << 9) | (1ull << 14)),
              "held key and mouse button merge with active pad button");
        check(out.lx == 32767 && out.ly == 0 && out.rx == 8000 && out.ry == -3000 && out.clamp_right == 0,
              "active pad left stick merges with active mouse right stick");

        InputPlayer1MergeIn mouse_released = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = 1ull << 14,
            .pad0_sticks = {32767, 0, 0, 0},
        };
        input_mode_merge_player1(&mouse_released, &held_km, &held_pad, &out);
        check(out.buttons == ((1ull << 0) | (1ull << 14)) && out.lx == 32767,
              "mouse release clears only mouse button while key and pad stay held");
    }

    /* Menu dismissal tracks nonpad and pad0 suppression separately */
    {
        InputPlayer1MergeIn in_menu = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = (1ull << 0) | (1ull << 1),
            .key_sticks = {32767, 0, 0, 0},
            .menu_active = 1,
        };
        input_mode_merge_player1(&in_menu, &held_km, &held_pad, &out);
        check(out.buttons == 0 && out.lx == 0 && held_km == (1ull << 0) && held_pad == ((1ull << 0) | (1ull << 1)),
              "menu active zeroes output and records per-source held masks");

        InputPlayer1MergeIn closed_still_held = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = (1ull << 0) | (1ull << 1),
        };
        input_mode_merge_player1(&closed_still_held, &held_km, &held_pad, &out);
        check(out.buttons == 0, "buttons held across menu close stay suppressed");

        InputPlayer1MergeIn key_released = {
            .nonpad_buttons = 0,
            .pad0_buttons = (1ull << 0) | (1ull << 1),
        };
        input_mode_merge_player1(&key_released, &held_km, &held_pad, &out);
        check(out.buttons == 0 && held_km == 0 && held_pad == ((1ull << 0) | (1ull << 1)),
              "releasing key clears only nonpad mask while pad stays suppressed");

        InputPlayer1MergeIn key_fresh = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = (1ull << 0) | (1ull << 1),
        };
        input_mode_merge_player1(&key_fresh, &held_km, &held_pad, &out);
        check(out.buttons == (1ull << 0), "fresh key press passes while held pad stays suppressed");

        InputPlayer1MergeIn pad_b_released = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = 1ull << 0,
        };
        input_mode_merge_player1(&pad_b_released, &held_km, &held_pad, &out);
        check(held_pad == (1ull << 0), "releasing pad B clears only pad B mask");

        InputPlayer1MergeIn pad_b_fresh = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = (1ull << 0) | (1ull << 1),
        };
        input_mode_merge_player1(&pad_b_fresh, &held_km, &held_pad, &out);
        check(out.buttons == ((1ull << 0) | (1ull << 1)), "fresh pad B passes beside fresh key A");
    }

    /* Prepare screen holds pad buttons until released. Gamepad bind capture zeroes merged output */
    {
        held_km = 0;
        held_pad = 0;
        InputPlayer1MergeIn prep = {.pad0_buttons = 1ull << 2, .press_listening = 1};
        input_mode_merge_player1(&prep, &held_km, &held_pad, &out);
        check(out.buttons == 0 && held_pad == (1ull << 2), "prepare screen suppresses held pad buttons");

        InputPlayer1MergeIn after_prep = {.pad0_buttons = 1ull << 2};
        input_mode_merge_player1(&after_prep, &held_km, &held_pad, &out);
        check(out.buttons == 0, "pad button held past prepare screen stays suppressed until released");

        InputPlayer1MergeIn cap = {
            .nonpad_buttons = 1ull << 0,
            .pad0_buttons = 1ull << 1,
            .key_sticks = {32767, 0, 0, 0},
            .capture_pad = 1,
        };
        held_pad = 0;
        input_mode_merge_player1(&cap, &held_km, &held_pad, &out);
        check(out.buttons == 0 && out.lx == 0, "gamepad bind capture clears player 1 output");
    }
}

static void test_pad_hotplug(void) {
    int release = -1;

    /* T1: Non-Apple Auto, launch unplugged (KEYBOARD_MOUSE) then hot-plug DualSense -> CONTROLLER + release */
    int mode = input_mode_resolve_for_platform(INPUT_MODE_AUTO, 0, 0);
    check(mode == INPUT_MODE_KEYBOARD_MOUSE, "T1: start unplugged in keyboard and mouse");
    mode = input_mode_pad_change_for_platform(INPUT_MODE_AUTO, mode, 1, 0, &release);
    check(mode == INPUT_MODE_CONTROLLER && release == 1, "T1: hot-plug switches Auto to controller and releases");
    check(input_mode_accept(mode, INPUT_CLASS_GAMEPAD) == 1, "T1: hot-plugged gamepad accepted");
    check(input_mode_want_mouse_capture(mode, 1, 0, 0, 0, 0, 0, 1) == 1, "T1: controller hides pointer in gameplay");

    /* T2: Non-Apple Auto, second pad or duplicate GAMEPAD_ADDED event -> stays CONTROLLER, no release */
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_AUTO, mode, 1, 0, &release);
    check(mode == INPUT_MODE_CONTROLLER && release == 0, "T2: already connected keeps controller without release");

    /* T3: Non-Apple Auto, unplug last pad -> KEYBOARD_MOUSE + release, cursor reappears */
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_AUTO, mode, 0, 0, &release);
    check(mode == INPUT_MODE_KEYBOARD_MOUSE && release == 1, "T3: unplug switches Auto back to keyboard and mouse");
    check(input_mode_accept(mode, INPUT_CLASS_KEY) == 1 && input_mode_accept(mode, INPUT_CLASS_MOUSE) == 1,
          "T3: keyboard and mouse accepted after unplug");
    check(input_mode_want_mouse_capture(mode, 0, 1, 0, 0, 0, 0, 1) == 0, "T3: pointer reappears after unplug");

    /* T4: Apple Auto (BOTH) stays BOTH across hot-plug and unplug with zero release */
    mode = input_mode_resolve_for_platform(INPUT_MODE_AUTO, 0, 1);
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_AUTO, mode, 1, 1, &release);
    check(mode == INPUT_MODE_BOTH && release == 0, "T4: Apple Auto hot-plug stays BOTH without release");
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_AUTO, mode, 0, 1, &release);
    check(mode == INPUT_MODE_BOTH && release == 0, "T4: Apple Auto unplug stays BOTH without release");

    /* T5: Explicit Keyboard and mouse ignores hot-plug and unplug */
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_KEYBOARD_MOUSE, INPUT_MODE_KEYBOARD_MOUSE, 1, 0, &release);
    check(mode == INPUT_MODE_KEYBOARD_MOUSE && release == 0, "T5: explicit keyboard ignores hot-plug");
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_KEYBOARD_MOUSE, INPUT_MODE_KEYBOARD_MOUSE, 0, 0, &release);
    check(mode == INPUT_MODE_KEYBOARD_MOUSE && release == 0, "T5: explicit keyboard ignores unplug");

    /* T6: Explicit Controller stays Controller across unplug and replug, preserving menu fallback */
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_CONTROLLER, INPUT_MODE_CONTROLLER, 0, 0, &release);
    check(mode == INPUT_MODE_CONTROLLER && release == 0, "T6: explicit controller ignores unplug");
    check(input_mode_menu_accept(mode, INPUT_CLASS_KEY, 0) == 1, "T6: explicit controller menu fallback intact");
    release = -1;
    mode = input_mode_pad_change_for_platform(INPUT_MODE_CONTROLLER, INPUT_MODE_CONTROLLER, 1, 0, &release);
    check(mode == INPUT_MODE_CONTROLLER && release == 0, "T6: explicit controller ignores replug");

    /* T7: Host wrapper matches platform policy and handles NULL release_out */
    release = -1;
#ifdef __APPLE__
    mode = input_mode_pad_change(INPUT_MODE_AUTO, INPUT_MODE_BOTH, 1, &release);
    check(mode == INPUT_MODE_BOTH && release == 0, "T7: host Apple Auto hot-plug stays BOTH");
    check(input_mode_pad_change(INPUT_MODE_AUTO, INPUT_MODE_BOTH, 0, NULL) == INPUT_MODE_BOTH,
          "T7: host Apple NULL release_out safe");
#else
    mode = input_mode_pad_change(INPUT_MODE_AUTO, INPUT_MODE_KEYBOARD_MOUSE, 1, &release);
    check(mode == INPUT_MODE_CONTROLLER && release == 1, "T7: host non-Apple Auto hot-plug switches to controller");
    release = -1;
    mode = input_mode_pad_change(INPUT_MODE_AUTO, mode, 0, &release);
    check(mode == INPUT_MODE_KEYBOARD_MOUSE && release == 1, "T7: host non-Apple Auto unplug switches to keyboard");
    check(input_mode_pad_change(INPUT_MODE_AUTO, INPUT_MODE_KEYBOARD_MOUSE, 1, NULL) == INPUT_MODE_CONTROLLER,
          "T7: host non-Apple NULL release_out safe");
#endif
}

int main(void) {
    check(input_mac_taps_enabled_for(NULL, 1), "macOS default short taps on when unset");
    check(input_mac_taps_enabled_for("1", 1), "macOS default short taps enabled");
    check(!input_mac_taps_enabled_for("0", 1), "macOS default short taps disabled");
    check(!input_mac_taps_enabled_for("", 1) && !input_mac_taps_enabled_for("01", 1),
          "macOS default short taps invalid override");
    check(!input_mac_taps_enabled_for(NULL, 0), "non-Apple default short taps off when unset");
    check(input_mac_taps_enabled_for("1", 0), "non-Apple default short taps opt-in enabled");
    check(!input_mac_taps_enabled_for("0", 0), "non-Apple default short taps disabled");
    check(!input_mac_taps_enabled_for("", 0) && !input_mac_taps_enabled_for("01", 0),
          "non-Apple default short taps invalid override");
#ifdef __APPLE__
    check(input_mac_taps_enabled(NULL), "short taps default on on Apple");
#else
    check(!input_mac_taps_enabled(NULL), "short taps default off outside Apple");
#endif
    check(input_mac_taps_enabled("1"), "short taps explicit enable");
    check(!input_mac_taps_enabled("0"), "short taps explicit disable");
    check(!input_mac_taps_enabled("") && !input_mac_taps_enabled("01"), "short taps invalid override");
    test_resolve();
    test_accept_and_menu();
    test_mouse_capture();
    test_merge_player1();
    test_pad_hotplug();
    return 0;
}
