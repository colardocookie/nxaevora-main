<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Briefs: the common parts

Copy section 1 into each brief. Sections 1a, 1b and 1c: see `.agents/brief-template.md`, "How to use". Section 2 gives the fixed values. Section 8 lists the checks of the caller after the result.

## 1. Common header (all roles)

```markdown
# Brief: <role>, <task name>

Report rule: the report is short and exact. No introduction, no summary, no praise, no repeated text. Each item has at
most 5 lines. Report only what you verified in the <code | disassembly>. Write "no findings" when there are none. Keep
facts and guesses apart (mark a guess with "GUESS"). Use ASD-STE100.
```

## 1a. Reading rules (analyser, investigator, game explorer)

```markdown
## How to read

1. Before you read, write a short list of the items that the question needs (in your notes, not in the report).
2. For a PR or a commit, first get the changed files and the changed functions and settings (`git diff --stat
   <range>`, then `git diff <range> -- <path>` for one file at a time). Search for the items of step 1 in that list,
   and read only the lines that you need, with their context.
3. Do not read a large file or a large diff in full at the start. Use `git grep -n`, then read a line range.
4. When a search gives too many results, make the path or the search word narrower. A cut output is not a complete
   search.
5. Use the facts that you already read. Read again only for a missing fact, a contradiction, a change, or a dependency.
6. The task is complete when the scope of the brief is checked, not when a count of results or calls is reached.
7. If you stop before the end, write in the report the facts checked (with evidence) and the items not checked.
8. Allowed paths outside the main folder: `C:/msys64/clang64/bin`, `C:/msys64/tmp`, `<S>/analysis/<name>/`,
   `<S>/mock-ui` and your worktree (the path in the brief). Use absolute paths. Put each helper script and log in
   `<S>/analysis/<name>/`. If a step needs another path, do not ask for permission: write the need in the report and
   continue with the other steps.
```

## 1b. Board knowledge (each task on the game)

```markdown
## Board knowledge (the other team's board: verified by them, not by us)

Search terms: <hashes, addresses, surfaces, subsystems>.
- `<board path:line>` (`Applies to: <...>`): <fact>.
<or: No match on the board for these terms.>

Use these facts as known facts. When your evidence disagrees with one, report both sources.
```

## 1c. Disassembly (the roles of step 1)

Delete the line on 3 calls for the game explorer and the library analyst. `<command>`: the script of section 4, "Tools".

```markdown
## Disassembly

You can disassemble the game in part: only what the task needs. Command: <command>.
When a part needs more than 3 disassembly calls, stop that part and write it as an open question.
Use the result for investigation and as a reference only: state the behavior and the evidence (addresses, short
disassembly). New code is our own code for that behavior. Do not use disassembled code as it is, and do not recommend to
build with it as it is. To put disassembled code into the engine exactly as it is, is a very dangerous act.
```

## 2. Fixed values

- `<S>` (scratchpad): the path in `.agents/WORK_PLAN.md`, "State". Write the full path in each brief.
- Repository: `D:/.Developments/nxaevora/project-main`. NXAevora Engine: `engine/`.
- Shell of the OpenCode agents: PowerShell 5.1. Give commands in PowerShell form (skill `orca-agents`, "Reading and
  shell"). MSYS2 script: `$env:MSYSTEM='CLANG64'; $env:CHERE_INVOKING='1'; & C:/msys64/usr/bin/bash.exe -l
  /tmp/<script>.sh <args>`. Patches: `python C:/msys64/tmp/patch-state.py` (skill `orca-agents`, "Follow-up work").
- Report: `<S>/reports/<name>-<n>.md`. Patch: `<S>/patches/<name>-<n>.patch`. Worktree: the Orca worktree path from
  `orca worktree create --json` (a new unit, a parallel task, the reviewer), or `<S>/wt-<name>` (a short job, the docs
  writer).
- Game: Pokemon Legends Arceus, update 1.1.1, title `01001F5010DFA000`. Module `main` base 0x8005000.
- Logs (main folder): `D:/.Developments/nxaevora/project-main/game/recompiled/01001F5010DFA000/01001F5010DFA000.log`
  (base program, made from the decrypted folder `D:/.Developments/nxaevora/dumprom/PLA-1.1.1`, 1.1.1 layout) and
  `D:/.Developments/nxaevora/project-main/game/recompiled/01001F5010DFA000/logs/*.log`.
- Line ends: before you name a file in a brief, check it with `file`. All files of
  `engine/src/nx/gpu/nvn/` (also `nvn_native.c`), `tests/nvn/*.c`, `settings.txt` and the docs have CRLF.

## 8. Checks of the caller after the result

- Patch: if it is UTF-16, make it again with `patch-state.py` in the worktree. Run `git apply --stat`, then
  `patch-state.py check <repo> <base> <patches in sequence>` (temporary index, no worktree change). On a worktree that
  has the change already, use `same`, not a new forward `git apply --check`. Read the whole patch (for a follow-up,
  the delta and the parts that it touches).
- A change of comments or explanatory text only, with the verified code the same: no new code verification
  (`AGENTS.md`, "Verification"). Look for a zero divisor, a NULL pointer, a missing refusal, and wrong float constants and masks.
- Before verification: name the target tests and one mutant for each new test (file, unique old text, new text, test).
  Send the patch to the code debugger (section 5a). Do not build or run the tests of the patch yourself.
- After verification: read the report and the diff of the debugger. Check only the parts that are missing, contradict
  or have no evidence. Check each expected value of a test against the facts or the register layout, not the code.
- Report, table or investigator list: check the evidence that a decision uses, and the parts that are missing,
  contradict or have no evidence. Do not do the research of a complete report again (`AGENTS.md`, "Reports").
