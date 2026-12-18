<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Getting started

This guide shows how to start Pokemon Legends: Arceus for the first time after you recompile it on Windows. There is no launcher yet, so you start the game from the command line or from its own program file.

## What you need

- A system that meets the [requirements](../../README.md#requirements) in the main README.
- A recompiled game folder, made with [how-to-recompile.md](how-to-recompile.md). The target version of the game is 1.1.1.

## Start the game

You can start the game with the `run` command of the engine:

```sh
engine/build/default/nxaevora-engine.exe run game/recompiled/01001F5010DFA000
```

The `run` command takes the folder of a recompiled game. If your engine is a portable copy or a nightly build, use the path of its `nxaevora-engine.exe` instead. You can also start the program `01001F5010DFA000.exe` inside `game/recompiled/01001F5010DFA000/` directly.

## First controls

These keys control the engine while the game runs:

- `F2` or the gamepad's Guide button opens and closes the engine menu.
- `F11` or `Alt+Enter` switches between windowed mode and full screen.
- `Escape` leaves the game. While the engine menu is open, it goes back in the menu instead.

Loading a save state with `F8` does not work on Windows (issue #175). The full list of keys is in [USAGE.md](../../engine/docs/USAGE.md).

## Saves, settings and logs

The recompiled game folder `game/recompiled/01001F5010DFA000/` holds your game's files:

- Saves are in `01001F5010DFA000_data/save/user.<uid>`, beside `control.nacp`.
- Settings are in `01001F5010DFA000.ini`.
- The log of the current run is `01001F5010DFA000.log`, and the four older runs are in `logs/`. An early fatal error before the renderer starts is written to `scarletnx-error.log`.

The [folders section of USAGE.md](../../engine/docs/USAGE.md#folders) describes the full folder layout.

## Change a setting

You can change settings in the engine menu (press `F2` while the game runs) or with the `settings` command.

The `settings` command reads and writes the game's settings. `settings list` prints them, `settings get KEY --game=PATH` prints one value, `settings set KEY VALUE --game=PATH` writes one value, and `settings check KEY VALUE` checks one value with no file. The full list of commands and options is in [USAGE.md](../../engine/docs/USAGE.md).

## When the game does not start

If the game fails to start or crashes, check `01001F5010DFA000.log` and `scarletnx-error.log` in the game's folder.

If you find a bug, open an [issue](https://github.com/nxaevora/NXAevora/issues/new/choose). Paste only the log lines that the form asks for, as text. Do not attach the whole log, your saves or any game files.
