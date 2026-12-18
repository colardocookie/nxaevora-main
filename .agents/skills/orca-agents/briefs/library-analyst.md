<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: library analyst

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: library analyst

Use it for the NVN functions that a part of stage 3 (for example 3b-4) must implement. Give 10 to 15 functions in one
brief. The brief must contain these items:

1. The function names, and the module of the NVN library (`main` or `sdk`). The agent finds the addresses with the
   resolved addresses in the log (`nvn: <name> -> <address>`) or with `tools/symbols.py`.
2. The tools and notes: `tools/disasm.py`, `tools/find_callers.py`, and `docs/records/graphics/nvn-design.md` (sections 2-6 and "3a
   Result"). The agent checks the layout of the program before the analysis.
3. The task: for each function, read the library code and tell which words of the object it reads and writes (offset and
   size), what it does with the other arguments, what it returns, which state outside the object it changes (a lock, a
   counter, a call to a kernel or service function), and what it does when an argument is zero or out of range.
4. The format of the report: one table row for each function with the columns name, address, reads, writes, result, side
   effects, checks. Below the table, the open questions, at most 3 lines for each. Separate what the disassembly shows
   from a guess. Do not write prose outside the table and the questions.
5. The limits: read-only, do not edit, do not start the game, do not copy extracted game files into the report (short
   disassembly and addresses are allowed), write the report to `<report path>`.
