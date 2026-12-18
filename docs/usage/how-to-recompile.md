<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# How to recompile

This guide shows how to prepare your game files and recompile them with NXAevora Engine on Windows. There is no launcher yet, so you run the recompiler from the command line.

## What you need

You need NXAevora Engine first. You can get it in one of three ways.

- Build it yourself with the [engine build guide](../build/engine-build.md). The build makes `engine/build/default/nxaevora-engine.exe`.
- Make a portable copy with step 7 of the [engine build guide](../build/engine-build.md). Its program is `nxaevora-portable/bin/nxaevora-engine.exe` in your MSYS2 home folder.
- Download a nightly build, as the [nightly builds guide](nightly-builds.md) describes.

The commands in this guide use the path of your own build. If you have a portable copy or a nightly build, use the path of its `nxaevora-engine.exe` instead. Run the commands from the root of the repository, in the MSYS2 shell of the engine build guide.

## The game folder

The input is a folder that you make from your own game. It holds:

- `exefs/` (or `ExeFS/`), with the program files `main` and `main.npdm`. Use the ExeFS of the v1.1.1 update.
- `romfs/` (or `RomFS/`), with the RomFS of the game and the v1.1.1 update applied.
- `control.nacp`.

No keys are needed. The recompiler refuses NSP and XCI files, so decrypt your copy to a folder first.

## Optional: make the jump-table hints

The recompiler does not read the jump tables of the game. The hints file lists the targets of these tables, so the recompiled code has a start point at each target. The hints are valid for one game version only. Make them again for another version.

The scan does not create folders. Make the game's output folder first, then write the hints into it:

```sh
mkdir -p game/recompiled/01001F5010DFA000
export SNX_SCARLETNX="$(cygpath -m "$PWD/engine/build/default/nxaevora-engine.exe")"
python tools/jump_table_scan.py "C:/path/to/game folder" --hints game/recompiled/01001F5010DFA000/01001F5010DFA000.hints --merge
```

With `--merge`, the targets in an existing hints file stay, and the old file is copied to `<file>.bak`. The recompile reads the hints file by itself. It must have the name `<name>.hints` in the game's folder.

## Recompile

```sh
engine/build/default/nxaevora-engine.exe recompile "C:/path/to/game folder" --outdir game/recompiled
```

The game takes its title ID, `01001F5010DFA000`, as its name. The recompile writes its folder, `game/recompiled/01001F5010DFA000/`, with:

- `01001F5010DFA000.exe` and `01001F5010DFA000_code.dll`, the runtime and the compiled game code.
- `01001F5010DFA000.ini`, the settings. Its `[Game]` section has `romfs=`, the path of your RomFS folder. The runtime reads the RomFS from that folder, with no copy. Moving or deleting the folder stops the run.
- `01001F5010DFA000_data/`, the saves and `control.nacp`.

## Next step

Once the recompile finishes, follow [getting-started.md](getting-started.md) to start the game and configure its settings.
