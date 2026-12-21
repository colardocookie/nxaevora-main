<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: code writer and handler writer

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: code writer

Use it for one task of a design that is written and decided (for example one step of the 3c work order in
`docs/records/graphics/nvn-design.md`). The agent writes code, so it must not touch the repository. Give one task for each brief. A task
is one module or one handler group with its tests.

Size of a task: plan each brief so that the writer stays below about 150k tokens of context. Split a change of a large
file (for example `engine/src/nx/gpu/vk/buffer.c`) into consecutive briefs, for example the index, then the rules that
use it, then the tests. Each part must compile and keep the behavior correct by itself, or the brief says what is not
complete. Each part is a new session in the same worktree, with a delta patch (section 5b), after the worker before it
settled. Name the functions and line ranges to read in each brief. Do the disassembly that a task needs before the
brief (game explorer), and give its results as facts. Reason: two writers on `buffer.c` reached 336k and 366k tokens
(2026-12-15).

The brief must contain these items:

1. The task in 1 to 3 sentences, and the design text to follow (the file and the numbers of the decisions). The caller
   writes the decisions that the design leaves open, for example the lock order, the thread that runs the code, who owns
   each object and which function ends its life. The agent does not decide them.
2. The place to work: an Orca worktree that the caller makes (`orca worktree create --name <task> --no-parent
   --base-branch origin/main --json`), at the absolute path in the brief. For a short job, a detached scratchpad
   worktree (`git worktree add --detach`). The worktree is at the base commit that the brief names. The agent does not
   edit the files of the working folder. The caller names the files that the agent can change and the files that it
   must not change. If the task needs another file, the agent does not change it: it writes the reason in the report.
3. The rules: `AGENTS.md` section "Code" (one job for each function, named constants, errors keep their context,
   comments of 4 lines at most, English), the SPDX line and the copyright line in a new file, the line ends of the file
   (many files are CRLF: keep them), and the rule of the user: the host owns the objects, no compatibility word goes into
   the memory of the game, and an unknown part stops with a log line. No faked success. No delay, no retry and no special
   case that has no cause.
4. The existing code to use: the names of the functions, the types and the handlers that the new code calls or follows
   (with the file and the line). The agent reads them before it writes. It does not invent a function that does not exist:
   it searches for it, and if it is missing it writes the question in the report.
5. The tests: a host test for each part that has no side effect, in the style of the test files of the project. The
   agent builds and runs `ctest` only if the caller allows it in the brief, with the commands of `.agents/WORK_PLAN.md`
   ("How to work"; the MSYS2 CLANG64 shell only). Otherwise it only writes the patch and says that nothing was built.
   The brief also says whether the agent can run a standalone host test script (not the engine build, not `ctest`) to
   check a new test. The official verification stays with the code debugger.
6. The result: one patch file `<scratchpad>/patches/<name>-<n>.patch` (first submission: the full change against the
   base commit; follow-up: the change against the last submitted state, see "Follow-up work"), and a report of at most
   20 lines: what is done, what is left out and why, the open questions, the tests added, and
   what was built or run (nothing, when nothing was).
7. The limits: do not edit the repository, do not commit, do not push, do not start the game, do not copy extracted game
   files into the patch or the report.

## Items of the brief: handler writer

Use it only after the table of the library analyst is accepted. The agent writes code, so it must not touch the
repository. The brief must contain these items:

1. The accepted table (the path of its file) and the names of the functions to implement.
2. The place to work: a copy of the files `gpu/nvn_native.c`, `gpu/nvn_params.c`, `gpu/nvn_params.h` and the test
   `tests/nvn_params.c` in the scratchpad, or a new worktree that the caller makes. The agent does not edit the files of
   the working folder.
3. The rules: `AGENTS.md` section "Code", the pattern of the handlers in `gpu/nvn_native.c` (the lock, the record in the
   side table, the entry in `native_procs`), no change of `c->pc` or x30 in a handler (`native_call` does it), a named
   constant for each value from the table, and a pure function in `gpu/nvn_params.c` with a test for each part that has no
   side effect. A handler follows its row. If a row is unclear, the agent does not guess: it writes the question in the
   report and leaves the handler out.
4. The task: write the handlers, the table entries and the tests. Build with the commands of `.agents/WORK_PLAN.md`
   ("How to work") only if the caller allows it in the brief. Otherwise the agent only writes the patch.
5. The result: one patch file `<scratchpad>/patches/<name>-<n>.patch` (first submission: the full change against the
   base commit; follow-up: the change against the last submitted state, see "Follow-up work"), and a report of at most
   15 lines: the functions done, the functions left out and why, and the tests added.
6. The limits: do not edit the repository, do not commit, do not push, do not start the game, do not copy extracted game
   files into the patch or the report.

## Fixed text (section 5)

## 5. Code writer and handler writer

Before the start, make an Orca worktree: `orca worktree create --name <task> --no-parent --base-branch origin/main
--json` from the main folder (fetch `origin/main` first). The brief names the `path` of the result. For a short job, use
a detached scratchpad worktree: `git worktree add --detach <S>/wt-<name> origin/main`. Remove the worktree after the
patch (Orca: `orca worktree rm --worktree <selector> --force`; scratchpad: `git worktree remove --force` and
`git worktree prune`).

