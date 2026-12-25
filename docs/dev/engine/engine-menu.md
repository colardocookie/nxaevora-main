<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Engine menu design

This document is the design of the engine menu, the in-game user interface of NXAevora Engine. It tells the scope, the frame, the rail, the row list, the supporting pane, the input, the pages, the theme, the components, the motion, the fades, the scrolling, the ImGui rules, the texts and the files. It is for contributors who build the menu or change its look.

The base of the menu is Dear ImGui 1.93.0 with its own Material Design 3 (MD3) widgets. The sizes of the menu are in units of the menu scale, which section 3 defines. At 1080p the menu scale is 1.5, so one unit is 1.5 pixels. The toasts and the overlays use the UI scale of section 5 instead.

## 1. Scope

The engine menu holds all the screens of the in-game UI:
- the settings of the game, the display, the graphics, the performance, the mouse and the keyboard,
- the controller map,
- the on-screen controls setup,
- the save states,
- the stats and the showcase on and off,
- the exit, on the Game page.

The engine menu is the only in-game menu. It has one shell for all these functions.

The toasts, the shader prepare screen, the on-screen controls drawing and the fatal screen are not parts of the menu. The engine ImGui frame draws them with the MD3 widgets. The fatal screen (the C2 error page) uses a second Dear ImGui context of its own, so it draws apart from the engine UI.

The performance overlay (the setting `stats`), the input display (the setting `showcase`) and the HUD are not parts of the menu. They are ImGui windows in the MD3 style of the menu, and `engine/src/nx/gpu/vk/debug_overlays.cpp` draws them. They take no input, and they fade out while the menu is open.

## 2. Open and close

The menu opens with these inputs, as the SDL backend in `engine/src/nx/runtime/platform/backend/sdl3.c` gives them:
- the **F2** key, in every input mode,
- the **Back** key of a keyboard (`SDLK_AC_BACK`, not Esc), in the Keyboard and mouse mode,
- the **Guide** button of a gamepad, in the Controller mode. On a console, this button is the Home button,
- the **Home** button of the on-screen controls.

The Home key of a keyboard does not open the menu, and the Back button of a gamepad does not open it either. The keys that open the menu also close it, and they work while a popup or a dialog is open.

