// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The On-screen controls page of the engine menu (engine_menu_controls.cpp): the pure rule of its "All" row, the
// rule of the shown switches' action and the page's rows, pane, actions and reset dialog. The page reads its rows
// from the settings model (imgui_settings.h), so the menu and the .ini cannot differ.

#pragma once

#include "nx/gpu/vk/imgui_settings.h"

// The on-screen controls of vpad.h's VPAD_CONTROLS, in its order. settings.txt's list controls follows the same order.
enum { ENGINE_MENU_CONTROL_COUNT = 17 };

// The "All" row's value: true when every one of the count shown values is on. A NULL list is not all on.
bool EngineMenuControlsAllShown(const bool shown[ENGINE_MENU_CONTROL_COUNT]);

// A change of the "All" row: each of the count shown values becomes value. A NULL list changes nothing.
void EngineMenuControlsSetAll(bool shown[ENGINE_MENU_CONTROL_COUNT], bool value);

// True for the keys of the 17 shown switches. The caller of RunRowAction checks the page; a NULL key is false.
bool EngineMenuOnScreenControlsTakesAction(const char* key);

#if defined(__cplusplus) && !defined(ENGINE_MENU_PURE_TEST)
#include "nx/gpu/vk/menu_list.h"
#include "nx/gpu/vk/menu_pane.h"

// The rows, pane, actions and reset dialog of the On-screen controls page.
void EngineMenuOnScreenControlsBuildRows(void);
void EngineMenuOnScreenControlsRunAction(const menu::MenuRow& row, menu::MenuAction action);
void EngineMenuOnScreenControlsPane(const menu::MenuRow& row, menu::MenuPaneContent& content);
void EngineMenuOnScreenControlsDrawDialogs(void);
// Clears the open request of the On-screen controls page dialog.
void EngineMenuOnScreenControlsResetDialogs(void);
#endif
