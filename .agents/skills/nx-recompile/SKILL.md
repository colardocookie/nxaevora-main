---
name: nx-recompile
description: Recompile Pokemon Legends Arceus from the decrypted game folder with the portable NXAevora Engine in game/scarletnx. Use it when you recompile the game, apply new hints, or check that a recompile finished. It does not start the game.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Recompile the game

## Before you start

Take `game/` before the recompile (`.agents/WORK_PLAN.md`, "Shared resources"). If another task owns it, wait.

1. Look for a running recompile: `Get-Process nxaevora-engine, 01001F5010DFA000* -ErrorAction SilentlyContinue`. If one runs, wait. Never
   start a second recompile. Two recompiles write the same files and can damage them.
2. The portable program is `game/scarletnx/bin/nxaevora-engine.exe`. If NXAevora Engine was built again, make the portable
   copy again (`docs/build/engine-build.md`).
3. The input is the decrypted game folder, outside the repository: `D:\.Developments\nxaevora\dumprom\PLA-1.1.1`
   (`ExeFS/`, `RomFS/`, `control.nacp`, game version 1.1.1, the update is in it). NXAevora Engine reads no keys and no
   `.nsp` or `.xci`. It refuses such a file.

## Command

Run it in the background. The output goes to a log file in the scratchpad. Use `cmd /c` for the redirect, because
the PowerShell redirect gives an empty log and no exit code.

```powershell
$root = 'D:\.Developments\nxaevora\project-main'
$game = 'D:\.Developments\nxaevora\dumprom\PLA-1.1.1'
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
cmd /c "`"$root\game\scarletnx\bin\nxaevora-engine.exe`" -r --outdir `"$root\game\recompiled`" `"$game`" > `"<scratchpad>\recompileN.log`" 2>&1"
"exit=$LASTEXITCODE" | Add-Content "<scratchpad>\recompileN.log"
```

- `-r` recompiles and does not start the game. There is no `--update`: the folder holds the updated game.
- The game name of a folder input is the title ID. The recompile writes the base program `01001F5010DFA000` in
  place: the saves (`<id>_data/`), the mods, the `.ini` and the shader cache stay.
- The `.ini` gets `romfs=<folder>\RomFS`. The RomFS is not copied. The data folder gets `exefs/`.
- With about 45000 hints the recompile takes about 11 minutes. When all units come from the unit cache, it is fast.

## Check the result

- An empty log is normal. The program prints almost nothing. Do not take it as a failure.
- The `exit=` line at the end of your log file is the exit code. The exit code in the task notification can be
  the exit code of another command. Do not use it.
- Look in `game/recompiled/01001F5010DFA000/`. A finished recompile has `01001F5010DFA000_code.dll` and the `.abi`
  stamps, `01001F5010DFA000_data/exefs/`, and `romfs=` in `01001F5010DFA000.ini`.
- To know that a recompile used new hints, compare the SHA-256 and the size of the `_code.dll` before and after.

## Jump-table hints (do this before the recompile)

Almost all misses are targets of jump tables, which the recompiler does not read. `tools/jump_table_scan.py` finds
the targets and writes them into the hints file, so the recompile marks them as leaders.

1. The scan reads the ExeFS of the decrypted folder (it takes `exefs/` or `ExeFS/`). It has the 1.1.1 layout, the
   layout of the base program now. If the game version changes, make the hints again. Old hints are not valid.
2. Run the scan. It takes a few seconds and needs no MSYS2:

   ```powershell
   $env:SNX_SCARLETNX = "$root\game\scarletnx\bin\nxaevora-engine.exe"
   python -I "$root\tools\jump_table_scan.py" "$game" `
     --hints "$root\game\recompiled\01001F5010DFA000\01001F5010DFA000.hints" --merge
   ```

3. `--merge` keeps the pcs that the runtime recorded and copies the old file to `<file>.bak`.
4. Recompile (see Command). The hints file is not in git. Make it again from the scan when you need it.

## Hints

- `nxaevora-engine -r` reads `<id>/<name>.hints` by itself. It marks each pc as a leader in the new code.
- The runtime names the hints file after the program that started. The base program (`01001F5010DFA000.exe`) runs
  the 1.1.1 code of the folder. Its modules are at the addresses of the old update program (main 0x8005000, sdk
  0xd3c7000).
- The old update program (`01001F5010DFA000_01001F5010DFA800v262144.exe`) was made from the update dump. It stops at
  start ("has no exefs/"), and its hints file is old. Do not use them.
- A hints file is valid only for the layout that wrote it. Check the `Loaded <module> at` lines of the run.
- Keep a copy of a hints file before you change it.

## Rules

- Do not start the game. The user runs the game.
- Do not delete `<id>_data/` (saves) without the user's answer.
