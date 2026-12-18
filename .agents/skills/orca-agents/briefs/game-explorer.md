<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: game explorer

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: game explorer

The brief must contain these items:

1. The question: the guest addresses or the symbol names of the functions, and which module (main, sdk, or the
   other modules of the decrypted game folder `D:/.Developments/nxaevora/dumprom/PLA-1.1.1`, the same ExeFS as `game/work/Arceus`).
2. The tools to use: `tools/disasm.py`, `tools/find_callers.py`, `tools/maxwell_label.py` and the notes in `docs/`
   (see "How to work" in `.agents/WORK_PLAN.md`). Check the layout of the program before the analysis.
3. The task: tell what each function does (inputs, outputs, state it changes), who calls it, and what it expects from
   the runtime (a service reply, a kernel call, a memory layout, a timing). Separate what the disassembly shows from
   what is a guess.
4. The references: Switchbrew and the disassembly. Atmosphere is GPL-2.0-only: it can be read as a reference of
   Horizon behavior, but no code is copied from it.
5. The format of the report: for each function, a short summary, the evidence (addresses, short disassembly), the
   expectation of the runtime, and the open questions.
6. The limits: read-only, do not edit, do not start the game, do not copy extracted game files into the report, write
   the report to `<report path>`.

## Fixed text (old `brief-template.md` section 4)

## 4. Game explorer

```markdown
## Symptom and known facts

Pokemon Legends Arceus, update 1.1.1, module `<main | sdk>` (main base 0x8005000). <Symptom.>

Read `<earlier report>` first. Facts checked by the caller:
- <address: what it does>

## Tools

Script `<S>/analysis/read_sdk.py`. Run it directly from PowerShell: `python <S>/analysis/read_sdk.py <command> <args>`.
It sets its own environment: do not write a wrapper script and do not set variables. Commands: `layout`,
`dis <start> <end>`, `words <addr> <bytes>`, `callers <addr>...` (direct `bl`), `refs <addr>` (code that makes or reads the
address), `strings <text> [--module NAME] [--max N]`, `ptrs <addr> <count>` (relocated pointers), `ptrto <addr>...` (data
that points to the address), `vtable <addr> [count]`. From a string to its code: `strings`, then `refs` with the start
address. `vtable` without a count stops at the first slot that is not code, also between the parts of one class with
more than one base: give a count to read past it. Run `layout` before the analysis. Write
long disassembly to `<S>/analysis/<topic>/` and read only the parts that you need. Do not run `cmake` or `ctest`.
References: Switchbrew and the disassembly. Atmosphere is GPL-2.0-only: read it, do not copy code from it.

## Questions

1. <Address or symbol, and the question: inputs, outputs, state it changes, callers, what it expects from the runtime.>

If the questions are not answered after <25> disassembly calls, stop and write the facts checked and the open items.
The task is then not complete: say so in the first line of the report.

## Limits

Read-only. Do not edit files, do not commit, do not push, do not start the game. Do not copy extracted game files into
the report (addresses, symbol names and short disassembly are allowed). Write the report to `<S>/reports/<name>-<n>.md`.
```
