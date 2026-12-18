---
name: nx-log-read
description: Find and read the log and result files of a game run that the user made (game/recompiled/<id>/). Use it after the user says that they ran the game, or when you must judge a run from its files.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Read the result of a game run

The user runs the game. You find the files and read them. Do not ask the user to read a log or to report numbers.

## Files

The folder is `game/recompiled/<id>/`. The program name decides the file names. Since phase 7 the user runs the base
program `01001F5010DFA000.exe`, made from the decrypted folder (1.1.1). The old update program stops at start.

| File | Holds |
| --- | --- |
| `<name>.log` | The log of the last run. At the start of the next run, it moves to `logs/`. |
| `logs/<date>_<time>.log` | The logs of the runs before the last run (the last 5 runs are kept). The name is the time of the last write, not the start. When the user made more than one run, read these files too. |
| `<name>.hints` | The pcs that the recompiled code did not have (JIT misses). |
| `<name>.jitcache` | The code that the JIT compiled. |
| `threads.txt` | The state of each guest thread. It is written again every 15 seconds. Read a hang from it. |

Check the modification time first. A file that is older than the run is not the result of that run.

The owner of `game/` reads the run (`.agents/WORK_PLAN.md`, "Shared resources"). Before you use a log, check the exe
sha256 and its time against the task file. A log from a run of another task is not this run.

Check which program ran. The log tells it in its first lines (`game:` and `fs:` lines) and in the `Loaded <module>
at` lines. The base program runs the code of the folder it was made from (now 1.1.1, the layout of the old update
program). Runs before 2026-11-15 of the base program ran the 1.0 code at other addresses. Do not compare pcs of two
runs unless the module bases are the same.

## Read the log

The log grows to megabytes. Never print it whole. Use `Select-String` with a pattern, `-First`, and
`Get-Content -Tail`.

| Look for | Pattern | Meaning |
| --- | --- | --- |
| Crash | `Crash`, `svcBreak`, `FATAL` | The game stopped. Read the lines around it. |
| JIT misses | `jit:` | The number of misses and the functions that the JIT compiled. |
| Frame rate | `perf:` | Frames each second. |
| Shaders | `vulkan:` with `failed` | Shader programs that did not translate. |
| End of run | `frames=` | Frames shown and the hash of the last frame. |

The first lines of the log tell which program ran, which modules loaded and at which addresses
(`Loaded <module> at 0x...`).

## Report

Give the user the numbers and your reading of them: crash or no crash, number of misses, frame rate, failed
shaders. Compare with the earlier run when you have one. Keep a copy of a file in the scratchpad before the next
run replaces it, if you need to compare.

Ask the user only for what a file cannot tell, for example what the screen showed.

## Next step

For the pcs in a hints file, use the skill `nx-jit-triage`.

## Notes

- A host crash on Windows now names the DLL and lists the host frames as `<module>+<offset>`. Name the frames of the exe with `llvm-symbolizer --obj=<exe> --functions=short` on the address `0x140000000 + offset` (ImageBase of the exe). The exe must be the exact build that crashed: keep a copy of each test exe in `<S>/analysis/`.
- Which log is the crash run: compare the time in `scarletnx-error.log` with the file times. The dated files in `logs/` are earlier runs; the newest run is `<id>.log`. Do not take a dated log of a run without a crash as the crash run.