Esc and the B button of a gamepad close one thing at a time. The first of these that is open closes, in this order: a popup, a text or number edit, a key or control capture, and the supporting pane (the focus then returns to the row list). When none of them is open, Esc and B close the menu. [Input](#input) describes the input of each device.

Closing the menu cancels its dialogs, an open edit and a key or control capture. While the panel closes, no row or pane button runs.

A swapchain rebuild keeps the menu open on its page and row. It cancels an open text edit, a dialog and a key or control capture, and the panel fades in again. While the rebuild runs, the open-menu key does nothing and writes no log line.

## 3. Frame

The menu is one full-screen panel with square corners. It has three parts:
- the rail at the left, with the title and the page items (section 4),
- the page, with its title, its list of rows and, beside the list, the supporting pane,
- a bottom bar with the input hints.

The panel slides down and fades in when it opens, and it slides and fades out when it closes (section 7).

### Menu scale

`md3::MenuScale` in `engine/src/nx/gpu/vk/md3/md3_scale.cpp` gives the scale of the menu. It takes the window width and height in pixels and the display scale. The scale is the larger of two values, clamped to 1.0 to 4.5 (`kMinThemeScale` and `kMaxThemeScale`):
- the smaller of 1.5 times the window height over 1080 (`kMenuHeightFactor`) and the window width over 960 (`kMenuMinCanvasWidth`),
- the smaller of the display scale, the window width over 960 and the window height over 540 (`kMenuMinCanvasHeight`).

A display scale that is not positive counts as 1.0. A window with no width or no height has the scale 1.0. At 1920 by 1080 the scale is 1.5, at 1280 by 720 it is 1.0, at 2560 by 1440 it is 2.0 and at 3840 by 2160 it is 3.0.

### Columns

`menu::ComputeMenuColumns` in `engine/src/nx/gpu/vk/menu_layout.cpp` gives the widths of the columns. The canvas is the window width over the scale, rounded to a whole unit. A canvas of at least 1152 units (`kWideMinCanvas`) is a wide window. The columns are:
- the rail, 232 units wide (`kRailWide`) in a wide window and 80 units wide (`kRailMedium`) in any other window,
- three gaps of 24 units (`kGap`): at the left of the list, between the list and the pane, and at the right edge,
- the list and the pane, which share the rest of the canvas.

When the rest is 976 units or less (`kAvailSplit`), the pane has at least 320 units in a wide window (`kPaneMinWide`) and at least 296 units in any other window (`kPaneMinMedium`). The list then has the rest less the pane minimum, limited to 604 units (`kListCompressMax`), and at least 240 units (`kListMin`). The pane takes what the list does not take. When the rest is more than 976 units, the list is 604 units plus half of the excess (`kListWideBase` and `kListWideGrowthDivisor`), at most 720 units (`kListMax`). The pane takes the rest, at most 480 units (`kPaneMax`).

As an example, a window of 1920 by 1080 at the scale 1.5 has a canvas of 1280 units. The rail is 232 units, the list 604 units and the pane 372 units.

### Narrow window

A window that is not wide has a rail of 80 units. Its items show only their icons, and an item shows its label as a tooltip while the pointer is on it. The section labels of the rail take a gap of 12 units (`kRailSectionCollapsedPx`) in place of their text. The pane has at least 296 units, as above.

### Parts of the page

The rail title, "Engine menu", stands at the top of the rail, in the title size of section 5. The page title is the name of the page, in the headline size, 24 units below the top of the body. The list starts 16 units below the page title. The pane starts 24 units below the top of the body and is drawn only while a row is selected. The list keeps a row selected on each page that has rows.

The bottom bar is 48 units high (`kBottomBarHeightPx`), with a padding of 24 units (`kPanelPaddingPx`) at each side. Its hint glyphs are 24 units high (`kHintGlyphHeightPx`), with a padding of 8 units (`kHintGlyphPaddingPx`) and a gap of 8 units (`kHintGlyphGapPx`). A gap of 24 units (`kHintGroupGapPx`) separates the groups of hints. The hints are listed in [Input](#input).

The bottom bar has a restart legend at its right end. It reads the restart mark and "applies after a restart", when there is room for it beside the hints. A restart mark (Material Symbols Rounded `refresh`, U+E5D5) stands after the label of a row whose setting applies after a restart.

The panel slides by 16 units (`kPanelSlidePx`) when it opens or closes, and a page change slides its content by 16 units (`kPageSlidePx`).

## 4. Rail pages

The navigation rail has these pages, in this order:
1. Game
2. Display
3. Visuals
4. Graphics
5. Performance
6. Mouse
7. Keyboard
8. Controllers
9. On-screen controls
10. Debug
11. About

Each rail item has an icon of 24 units and a label. A selected item has a fill in the secondary container color. The rail has section labels when it is wide. The label Picture starts at the Display page, the label Input starts at the Mouse page and the label System starts at the Debug page. The Game page has no section label.

The game software keyboard is its own centered dialog. It is not a rail page. Its parts and rules are in [Software keyboard dialog](#software-keyboard-dialog).

### Page change and focus

The navigation rail takes no focus. Its items cannot take the nav focus, so the arrow keys and the D-pad never move into the rail. A page changes in one of three ways:
- LB and RB on a gamepad, which go to the next and the previous page,
- Ctrl+Tab on a keyboard, and Ctrl+Shift+Tab for the previous page,
- a click on a rail item, which opens that page.

LB, RB and Ctrl+Tab wrap around, from the last page to the first and back. After each page change, the rail scrolls to keep the selected item fully visible (section 10).

When a page opens, its first row takes the nav focus. A page change while a field is being edited commits the field first, as the number field rules below say.

### Row list

All 11 pages of the rail draw their rows in one list. `menu::MenuListDraw` in `engine/src/nx/gpu/vk/menu_list.cpp` draws the list and gives one event for each input. The page writes the setting or runs the action. The row model is in `engine/src/nx/gpu/vk/menu_rows.h`. Section 14 lists the files.

A row has a kind, and the kind sets its control and its actions:
- **Switch**: a switch of 52 by 32 units. A toggles it, and a click toggles it.
- **Dropdown**: the value text, and a popup of the choices when A or a click opens it. The popup is at least 220 units wide and ends at the right edge of the row. It opens below the row, or above it when there is no room below. The choices and their texts are shown in the pane as well. The dropdown control is 44 units high (`kDropdownHeightPx`).
- **Slider**: a track of 200 units at most and 16 units high, with a handle of 4 by 32 units. The value text has its own part of the row, beside the track, and it is not drawn on the handle. The arrow keys and the D-pad step it.
- **Number** and **Text**: an edit field of 240 units. A, Enter or a click starts an edit, as [Display, Visuals, Graphics and Performance pages](#display-visuals-graphics-and-performance-pages) describes.
- **Action**: a row that runs its action with A or a click. It has an icon of 24 units at its right end. The Close engine menu and Exit game rows, the folds and the Edit layout row are actions.
- **Value**: a row with a value text and no action. The rows that show a fact have a value.
- **Key binding** and **Pad binding**: a chip of 32 units high with the key or control that sends the button. Their actions are in the pane (see [Supporting pane](#supporting-pane)).
- **Save state** (used, empty and Auto): a thumbnail box of 80 by 45 units, the name of the slot, and a second line of 20 units. A save state row is at least 61 units high. Its actions are in the pane.

A row is at least 52 units high (`kMenuRowMinHeight`), and it grows with its parts. It has a padding of 16 units (`kMenuRowPad`) at each side, a gap of 12 units (`kMenuPartGap`) between its parts and an inner gap of 4 units (`kMenuInnerGap`). The label is at the left and the control, the value or the icon is at the right. The label of a row starts at the same x as the label of every other row.

The rows of a page are in groups. A group has a label above it, and the group's rows share rounded ends. A group title is the `group` line of a setting, or the name that the page gives its rows. A group label is drawn with an inset of 16 units (`kGroupLabelInset`) and a gap of 8 units (`kGroupLabelGap`). Two groups are separated by a gap of 24 units (`kGroupGap`), and two rows of one group by a gap of 2 units (`kRowGap`). The ends of a group are rounded by 16 units (`kGroupCorner`), and the corners between its rows by 4 units (`kRowCorner`). A group has no background of its own.

#### Selection

One row is selected. The selection follows the nav focus, and a click on a row selects it. The selected row fills with the secondary container color, and the fill fades in over 100 ms. A selected row has no focus ring. A row that goes away is replaced by the nearest row above it that is still there. When no row above it is there, the selection goes to the first row of the page.

The selection stays on its row while the menu is closed, while a popup or a dialog is open, while a text or number edit runs, while a key or control capture waits, and while the pane has the focus. A nav move does not change it then.

#### Restart mark

A row whose setting applies after a restart shows the restart mark. The mark is 18 units (`kMenuMarkSize`) and stands 4 units after the end of the label text.

#### Folds

A fold is an action row with an expand icon: `expand_more` (Material Symbols Rounded, U+E5CF) when it is closed, and `expand_less` (U+E5CE) when it is open. A runs the action, and the action opens or closes the fold. The rows that the fold holds follow it. Two folds exist. The Developer settings fold on the Debug page holds five groups of rows, and the Third-party notices fold on the About page holds one row for each notice. Both folds start closed, and they close again when the engine menu's context is made again.

#### Save state rows

A save state row has a thumbnail box at its left, the name of the slot (Auto or Slot N) and a second line. The second line holds the date and the play time when the slot has a state, Empty when it has none, and Cannot be loaded when the slot has a reason that it cannot load. The thumbnail is the picture of the slot, or an empty box. The buttons and the dialogs of these rows are in [Save states](#save-states).

### Supporting pane

The supporting pane is at the right of the list. It shows the selected row. `menu::MenuPaneDraw` in `engine/src/nx/gpu/vk/menu_pane.cpp` draws it, and `engine/src/nx/gpu/vk/menu_pane.h` gives its content. The pane has a padding of 24 units and a corner of 16 units. Its parts come in this order, from the top:
- a logo of 96 units square with a corner of 24 units, above the title, where a page gives one,
- the title, which is the label of the row,
- the help text of the row. It is the short text of the setting (section 14), or the help text of its ini file when the setting has no short text,
- for a dropdown with choice texts, a divider and one line for each choice, with its label and its text. The active choice is marked. In a narrow pane the text goes below the label,
- the range, as "Range" and the two ends of the row (for example "0 to 100"),
- the default, as "Default" and its value,
- the facts of the row, each as a name and a value. The Game details row, the Frame, Hardware and Display rows, the key and pad rows and the Build row have facts,
- the frame graph of the recent frame times, with the target line, on the Frame row,
- a picture of 16 by 9 with a corner of 12 units, or an empty icon of 48 units, on the save state rows,
- a notice, which is a fact about the row that does not disable it, such as the Auto slot's note,
- the note, the last line: when a change applies (Applies at once., Applies after a restart. or Saved. Applies after a restart.), or why the row cannot change. A row that the command line sets says so. A text row that is too long for an edit says Edit it in the .ini file,
- the buttons (at most four), first the row's own buttons, then the page's buttons.

Gaps in the pane are 16 units between the parts, 8 units between the buttons, and 12 units between the title and the help text.

The buttons of a save state row and of a binding row are in the pane. Their actions are these:
- a used save state row: A Load, X Save and Y Delete,
- the Auto slot: A Load and Y Delete,
- an empty save state row: A Save,
- a key binding row: A Bind, X None and Y Default,
- a pad binding row: A Bind and X Clear.

A button that the state of the row does not allow is shown disabled. Bind shows Cancel while its row waits for a key or a control (see [Capture rules](#capture-rules)). The Delete button has the error outline. A page can add its own buttons after these. The Keyboard page adds Reset all to the defaults. The Controllers page adds Reset to the console's layout for All players, and Use the All map for one player.

The focus moves into the pane with the Right key or the D-pad, but only from a save state row or a binding row whose pane has a button that can be pressed. The arrow keys and the D-pad move the focus between the buttons. The Left key from the first button, Esc and B return the focus to the list. [Input](#input) lists the other inputs.

### Input

The input of the menu is the same in each page. Each device does this:

- **Keyboard**: the arrow keys move between the rows, and the pane's buttons when the pane has the focus. Enter does the A action of the focused row. Right enters the pane, Left leaves it, and Esc closes one thing (section 2). Ctrl+Tab goes to the next page and Ctrl+Shift+Tab to the previous page.
- **Mouse**: a click on a rail item opens its page. A click on a switch, a dropdown or an action runs it. A click on a save state row or a binding row selects it, and its buttons are in the pane. A click in the list leaves the pane. The wheel scrolls the page (section 10).
- **Gamepad**: the D-pad moves the focus, and it enters and leaves the pane as the keyboard does. A is the A action of the focused row or pane button. B closes one thing (section 2). X and Y run the second and the third action of a save state row or a binding row, without the pane. LB and RB change the page.

The bottom bar shows the hints of the input mode. The hints follow the input mode, not the last device. Controller mode shows the gamepad hints while a gamepad has a player slot, and the keyboard hints otherwise (section 4, [Input mode](#input-mode)). The hints change with a crossfade of 100 ms. The hints of each state are these:

| State | Hints |
|---|---|
| Normal, with a row | A, X and Y with the action of the row, Actions when the pane can be entered, Adjust for a slider or a number field, B Close and Page |
| Normal, without a row | A Select, B Close and Page |
| Pane | A Select and B Back |
| Popup | A Choose and B Cancel |
| Edit | A Done and B Cancel |
| Capture | B Cancel |

The labels of the actions are Change (switch), Choose (dropdown), Edit (number field and text field), Select (action), Load, Save, Delete, Bind, None (clear a key bind), Default, Clear and Cancel.

### Game page

The Game page has these groups, in this order:
- **Session**: the Input mode row, the Pause switch, the Close engine menu action, the Exit game action and the Game details value row. The Pause switch freezes the game behind the panel. The Close engine menu action closes the menu, and the game goes on. The Exit game action opens the Exit dialog. The Game details row shows the title, and its pane lists the title, the version, the title ID, the content, the play time and the build. The play time reads as `H:MM:SS`, with the hours without a limit.
- **Save states**: the Auto slot row and one row for each slot, up to the count of `state_slots`. Their rules are in [Save state rows](#save-state-rows).
- **Save state options**: the Slots row, which sets `state_slots` and has the help "The number of save state slots", and the Auto backup row, which sets `state_auto_backup`.

The Exit dialog asks "Exit the game?" and says that the game closes and unsaved progress is lost. Its focused button is Cancel, and its other button is Exit. The slot dialogs ask for Load, Delete or Overwrite. A Load dialog says that the game goes back to that point, and it adds a note about the Auto slot when the backup is on. A Delete dialog says that the action cannot be undone. An Overwrite dialog opens when a save targets a used slot. An empty slot is saved at once. Cancel is focused in each slot dialog.

### Save states

The Save states group of the Game page holds the Auto slot row and the slot rows. The first row is the Auto slot (slot 0), and the rows after it are slot 1 up to the value of `state_slots`. The rows show the slot's thumbnail, its name and its second line, as [Save state rows](#save-state-rows) describes. A click or a press on a row selects that slot, and the buttons act on the selected slot.

The buttons are in the pane. Save is shown for a slot other than Auto. The Auto slot has no Save button, because the runtime writes that slot before a load. Delete is enabled for a used slot. Load is enabled for a used slot with no reason that it cannot load, and only on a host that can load a save state (see the last part of this section). The Auto slot row has a notice, "Before a load, this slot keeps the current game." The pane note of a slot reads "F7 saves, F8 loads and F9 selects the next slot.", or the reason that the slot cannot load.

Save on an empty slot runs at once. Save on a used slot opens an Overwrite dialog. Load and Delete open a dialog with the focus on Cancel, so a stray press does nothing. The dialogs are titled "Load Auto?", "Load Slot N?", "Delete Auto?", "Delete Slot N?" or "Overwrite Slot N?". The Load body says that the game goes back to that point. When `state_auto_backup` is on and the slot is not the Auto slot, the body also says that the Auto slot first keeps the current game. The Delete body and the Overwrite body say that the action cannot be undone, and the Overwrite body says that the saved state in the slot is replaced. Confirm sends the request.

The runtime reads the slot files only when the Game page asks for them. The page calls `EngineMenuStateSlotsWant` on each frame that it draws. `state_poll` runs in the frontend's loop (`engine/src/nx/runtime/main.c`). It reads the files when a want has come since its last run and the list is stale, or when a refresh is asked (`state_slots_refresh`). The list is stale at the start, which means that it must be read again, and each save, load or delete makes the list stale again. The read builds a new block of the slots from the headers and thumbnails of the files. The block is built off `ui_lock`, and then it is published under `ui_lock` with `state_slots_publish`. The published pointer holds one reference, and `ui_lock` covers only that pointer, the generation and the counts. The last release frees a block and its thumbnails after the unlock, and no block is freed at shutdown. The page runs on the renderer's thread. Each frame it calls `EngineMenuStateSlotsAcquire` with the generation that it holds. That returns the published block with one more reference when the block has a newer generation, and NULL otherwise. For a new block the page first forgets every atlas cell (`imgui_state_thumbs_forget`), then marks the used cells with their thumbnails, and then releases the old block (`EngineMenuStateSlotsRelease`). The page's requests (`EngineMenuStateRequest`) and its refresh (`EngineMenuStateRefresh`) can come from the renderer's thread. The frontend's thread runs them at its next `state_poll`. The list is read again at the next draw of the page after a save, load or delete, and when the `state_slots` value changes.

A load closes the engine menu on the frontend's thread after the load passes its checks and before it runs, so the game shows when it goes back. F8 does the same with an open menu. A refused load leaves the menu open.

The thumbnails are one RGBA8 image of 1920 by 1080 pixels in `engine/src/nx/gpu/vk/imgui.c`. It has 6 columns and 6 rows of cells, and each cell is 320 by 180 pixels (`ENGINE_MENU_THUMB_COLUMNS`, `ENGINE_MENU_THUMB_ROWS`, `STATE_THUMB_W`, `STATE_THUMB_H`). A cell's index is its slot's index. A used slot with a thumbnail marks its cell dirty when the page takes a newer list. The frame copies the dirty cells into the image before the ImGui draw data samples it. A cell that the frame's staging buffer cannot hold waits for a later frame, and it keeps its pointer into the block that the page holds. The image is made at the first row. When it cannot be made, the rows draw an outline in place of each picture.

A host can load a save state only when `mem_restore_supported` is 1. That needs the alias pool, which the host must have and the `alias_pool` setting must allow. On Windows the Load button is disabled, the pane note says that loading save states isn't available on Windows yet, and F8 shows a message. The Save and Delete buttons work on Windows.

### Input mode

The Input mode row is the first row of the Game page. It sets the setting `input_mode`. The row has three values, which the choice texts of `settings.txt` name:
- Auto, the default, with the choice text "Controller when one is connected",
- Keyboard and mouse, with the choice text "The keyboard and the mouse",
- Controller, with the choice text "A connected controller".

A change of the value applies at once, so the row has no restart mark.

On macOS, Auto accepts keyboard, mouse and gamepad together, including gamepads connected during play. On other platforms, Auto picks a mode once, at the start of the run. It picks Controller when a gamepad has a player slot at that time, and Keyboard and mouse otherwise. A gamepad that connects or disconnects later does not change the mode. When the value changes, the mode is resolved again.

Each mode takes this input:
- Keyboard and mouse: the keys and the mouse work in the game and in the engine menu. The gamepad has no effect in either.
- Controller: the gamepad works in the game and in the engine menu. The keys and the mouse have no effect in either (the next paragraph names the exception), and the pointer is hidden. Holding Alt shows the pointer, for display only.

In Controller mode, the engine menu and the software keyboard dialog take the keys and the mouse while no gamepad has a player slot. This keeps a way back to Keyboard and mouse mode. The pointer shows in the menu during that time.

The engine hotkeys, such as F2, and the touch screen work in every mode, and Esc closes the engine menu in every mode. The bottom bar of the menu shows the hints of the mode: the gamepad hints in Controller mode while a gamepad has a player slot, and the keyboard hints otherwise. At a change of the mode, every key and button that is held is released.

The input mode sets the hint device of the bottom bar (section 4, [Input](#input)). The hints do not follow the last device that the player used.

### Display, Visuals, Graphics and Performance pages

These pages list the settings of their groups as rows. The rules below give the row kind of each setting. A page reads at most 64 rows of its table. The rows come from the settings model, which is generated from `engine/src/nx/runtime/settings.txt`, and the engine menu and the command line read the same model.

A settings row can have a group title, which is the `group` line of its setting in `settings.txt`. A page draws one group for each run of shown rows that have the same group title, and the group shows the title at its top. A row with no group title joins the group of the row before it. A hidden row (see the Upscaler rows below) starts and ends no group.

The disabled rules of a choice or a row are in `MenuChoiceDisabled` and `MenuRowDisabled` in `engine/src/nx/gpu/vk/menu_settings.cpp`, and they read the facts that `engine/src/nx/gpu/vk/engine_menu.cpp` fills at the start of each build of the page rows. A shown setting with no widget is left out of its page, and the engine menu writes one log line for each such key in a run: `engine menu: <key> has no widget for this row type`.

The Display page has the group **Window**, with the fullscreen setting, and the group **Language and motion**, which starts with the first row after the fullscreen setting. The Reduce motion switch ends the page. It has no group and is not saved in the ini file.

The Visuals page has the groups Colour grading, Shadows, Lighting, Ambient occlusion, Subsurface scattering and Volumetric fog. The Graphics page has the groups Image, Anti-aliasing and upscaling, and Presentation and video. The Performance page has the groups Frame rate, Memory, Pipelines and JIT.

The Graphics page has the row Anti-aliasing, for the setting `anti_aliasing`. Its values are Off (0), FXAA (1), SMAA (2) and TAA (3). FXAA and SMAA are present-time passes. TAA is the engine's temporal anti-aliasing, which is described in [temporal-anti-aliasing.md](temporal-anti-aliasing.md). TAA is exclusive with FXAA and SMAA, so the row runs one of them at most. The setting has the startup flag, so a change applies at the next start, and the row shows the restart mark. When the row is TAA, the engine sets the TAA switches that [temporal-anti-aliasing.md](../engine/temporal-anti-aliasing.md) lists. An active upscaler (see the Upscaler row below) sets most of them too, also when the row is Off, FXAA or SMAA, as the same document describes. The environment wins for each switch. The Display row of the Debug page and the performance overlay show "TAA" for value 3. If the environment sets `SNX_ARCEUS_TEMPORAL` to a value other than `taa`, the scene gets no anti-aliasing, because TAA runs no present pass.

The Graphics page has the row Upscaler, for the setting `upscaler`. Its values are Off (0), DLSS (1), FSR (2), XeSS (3) and Spatial (4). Off is the default. DLSS needs `snx_upscaler_dlss.dll` beside the program. Without that file, the DLSS item is greyed out and the row gives the reason, so it cannot be picked. FSR, XeSS and Spatial scale the scene up to the render resolution, and Spatial is the engine's own scaler. [ai-upscaling.md](ai-upscaling.md) describes the upscalers and the switches that the row sets. The setting has the startup flag, so a change applies at the next start, and the row shows the restart mark. The row shows only when the Anti-aliasing row is TAA. Hiding a row leaves its value as it is.

The Graphics page has the row DLSS Model Presets, for the setting `dlss_preset`. Its values are DLSS 4 - Preset K (0), the default, DLSS 4.5 - Preset M (1) and DLSS 4.5 - Preset L (2). The row shows only when the Anti-aliasing row is TAA and the Upscaler row is DLSS. Without `snx_upscaler_dlss.dll` beside the program, the row is greyed out and gives the same reason as the Upscaler row. The setting has the startup flag, so a change applies at the next start, and the row shows the restart mark.

The Graphics page has the row Upscaling quality, for the setting `upscaling_quality`. Its values are Native (0), Quality (1), Balanced (2), Performance (3) and Ultra Performance (4). Quality renders the scene at 2/3 of the render size, Balanced at 3/5 and Performance at 1/2, and the upscaler brings the picture back to the render size. Native gives no scale. Ultra Performance is greyed out in this build, so it cannot be picked, and a saved Ultra Performance value counts as Native. A run logs one `arceus-graphics:` line for it. A scale applies while the Upscaler row is DLSS, FSR, XeSS or Spatial. Then the engine also sets `SNX_ARCEUS_FIXED_RESOLUTION` to `1`. The fixed resolution is on by default, so Native does not turn it off. The switch rules are in [ai-upscaling.md](ai-upscaling.md). The row shows only when the Anti-aliasing row is TAA and the Upscaler row is not Off.

The scale also depends on the Render resolution row (`render_resolution`, with the choices 720p, 1080p, 1440p and 2160p). A scale is greyed out when the render size cannot take it. The scaled width and height must be whole numbers of pixels, and the larger texture of the spatial hand-over must have whole sizes too (`temporal_spatial_size` in `engine/src/nx/gpu/vk/temporal_spatial.h`). At 720p and 1440p only Performance can be picked. At 1080p and 2160p all three scales can be picked. This greying does not depend on the Upscaler row. A saved value that is greyed out counts as Native, and the saved setting stays. When the Upscaler row is not Off and `SNX_ARCEUS_SCENE_SCALE` is not set, a run logs one line that names the value and the render resolution.

Both rows apply at the next start. For each switch, a value that the environment sets wins over the row.

Each row takes its widget from the model alone. The first rule that matches picks the widget:

1. A row with presets is a dropdown.
2. An int from 0 to 1 whose words are Off and On is a switch, such as Shadows, Mouse invert Y and Volumetric fog. This rule comes before rule 3, so these words do not make a dropdown.
3. An int or a text row with words is a dropdown. A word list with `#` (a numeric entry) does not count as words, so `map_limit_mb` and `map_limit_files`, with the words `No limit|#`, get a number field.
4. An int from 0 to 1 without words is a switch.
5. An int with a step, whose range has at most 64 steps (`kSliderMaxSteps`), is a slider.
6. Any other int is a number field.
7. A text row without words is a text field. A text field starts, commits and cancels an edit as a number field does, but it takes any text and has no arrow-key steps. The field takes at most 1023 bytes, which is also the limit of the setting request, the saved value and the shown value. A text row whose buffer is 0 bytes or more than 1024 bytes (`kTextFieldMax`) has no field, and its pane says Edit it in the .ini file.
8. A float row with a finite range is a slider. A float row without a finite range is not drawn. No row of these two pages is a float row.

One row of the Visuals page is not a setting of the model. It is the Shadow quality dropdown at the top of the group Shadows, which sets three shadow settings together, as [shadow-settings.md](shadow-settings.md) describes.

The model gives `heap_max_mb`, a text setting, as an int row, so it gets a number field (`NUMBER_TEXT` in `imgui_settings.c`).

A row whose setting applies at the next start shows the restart mark after its label. A row whose saved value differs from the running game shows "Saved. Applies after a restart." in place of its help text. A row that the command line holds is disabled, and a change of its value is not taken.

The Performance page shows its rows in the groups of their settings, in the order of its table. The `fps_limit` row is a dropdown of these presets: "Game's pace", 30, 60, 120, 144, 240 and "Unlimited". Its Custom entry takes any value from 10 to 1000. When the value is not one of the presets, the row shows Custom, and the list has one more row, the number field "Custom FPS limit". The field also shows when the user picks Custom, even if the value is a preset. Picking a preset hides the field and sets the value.

A number field edits as follows:

- A click, Enter or A on a gamepad starts an edit. The field then holds the current value. The typed characters come from the text input. Digits go in at the end of the text. A minus sign goes in only as the first character, and only when the lower limit of the row is below 0. Any other character is refused. Backspace removes the last character. The text holds at most 15 characters.
- Enter, or a loss of focus, commits the edit. A whole number in the range of the row becomes the value. Any other text keeps the old value, and the outline and the text turn to the error color until the next edit starts.
- Esc or the B button of a gamepad cancels the edit. While an edit is open, these keys do not close the menu.
- A page change ends an open edit the same way as a loss of focus.
- A menu close cancels an open edit.
- With the nav focus on the field and no edit open, the arrow keys or the D-pad change the value by the step of the row, within the range, at once.

### Mouse, Keyboard and Controllers pages

The Mouse page is a list of rows for the groups Mouse look, Response and Native camera.

The Keyboard page has one group, Key bindings, with 24 key rows, one for each console button. A key row shows its keys in a chip. The pane of a key row has the buttons Bind, None and Default. The Bind button shows Cancel during the capture of its row. The Default button is enabled only for a custom bind. The page button "Reset all to the defaults" follows them in the pane. When the command line sets `keyboard_map`, the rows are disabled, and the pane note says so. The pane of a key row has the title "Console button: " with the name of the button, and it shows the Key and Default facts. Some keys cannot be bound, as the pane note says: F1 to F12, Pause and Alt.

Bind starts a wait for one key. The backend reads the key before ImGui does, so Esc cancels the wait and does not close the menu. A left click cancels the wait too, and the click does not press a button of the page. F1 to F12, Pause and Alt cannot be bound. A press of one of them is ignored and the wait goes on, except F2, which closes the menu and so ends the wait. A key without a name that `keyboard_map` can hold is refused, and the pane note says so. The rules that end a wait are in [Capture rules](#capture-rules). Bind is disabled while the menu is not open.

The Controllers page has three groups, from the top: Player, Settings and Button map.

The Player group has a dropdown with All players and Player 1 to Player 8. The item of a player shows the player's number and the name of its controller, or No controller when the player has none. A change of the item ends a capture that waits.

The Settings group shows the rows of the model page Controllers, in model order, for All players. For one player, it shows these rows instead:

- Swap A and B, with the values As All, Off and On, for `gamepad_pN_swap_ab`. The value -1 is As All.
- Rumble source, with the values As All and Own, for `gamepad_pN_rumble`. The value -10 is As All.
- Rumble, a slider from 0 to 100. It shows only when the source is Own.

For one player, the pane note of the dropdown says that the dead zone applies to all players.

The Button map group shows the map that the player uses. For All players, it is the map of every player, which `gamepad_map` sets. For one player, it is the player's own map when the player has one. Otherwise, the player uses the map of All players, and the pane note says so. A change of a player's map stores the map that the player uses, with the change, as the player's own map (`gamepad_pN_map`). When the player has an own map, the page button Use the All map is enabled. It opens the dialog Use the All map?, with the focus on Cancel. The button Use All in that dialog deletes the own map, and the player uses the map of All players again.

The group has one row for each of the 16 console buttons, named by the button. The chip of a row names the control that sends the button, or None when no control sends it. The chip names the four D-pad controls D-pad Up, D-pad Down, D-pad Left and D-pad Right, because the fonts of the menu have no glyph for the old arrow characters. The pane of a row has two buttons:

- Bind starts a capture of the row. While the row waits, the button reads Cancel, and the chip reads Press a button...
- Clear makes the control that sends the button send no button. It is disabled when the chip reads None.

A captured control sends the row's button. If another control sent that button, the two controls swap, so no button is lost (`snx_pad_map_assign`). For All players, the button Reset to the console's layout clears the every-player map. It is enabled only when the map is custom. When the command line sets `gamepad_map`, the All players rows and the reset are disabled, and the pane note says so.

The Keyboard and Controllers pages are drawn in `engine/src/nx/gpu/vk/engine_menu_input.cpp`, which also owns the capture state of both pages. The pure rule of one event is `input_capture_decide` in `engine/src/nx/runtime/platform/input_capture.c`, with the host test `input_capture`. The backend calls it for each event in `engine/src/nx/runtime/platform/backend/sdl3.c`. The capture state rules and the chip and Clear rules of the Controllers page are pure too, with the host test `engine_menu`.

### Capture rules

A Bind starts a capture of its row. A new Bind replaces a capture that waits. The press or click that started a capture is not an event of that capture, so it cannot fill it or cancel it. A capture takes the events of one device, the keyboard or a gamepad. The backend decides each event as follows.

A gamepad capture takes these presses from any connected gamepad:
- a press of a button that has a control. That control becomes the row's control.
- a rise of the left or right trigger (LT or RT) past its threshold. A trigger that is held when the capture starts counts only after it is released and pressed again.

A gamepad capture consumes a press of a button that has no control, a stick that is past its dead zone, and a trigger that stays past its threshold. A consumed event reaches neither the menu nor the game, and while the capture waits, the pad poll gives the menu and the game no pad input either. A gamepad capture lets these events pass: a release of a button, a trigger or a stick that returns to rest, the Guide button, and a keyboard key other than Esc. The Guide button keeps its function, so a press that closes the menu also ends the capture. While a gamepad capture waits, the help in the pane says "Press a gamepad button. Esc or a click cancels."

A keyboard capture takes the first key press that is not a repeat. A repeat is consumed, and the events of a gamepad pass to the menu. The reserved keys and F2 follow the rule of the Keyboard page above.

Esc on either device cancels a capture, and so does a left click. The click is consumed, so it does not press a button on the page. Neither the Esc nor the click is stored.

A capture also ends, without a bind, when:
- the Cancel button of its row is pressed,
- the page changes, or a frame passes in which the page is not drawn,
- a player is picked on the Controllers page,
- a popup or a dialog opens,
- the menu closes, by any path, or the ImGui windows are reset,
- the window loses the focus.

### On-screen controls page

The On-screen controls page has three groups. The first group, On-screen controls, holds seven rows for the settings `controls`, `touch`, `controls_scale`, `controls_opacity`, `controls_rel_center`, `controls_dpad_slide` and `controls_haptics`. Each row takes its label and help from `settings.txt`, and its widget from the model, as the settings pages do. None of these settings applies at the next start, so no row shows the restart mark.

The Layout group holds the action "Edit layout", the row `controls_snap` and the action "Reset layout". The row `controls_snap` says "A control that you drag lands on a grid." "Edit layout" closes the menu and starts the edit mode of the controls. Its help says "Closes the menu. Drag a control to move it, or tap it to resize it.". In the edit mode, a control that is dragged moves, and a control that is tapped can be resized from the bar on top. The row `controls_snap` makes a dragged control land on a grid. The edit mode ends with the Done button of that bar, with Escape, or with Back, F2 or the Guide button of a gamepad. None of these inputs opens the menu again.

The start is refused while the loading screen shows, because the loading screen hides the controls. The menu then stays open, and one log line says why the start was refused.

"Reset layout" opens a confirm dialog with the title "Reset the layout?" and the focus on Cancel. The body says that all controls go back to their default place and size, and that all are shown. The Reset button of the dialog calls `vpad_reset_layout`. Every control goes back to its default place and size, and every control is shown.

The Buttons group holds the row "All" and one switch for each of the 17 controls. The switches follow the order of `VPAD_CONTROLS` in `engine/src/nx/runtime/platform/vpad.c`. Each switch shows the row of its setting `controls_<ID>_shown`. The row "All" is on while every control is shown. A change of "All" sets every switch to the new value, and only the controls whose value changes are written.

The switches and the row "All" write through `vpad_ini` and then `vpad_store_shown`, under `ui_lock`. They do not use the backend's change queue. That queue holds 16 entries (`CHANGES_MAX` in `engine/src/nx/runtime/platform/backend/sdl3.c`), and one change of "All" writes 17 values.

### Software keyboard dialog

A game opens the software keyboard dialog when it asks the player for text. The dialog is modal and centred, and it is drawn with the MD3 widgets of the menu (section 6). The game gives the title, the body text, the guide text that shows in the empty field, the least and the most of the line, the label of the OK button, and whether the line is a password or only digits. The dialog is 712 units wide (`kDialogWidthPx` in `engine/src/nx/gpu/vk/engine_keyboard.cpp`), and the keyboard box of the ScarletNX overlay stays idle while the dialog is open, as section 12 describes.

The dialog has these parts, from the top:
- the title and the body text,
- the text field, which holds the line. For a password, each character shows as a dot, and a button at the right of the field toggles between the dots and the text. Each open starts with the dots,
- the counter, which shows the length of the line in UTF-16 units against the game's most. After an OK that the game's least refused, the counter line reads "At least N characters" in the error colour, until the line reaches the least,
- the keys: a grid of four rows, with the digits 0 to 9 in the first row, and the letters, or the symbols after the layer key. Under the grid come Shift, the layer key (labelled 123 on the letters and abc on the symbols), Space, Backspace and the cursor keys. A line of digits gets a number pad instead, with the rows 1 2 3, 4 5 6, 7 8 9 and . 0 -, and a row with Backspace,
- the buttons Cancel and OK,
- the hint line, which follows the input mode.

The dialog opens with the focus on the key a, or on the key 1 in the number pad.

Each device types into the line this way:
- Physical keyboard: the typed characters, from the keyboard or an input method. Backspace, Delete, the arrow keys, Home and End edit the line. Enter gives the line, which is OK, and Esc cancels.
- Gamepad, in Controller mode: A presses the focused key or button, B deletes the character before the cursor, X types a space (not in a number line), Y toggles Shift, L and R move the cursor, and + (Start) gives the line. The D-pad moves the focus.
- Touch and the mouse: a tap or a click works on a key, a button or the text field. Touch works in every mode, and the mouse works in Keyboard and mouse mode.
- Ctrl+V: pastes the clipboard, in Keyboard and mouse mode, and in Controller mode while no gamepad has a player slot.

The rules of the line are these:
- The least: OK below the game's least is refused, and the dialog stays open.
- The most: a character that would take the line past the game's most is refused. The line counts UTF-16 units, as the game does, so a character from U+10000 on takes two units.
- Control characters: a control character, below U+0020 or DEL, is refused.
- Digits only: when the line is for digits, the physical keyboard and a paste take only the digits `0` to `9`. The number pad's `.` and `-` keys insert their character all the same.
- Paste: the clipboard text goes through the same rule as the typed text, one character at a time. A character that the rule refuses is left out, and the rest goes on.
- Clipboard thread: SDL3 reads the clipboard on the main thread only. The event poll of the window (`video_poll` in `engine/src/nx/runtime/platform/backend/sdl3.c`) reads the clipboard on a Ctrl+V, and it gives the text to the dialog with `imgui_input_push_text`. The dialog never reads the clipboard itself.

The hint line follows the input mode: Controller mode shows the gamepad hints, and Keyboard and mouse mode shows the Enter and Esc hints.

### Debug page

The Debug page has these groups, in this order:
- **Live values**: the Frame, Hardware and Display rows. Each one is a value row, and its pane shows its facts. The Frame pane also shows a graph of the recent frame times. The Frame facts are the last frame, the longest frame, the CPU frame prep, the CPU busy time, the pipeline waits and the texture uploads. The Hardware facts are the GPU load, the GPU temperature and power, the video memory and its clock, the processor load, temperature and power, the memory used and in total, and the memory that the game takes. The Display facts are the window, the game resolution, the scaling filter, the anti-aliasing, the frame limit and the V-sync mode.
- **Overlays**: the switches for the performance overlay and the input display, with the corner of each.
- **Logs and IPC**: the log level, the log size limit and the answer for unknown commands. The rows are `log`, `log_max` and `auto_stub_ipc`.
- **Textures**: the switches for the native ASTC, BCn and ETC2 formats. The rows are `native_astc`, `native_bc` and `native_etc2`.
- **Developer settings**: a fold that holds five groups, Recompiler and memory, Vulkan, NVN diagnostics, Macros, and Profilers and captures. The fold starts closed. Its row uses the `expand_more` icon (Material Symbols Rounded, U+E5CF).

The labels of the rows come from the table in `engine/src/nx/gpu/vk/engine_menu_debug.cpp`. The table gives each row its group, and the page shows its label in place of the name in `settings.txt`. The rows of a group follow the order of the table.

The setting `imgui` has no row on this page. The showcase and the stats overlay rows are on this page and not on the Display page.

The Tracy rows (`tracy_profiler`, `tracy_sampling`, `tracy_port`, `tracy_capture_tool` and `tracy_open_trace`) show only in a build with `SNX_TRACY`. In another build the page skips them and logs nothing.

The rows use the same widget rules as the other settings pages (section 4).

The hardware values (the GPU, the video memory, the processor and the memory) are read only while the Debug page is on screen, or while the performance overlay (the setting `stats`) is at level Standard or Detailed. In other cases, no hardware read is requested. When the ImGui windows stop, the request is cleared.

### Performance overlay rows

The performance overlay (the setting `stats`) has four levels: Off (0), Minimal (1), Standard (2) and Detailed (3). This part describes the Detailed level, which `engine/src/nx/gpu/vk/debug_overlays.cpp` draws. Its parts come in this order from top to bottom:
- a header with the frames a second as a large number (28 px, `kPerfFpsLargePx`), the word FPS after it, and the last and the slowest frame time in milliseconds at the right edge, all on one baseline,
- the frame-time graph, as at the Standard level,
- the Load, Memory, Prep / busy and Waits / uploads rows,
- the Render row,
- the Scaling row and the Anti-aliasing row,
- the Upscaler row, only while an upscaler runs,
- the Frame limit row and the V-sync row,
- after a gap of 6 pixels (`kPerfSectionGapPx`), a dim footer line, "NXAevora Engine" with the commit of the build in brackets, drawn at 0.6 of the overlay's alpha (`kEngineLineAlpha`).

The Render row shows the size that the game renders at and the size that the upscaler makes. When an upscaler runs at a quality other than Native and the two sizes differ, the row reads the source size, an arrow and the upscaled size, as `1280x720 -> 1920x1080`. Otherwise it reads the output size alone, as `1920 x 1080`.

The Upscaler row reads the upscaler's name and the quality, joined by a middle dot, as `FSR · Balanced`. The name is DLSS, FSR, XeSS or Spatial. The quality is the one that the upscaler was set up with, so it reads Native when the render resolution cannot take the chosen scale.

The overlay shows the upscaler, the quality and the sizes that run. The upscaler, the quality and the render resolution apply at the next start (section 4, the Graphics page), so until the game restarts after a change, the overlay keeps showing the running values.

### About page

The About page is the last page of the rail. It has these rows and groups, in this order:
- the row **Build**, with the logo of the program and the facts Branch and commit, Compiler and System. They come from the build line of `snx_build_info` (`engine/src/common/utilities/build_info.c`),
- the row **Game**, with the title, the version and the title ID of the game that runs. They come from `EngineMenuGameCardLoad` (`engine/src/nx/gpu/vk/engine_menu_game.h`),
- the row **License**, with a fixed text. The text says "GPL-3.0-or-later. Unofficial project, not affiliated with the makers of the game. You need your own copy of the game." It is in `engine/src/nx/gpu/vk/engine_menu_about.cpp`,
- the fold **Third-party notices**, which lists the name and the license of each component, with one value row for each notice. It starts closed, and it closes again when the engine menu's context is made again. The list is a constant table in `engine_menu_about.cpp`. The page does not read `docs/CREDITS.md` or `engine/docs/CREDITS.md`, and the table follows the notices of `docs/CREDITS.md`,
- the group **Tools**, with the action **Copy build info** and the action **Open log folder**. Copy build info copies the build line, the title, the version and the title ID to the clipboard. Open log folder opens the folder of the program's log file. The second action is off while that file does not exist (`imgui_about_log_path` in `engine/src/nx/gpu/vk/imgui.c`),
- the group **NXAevora Engine**.

## 5. Theme

The theme uses one seed color, `0xF97316`. The theme has only the dark scheme. The palette comes from an HCT port of material-color-utilities (Apache 2.0, commit `0f07b687`).

The fonts. The engine menu and the crash page take each font from its file in the `fonts/` folder of the game's data folder, when that file is there:
- **Roboto** (`fonts/Roboto-Variable.ttf`) for Latin text,
- **Roboto Medium** (`fonts/Roboto-Medium.ttf`) for the titles and the labels of the menu, which is a static instance of the variable Roboto made by `tools/roboto_medium_font.py`,
- **Noto Sans JP** (`fonts/NotoSansJP-Regular.otf`) for Japanese text, merged into the same font,
- **Material Symbols Rounded** (`fonts/MaterialSymbolsRounded-Subset.ttf`) for the icons, merged into the same font. The subset holds the 32 icons of the menu.

When a file is not in `fonts/`, the program uses a copy that is compiled into it. The Roboto, Roboto Medium and Material Symbols copies are made from `assets/fonts` when CMake configures the build (`engine/cmake/menu_fonts.cmake`). The Japanese copy comes from the shared fonts (`engine/cmake/shared_fonts.cmake`).

The type scale of the theme, with the constants of `engine/src/nx/gpu/vk/md3/md3_theme.h`:

| Role | Size |
|---|---|
| Title large (the rail title) | `kTitleLargePx` = 22 |
| Headline medium (the page title) | `kHeadlineMediumPx` = 28 |
| Title medium | `kTitleMediumPx` = 16 |
| Body large (the row labels) | `kBodyLargePx` = 16 |
| Body medium | `kBodyMediumPx` = 14 |
| Label large (the rail labels, the values and the hints) | `kLabelLargePx` = 14 |
| Label medium | `kLabelMediumPx` = 12 |

The scale of the other overlays is the UI scale. The toasts, the shader prepare screen, the on-screen controls drawing, the performance overlay and the crash page use `md3::UiScale`. It is 1.25 times the larger of the display scale and the window pixel height over 1080, clamped to 1.25 (`kMinUiScale`) to 3.75 (`kMaxUiScale`). The constants are `kUiSizeFactor` = 1.25 and `kReferenceHeightPx` = 1080. A display scale that is not positive counts as 1.0. The engine menu does not use this scale, and its scale is the menu scale of section 3.

The shape corners:

| Corner | Size |
|---|---|
| Small | `kCornerSmallPx` = 8 |
| Medium | `kCornerMediumPx` = 12 |
| Large | `kCornerLargePx` = 16 |

A pill uses half of its height.

## 6. Components

These sizes set the components, in units of the menu scale. Each state layer uses `kStateHover` = 0.08, `kStateFocus` = 0.10 or `kStatePress` = 0.10, as its name says.

| Widget | Size | States |
|---|---|---|
| Switch | `kMenuSwitchW` = 52 by `kMenuSwitchH` = 32 | Off and on |
| Slider | Track `kMenuTrackW` = 200 at most, `kMenuTrackH` = 16 high and at least `kMenuTrackMinW` = 40 wide. Handle `kMenuHandleW` = 4 by `kMenuHandleH` = 32. Value text at least `kMenuSliderValueMinW` = 48 wide, in its own part of the row | Handle and value text |
| Button | Height `kButtonHeightPx` = 36. Minimum width `kButtonMinWidthPx` = 64. Horizontal padding `kButtonPaddingPx` = 20 each side. Pill rounding | Filled, tonal, outlined, text and error outlined. Hover, focus and press layers. A 1 px outline for the outlined kinds |
| Rail item | Height `kRailItemHeightPx` = 40. Corner `kRailItemCornerPx` = 20. Icon `kRailIconSizePx` = 24. Icon gap `kRailIconGapPx` = 12. Padding `kRailItemPaddingPx` = 16 | Selected: secondary container. Unselected: hover, focus and press layers |
| List row | Minimum height `kMenuRowMinHeight` = 52, or `kMenuSlotRowMinHeight` = 61 for a save state row. Padding `kMenuRowPad` = 16. Part gap `kMenuPartGap` = 12. Inner gap `kMenuInnerGap` = 4. Restart mark `kMenuMarkSize` = 18 | Selected: fill of the secondary container. Hover: a layer. No focus ring |
| Icon of a row action | `kMenuIconSize` = 24 | None |
| Key or control chip | Height `kMenuChipH` = 32. Padding `kMenuChipPad` = 12 | None |
| Save state thumbnail | 80 by 45 units, inset `kMenuSlotThumbInset` = 8, corner `kMenuSlotThumbCorner` = 8, gap `kMenuSlotTextGap` = 12 | None |
| Dropdown popup | At least `kMenuPopupW` = 220 wide. Gap `kMenuPopupGap` = 4 to the row | Open and close |
| Number field | Edit field `kMenuEditFieldW` = 240 wide. Its own height, corner `kDropdownCornerPx` = 4, padding `kDropdownPaddingPx` = 12, outline `kTextFieldOutlinePx` = 1 and caret `kTextFieldCaretPx` = 1. Background `surface_container_highest`. Text at the body large size | Hover, focus and press layers. The outline is the outline color, or the error color after a rejected commit. A caret while an edit is open. The edit rules are in [Display, Visuals, Graphics and Performance pages](#display-visuals-graphics-and-performance-pages) |
| Group | Label inset 16 and label gap 8. Gap between groups 24. Gap between rows 2. Ends rounded by 16 and the corners between rows by 4 | None |
| Dialog | Centered and modal, with a scrim. Width given by its page, 300 units for the Game page dialogs and 340 units for the slot dialogs. Window padding 24 horizontal by 20 vertical. Corner `kCornerLargePx` = 16. Background `surface_container_high` | Open and close fade. A close input starts the fade |
| Supporting pane | Padding 24. Corner 16. Background `surface_container_low`. Divider of 1 unit with gaps of 16. Logo 96 units square with corner 24. Picture of 16 by 9 with corner 12. Empty picture icon 48. Button gap 8. Choice label width 120 and choice text at least 96. Choice gap 8 and row gap 8 | None |
| Text field (on the software keyboard) | Height `kTextFieldDialogHeightPx` = 56, padding `kTextFieldDialogPaddingPx` = 16 | Focus outline |

The menu has no card. The crash page keeps its card (`md3::CardBegin`).

The focus ring is `kFocusRingPx` = 2 thick and uses the secondary color. It shows only when the ImGui nav cursor is visible. A mouse click hides the nav cursor, so no focus ring follows the mouse. The list rows show their selection as a fill and draw no ring.

Disabled text uses the MD3 disabled alpha, 0.38 (`kDisabledAlpha` in `engine/src/nx/gpu/vk/md3/md3_theme.h`). The theme sets ImGui's `style.DisabledAlpha` to it, and a disabled row draws its text at it.

The text of a list row wraps before its right part. The text column is the row width less the padding at each side, the right part and the part gap. The row height is the largest of the minimum height, the height of the right part, and the wrapped text with the padding above and below it.

## 7. Motion

The curves are CSS cubic-bezier control pairs:

| Token | Control points |
|---|---|
| Standard | `kCurveStandard` = (0.2, 0.0, 0.0, 1.0) |
| Emphasized decelerate | `kCurveEmphasizedDecelerate` = (0.05, 0.7, 0.1, 1.0) |
| Emphasized accelerate | `kCurveEmphasizedAccelerate` = (0.3, 0.0, 0.8, 0.15) |

The durations are `kDurationShortMs` = 100, `kDurationShortLongMs` = 200, `kDurationMediumMs` = 300 and `kDurationMediumLongMs` = 400. They are defined in `engine/src/nx/gpu/vk/md3/md3_motion.h`. The 400 ms token has no use in the code.

| Use | Curve | Duration (ms) |
|---|---|---|
| Panel open | Emphasized decelerate | 300 |
| Panel close | Emphasized accelerate | 200 |
| Page change (fade and offset) | Emphasized decelerate | 300 |
| Rail indicator | Standard | 200 |
| Switch | Standard | 200 |
| State layers (hover, focus, press) | Standard | 100 |
| Row selection fill | Standard | 100 |
| Dialog and scrim open | Emphasized decelerate | 300 |
| Dialog and scrim close | Emphasized accelerate | 200 |
| Bottom bar hint crossfade | Standard | 100 |
| Page scroll | Standard | 200 |

The "Reduce motion" setting on the Display page makes every transition instant. A tween returns its target at once when reduce motion is on.

## 8. Fades

The engine menu draws the panel into an offscreen image, and the image is composited over the swapchain image with the panel alpha. So the panel fades as one picture, and its parts do not fade one by one. The composite is in `engine/src/nx/gpu/vk/imgui.c`.

All draw-list colors follow `style.Alpha`. A page fade and a component fade use `ImGui::PushStyleVar(ImGuiStyleVar_Alpha, value)`, so every color of the page or the component follows the value. The text, the icons and the focus ring use `ImGui::GetColorU32(color, alpha_mul)` for the same result.

## 9. Dropdown placement

The dropdown popup of a list row is at least 220 units wide, and it is at least as wide as its own content. Its right edge is the right edge of the row, and it moves inside the page area when it would leave that area. The popup opens below the row when its full height fits there. When it does not fit below and fits above, it opens above the row. When it fits on neither side, it opens on the side with more room, and its height is limited to that room. The popup keeps a gap of 4 units from the row (`kMenuPopupGap`). The popup scrolls to show the selected item.

## 10. Scrolling

The mouse wheel and the navigation scroll are eased. The wheel step adds to the target and not to the eased value, so quick notches keep the full distance. A scrollbar drag is direct and cancels the eased motion. Reduce motion makes the scroll direct. The scroll tween uses the standard curve and 200 ms.

The nav scroll keeps the focused row of a page visible. The whole row box counts, not only the right part. A row above the view scrolls to its top, and a row below the view scrolls to its bottom. The first row of a page scrolls to 0, and the last row scrolls to the maximum. The maximum uses the content of this frame, including the growth of the page in this frame, and not the value that ImGui wrote in the last frame.

The rail scrolls to the selected page in the same way. The rail has no visible scrollbar. It scrolls only when its items are taller than its body, and it keeps the selected item fully visible after each page change. The first item scrolls the rail to 0, and the last item scrolls it to the maximum.

## 11. ImGui 1.93.0 notes

The menu depends on these ImGui rules. A note gives the flag or the function name.

- `ImGui::PushFont(nullptr, size)` pushes an unscaled pixel size. The style fields `FontSizeBase`, `FontScaleMain` and `FontScaleDpi` scale it. `ImGui::StyleColorsDark` is the base, and `ScaleAllSizes` scales the sizes.
- A custom widget is one ImGui item. `ImGui::ItemSize`, `ImGui::ItemAdd` and `ImGui::ButtonBehavior` give it an id, so keyboard and gamepad navigation reach it.
- The focus ring reads `ImGuiContext::NavCursorVisible` with `ImGui::IsItemFocused`. A mouse click clears the nav cursor.
- `ImGuiChildFlags_NavFlattened` on the bottom bar, the rail and the page lets the navigation cross the child windows.
- `ImGuiChildFlags_AlwaysUseWindowPadding` on a borderless child keeps the pushed `WindowPadding`. Without it the child ignores the padding.
- `ImGuiChildFlags_AutoResizeY` lets a card take the height of its content. The crash page uses it.
- `ImGui::SetNextWindowPos(pos, ImGuiCond_Always)` on a popup skips `FindBestWindowPosForPopup` and `ClampWindowPos`. `ImGui::SetNextWindowSize(size, ImGuiCond_Always)` replaces the forced `AlwaysAutoResize`. `ImGui::BeginPopup` then uses the position and the size as given.
- The dropdown popup has a transparent `ImGuiCol_PopupBg` and draws its own background. `ImGuiStyleVar_PopupRounding` and `PopupBorderSize` set its shape.
- A closing fade uses `ImGuiWindowFlags_NoInputs`.
- The eased page scroll reads `window->ScrollTarget` and `window->ScrollTargetCenterRatio` after `ImGui::NewFrame` wrote the wheel and the nav scroll. `ImGui::GetIO().MouseWheel` gives the wheel step. `ImGui::SetScrollY(window, value)` writes the eased value. A scrollbar drag sets `window->Scroll` directly and shows as `context->ActiveId == ImGui::GetWindowScrollbarID(window, ImGuiAxis_Y)`.
- The rail items take no nav focus: each one is drawn with `ImGuiItemFlags_NoNav` (`ImGui::PushItemFlag`). A page change moves the focus to the page's first row with `ImGui::SetNavID` and `ImGui::NavMoveRequestCancel`. When a field is being edited, the rail sets the nav ID to 0 and clears the active item with `ImGui::ClearActiveID`, so the field commits.
- The slider reads `ImGuiKey_GamepadDpadLeft` and `ImGuiKey_GamepadDpadRight` (or the arrow keys) with `IsKeyPressed(key, true)`, then calls `ImGui::NavMoveRequestCancel` so the key does not also move the nav.
- A dialog uses `ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f))` and `ImGui::BeginPopupModal` with `AlwaysAutoResize`, `NoTitleBar`, `NoSavedSettings` and `NoMove`. The scrim color `ImGuiCol_ModalWindowDimBg` is read before `Begin` and pushed with a scaled alpha. `ImGuiStyleVar_Alpha` fades the content. At zero alpha `ImGui::CloseCurrentPopup` closes the modal.
- `ImGuiConfigFlags_NavEnableKeyboard` and `ImGuiConfigFlags_NavEnableGamepad` turn on the navigation. `ImGuiWindowFlags_NoBringToFrontOnFocus` keeps the panel in order.
- `ImGui::IsWindowAppearing` marks the first frame of a dropdown popup, so the menu can scroll to the selected item before it is drawn.

## 12. Overlaps with the ScarletNX SDL overlay

These parts of the old overlay share data or input with the engine menu. Check each one before a delete. The names are file and function names.

- The keyboard box: `overlay_keyboard_*` in `overlay.c`. The software keyboard dialog reads its request, and the box's own taps and gamepad buttons stay idle while the windows run.
- `gamepad_map` and the `gamepad_pN_*` keys: the Controllers page changes them, and the `.ini` file keeps them (`gamepad.c`, `imgui_settings.c`, `sdl3.c`, `engine_menu_input.cpp`, `settings.txt`).
- `stats` and `showcase`: the F12 and F6 hotkeys in `sdl3.c` and the rows of the Debug page set them.
- The input gate `owned`: `imgui_sdl_event` in `imgui_sdl.c` and `imgui_sdl.h`.
- The `imgui` setting in `settings.txt`: `imgui=0` switches the debug windows off. The engine menu and its software keyboard still draw.

The per-player gamepad settings are on the Controllers page, in section 4.

## 13. Migration

This section holds no steps. The changes that built the menu are listed one by one in `docs/build/runtime-changes.md`.

## 14. Texts and files

### Short texts

The engine menu shows short texts that `engine/src/nx/runtime/settings.txt` gives for each setting. A setting has these lines for the menu:
- `menu TEXT` gives the short text of the setting, which the pane shows as the help of its row. A setting has at most one `menu` line.
- `choice VALUE TEXT` gives the text of one choice. A setting has one `choice` line for each value that has a text. A choice line is only for a setting that has a `words` line. For an int setting, VALUE is an integer in the range of the setting. For a text setting, VALUE is one of the words.

`engine/tools/settingsgen/settingsgen.c` checks these lines. It fails when a `menu` line has no text, when a setting has a second `menu` line, when a `choice` line has no value or no text, when a value has a second choice, when a choice is for a setting without words, when an int choice is not an integer or is outside the range, when a text choice is not one of the words, and when a `menu` or a `choice` line is in a repeat, in an llvm table or in a table that is not a runtime table.

`settingsgen` writes the generated file `settings_menu.c` (`write_menu`) into the generated folder of the build. It holds the table `g_ini_menu_texts`, with an entry for each setting that has a `menu` or a `choice` line, the choice tables `g_menu_choices_N` and the count `g_ini_menu_texts_count`. `imgui_settings.c` reads the table. `imgui_settings_choice_text` gives the text of a value, and NULL for a value without a text. When a setting has no `menu` line, its pane shows the help text of its ini file. The test `settingsgen` checks the entries of the generated file, and the test `imgui_settings` checks the choice texts.

### Files

The engine menu is in `engine/src/nx/gpu/vk`. These files have these jobs:
- `menu_layout.{h,cpp}`: the columns of the frame (section 3). Host test `menu_layout`, which also links the menu scale.
- `menu_rows.{h,cpp}`: the row model without ImGui. It holds the row kinds, the selection and its fallback, the actions and the bottom bar hints, the row geometry, the slider and the popup placement. Host test `menu_rows`.
- `menu_settings.{h,cpp}`: the widget of a setting row, the rule of the hidden upscaler rows, the groups and the number that a field commits, without ImGui. Host test `menu_settings`.
- `menu_list.{h,cpp}`: draws the groups and the rows of a page, and runs the input of a row. It has no host test.
- `menu_pane.{h,cpp}`: draws the supporting pane and its buttons. It has no host test.
- `engine_menu.{h,cpp}`: the shell. It holds the frame, the rail, the bottom bar, the page change, the back rule, the row actions and the dialogs of the pages. The host test `engine_menu` (`engine_menu_pure.cpp`) builds its pure rules.
- `engine_menu_game.{h,cpp}`: the Game page, with the save states, their dialogs and the Exit dialog. Host test `engine_menu`.
- `engine_menu_input.{h,cpp}`: the Keyboard and Controllers pages and their capture state. Host test `engine_menu`, and the host test `input_capture` for the rule of one event.
- `engine_menu_controls.{h,cpp}`: the On-screen controls page. Host test `engine_menu`.
- `engine_menu_debug.{h,cpp}`: the Debug page, with its table of rows and its live values. Host test `engine_menu`.
- `engine_menu_about.{h,cpp}`: the About page. Host test `engine_menu`.
- `md3/`: the MD3 core. `md3_scale` (host test `md3_scale`) gives the scales, `md3_theme` the theme, `md3_palette` the palette (host test `md3_palette`), `md3_motion` the tweens (host test `md3_motion`), `md3_layout` the scroll and row rules (host test `md3_layout`) and `md3_widgets` the widgets.
- `imgui_settings.{h,c}`: the settings model that the pages read (host test `imgui_settings`).
- `engine/src/nx/runtime/platform/input_capture.c`: the rule of one event of a capture (host test `input_capture`).
- `engine/tools/settingsgen/settingsgen.c`: the generator of the settings model and `settings_menu.c` (host test `settingsgen`).