```markdown
## Task

<1 to 3 sentences. Name what is NOT part of the task.>

## Place to work

Work only in the worktree `<worktree path>`. Do not edit `D:/.Developments/nxaevora/project-main`.
Files you can change (below `engine/`): <files, and the functions if the change must stay small>.
If the task needs another file, do not change it: write the reason in the report.
Line ends: <file> has CRLF, <file> has LF. Keep them.
Allowed paths outside the worktree: `C:/msys64/clang64/bin`, `C:/msys64/tmp`, `<S>/analysis/<name>/` and
`<S>/mock-ui`. Use absolute paths. Put each helper script and log in `<S>/analysis/<name>/`. If a step needs another
path, do not ask for permission: write the need in the report and continue with the other steps.
<Do not build and do not run ctest. Say in the report that nothing was built.>
<You can run the standalone host test script `<path>` to check the new test. / Do not run a standalone test script.>

## Decisions of the caller (do not change them)

1. <Lock and lock order, thread, owner and end of life of each object, types and signatures.>

## Facts (checked by the caller in the disassembly)

- <Address: arguments, fields with offset and size, formulas, checks of the library.>

## Existing code to use

<Function, type and helper names with file and line.> Read them before you write. Do not invent a function: search for
it, and if it is missing, write the question in the report.

## How to read

1. Find a place with `git grep -n <word> -- <path>` first. Then read only the line range that you need. Read a whole
   file only when it is shorter than 300 lines or when you change most of it.
2. Read a file again only when it changed after your last read (your edit or an applied patch), or for a fact that you
   did not read before. Before an edit, use the lines that you already read.
3. Read a log or a long command output only with `Select-String -Pattern <word>` or `Get-Content -Tail <n>`. Do not
   read a full log.
4. In the report, add the list "Files read": one line for each file, with the line ranges that you read. The list does
   not count in the line limit of the report.

## Tests (in `<test file>`, style of the file)

- <Cases.>
- Write each expected value from the facts above or from an independent reference in the test, not from the code
  under test. For a bit field, compute the expected word from the register layout and write the derivation in a comment
  of at most 2 lines. Write float constants and masks exactly as the facts give them.
- Do not copy game data.

## Rules

`AGENTS.md` section "Code": one job for each function, named constants for each limit and size, errors keep their
context, comments of at most 4 lines, English. A new file starts with the SPDX line and the copyright line of the
project. The host owns the objects: no word is added to the memory of the game. A refused call writes one log line with
the reason and changes nothing: no faked success. No delay, no retry, no special case without a cause. Check every
divisor for zero and every pointer for NULL. In a handler, do not change `c->pc` or x30 (`native_call` does it).
If a fact is unclear, do not guess: write the question in the report and leave that part out.

## Result

One patch file `<S>/patches/<name>-<n>.patch`, the full change against the base commit `<base>`:
`python C:/msys64/tmp/patch-state.py snapshot <worktree> <base> <patch path>` (not a PowerShell redirect: it gives
UTF-16). Write the
report to
`<S>/reports/<name>-<n>.md`, at most 20 lines: what is done, what is left out and why, the open questions, the tests
added, and what was built or run (nothing, when nothing was).

Limits: do not edit the repository outside the worktree, do not commit, do not push, do not start the game, do not copy
extracted game files into the patch or the report.
```

## Fixed text (section 5b)

### 5b. Follow-up to a writer (short new session)

Use it for a small follow-up (skill `orca-agents`, "Follow-up work"). Start it only after the worker before it on the
worktree settled. Use sections 1 and 1c and this block, not the full section 5.

```markdown
## Task

<1 to 3 sentences: what to change, why, and the expected result.>

## State

- Worktree: `<S>/wt-<name>`. It has uncommitted changes: `HEAD` (`<commit>`) is the base, not the last submitted state.
- Last submitted state: base `<commit>` plus `<patch files in sequence>`. <Other changes in the worktree, or "none".>
- Keep these existing changes: <files, or "all other changes of the worktree">. Do not reset, stash, clean or revert.

## Change

- `<path>:<line>` (<function>): <what to change>. Reason: <fact, with evidence path:line or report path>.
Files you can change: <files>. If the change needs another file, do not change it: write the reason in the report.
Line ends: <file> has <CRLF | LF>. Keep them.

## How to read

Use the lines that this brief names. Find other places with `git grep -n` and read only line ranges of at most 200
lines. Read a whole file only when it is shorter than 300 lines. Read a file again
only after it changed. Read a log only with `Select-String` or `Get-Content -Tail`. In the report, add the list "Files
read" (each file with its line ranges, not counted in the line limit).

## Done when

<The expected result, for example: the test `<name>` expects <value> from <fact>.> Do not build and do not run ctest.

## Result

Shell: PowerShell 5.1. Patch: `python C:/msys64/tmp/patch-state.py delta <worktree> <base> <earlier patches in
sequence> <S>/patches/<name>-<n>.patch` (the change against the last submitted state only). Report
`<S>/reports/<name>-<n>.md`, at most 10 lines: the changed places (path:line), what was not done and why, and that
nothing was built.

Limits: do not edit outside the worktree, do not commit, do not push, do not start the game, do not copy extracted game
files. When the report and the patch are written, send `worker_done` with the path of the report and one line of
result.
```
