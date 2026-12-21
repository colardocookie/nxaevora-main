<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: code debugger

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: code debugger

Use it for each writer patch and each fix of review findings (`AGENTS.md`, "Verification"). The debugger works in the
writer's worktree after the writer ended, or in a new one with the patch applied. It builds and tests there
only with `C:/msys64/tmp/wt-build.sh` (MSYS2 CLANG64 shell, its own `build/default` in the worktree, a CPM cache copy on
C:) and runs the mutants with `C:/msys64/tmp/mutant-run.py`. The brief uses `.agents/brief-template.md` section 5a and
must contain these items:

1. The goal of the patch in 1 to 3 sentences, and the decisions of the caller that the fixes must keep (from the
   writer's brief).
2. The target tests (ctest regex), the mutant spec file, and the failure that the orchestrator saw, if any (command, test name,
   the failing lines).
3. The loop: build, target tests, mutants, full `ctest`, each stage only after the stage before it passed. Find the
   cause of the first failure (what the code or the test expects, what it gets instead), fix it, then run again from
   the build. Continue until all stages pass. Stop and report
   when a fix needs a design decision, when the same failure stays after 3 fixes, or when a fix needs a file outside
   the list of the brief.
4. The rules: do not weaken, delete or skip an assertion or a test, and do not make a check accept both results. Fix
   a test only when the test is wrong for the new design (for example a step that counts a removed menu entry), and
   write the expected value from the design, not from the code. No delay, no retry and no special case without a cause.
   Keep the line ends.
5. The result: two patch files (the full change against the base commit, and the changes of the debugger against the
   state that it received, see "Follow-up work") and a report that names the verified state and gives, for each
   failure:
   the cause (path:line), the changed places, and the test result after the fix. At the end: the commands, the counts
   of tests and mutants with their results, the log paths, and the points not checked.
6. The limits: do not edit the repository outside the worktree, do not commit, do not push, do not start the game.

## Fixed text (section 5a)

### 5a. Code debugger (verify a patch, fix build and test failures)

Use section 5 with these changes. Agent: code debugger (Orca worker, `antigravity`, `gemini-4-hydrogen-medium`;
skill `orca-agents`, "Antigravity worker: code debugger"). Keep the `worker_done` line of section 5, and add "Do not run
`git commit` or `git push`." to the limits. Rule: `AGENTS.md`,
"Verification". Replace the line "<Do not build and do not run ctest. ...>" of section 5
with: "Build and test only in the worktree, only with the shared scripts (from PowerShell):
`$env:MSYSTEM='CLANG64'; $env:CHERE_INVOKING='1'; & C:/msys64/usr/bin/bash.exe -l /tmp/wt-build.sh <worktree>
['<ctest regex>']` (build,
then the full `ctest` or the selected tests) and `python C:/msys64/tmp/mutant-run.py <worktree> <spec file>` (the
mutants). The first run configures the worktree's own `build/default` (long). Run one script at a time. Do not run
`cmake` or `ctest` in another way, and never in `D:/.Developments/nxaevora/project-main`. No other agent works in this
worktree."
Add a section `## Tools` before the section `## Tests` of section 5: "Find the cause of a failure before you fix it.
Build and test only with the shared scripts. No debug line stays in the patch, and the game does not run."
Keep the `## How to read` block of section 5. The logs of `wt-build.sh` and `mutant-run.py` are long: read them only
with its item 3 (for example `Select-String -Pattern 'error|FAILED|RESULT'`).
Target tests of a mutant: name only tests that pass at the base on this host. `ldn_lan` and `ldn_service` fail at the
base on this host (network state): keep them out of the target tests and the mutant spec.

```markdown
## Failure

Test or symptom: <test name, command, shell, build preset>. Output: <the failing lines only>.
Facts found by the caller: <fact, with path:line>. Changes already tried by the caller: <diff or "none">, result:
<test result>. Do not try these changes again.

## Task

State to verify: base `<commit>`, patches `<files in sequence>`, worktree `<path>` (<the patches are applied | apply
them first>). For a follow-up fix, verify the new delta on top of that state. Target tests: `<ctest regex>`. Mutant
spec: `<spec file>`. Run the stages in this sequence: build, target tests,
mutants, full `ctest`. A stage starts only after the stage before it passed. Zero selected tests is a failure. For the
first failure, find the cause (what the code or the test expects, what it gets instead), fix it, then run again from the
build. Repeat until all stages pass. A surviving mutant is a result to report, not a failure to fix. A target test
that fails also at the base on this host (for example `ldn_lan`, `ldn_service`) is a host failure: report it as a host
failure, not as an INVALID mutant, and do not fix it. Stop and report
when a fix
needs a design decision, when the same failure stays after 3 fixes, or when a fix needs a file outside the list above.
Do not weaken, delete or skip an assertion or a test, and do not make a check accept both results. Fix a test only when
it is wrong for the new design, with the expected value from the design.

## Format of the report

1. Cause: the mechanism and the evidence (path:line).
2. Changed places: path:line, one line each.
3. Commands run, for each loop: the command, the count of tests run, passed and failed (names of failed tests).
4. Mutants: name and KILLED, SURVIVED or INVALID (with the reason), the restore check, the last `RESULT` lines and the
   log paths.
5. Not checked: the points that you did not verify, and why.
Result: `<S>/patches/<name>-<n>.patch`, the full change against the base (`patch-state.py snapshot`),
`<S>/patches/<name>-<n>-delta.patch`, your changes against the state that you received (`patch-state.py delta
<worktree> <base> <received patches in sequence> <out>`), and the report `<S>/reports/<name>-<n>.md`. The report
names the base commit and the patches of the verified state.
```

## Mutant Notes

- Mutants: the orchestrator names each mutant (file, unique old text, new text, target test). The code debugger runs them with
  `C:/msys64/tmp/mutant-run.py` (it keeps the line ends, restores and checks each file, and counts a build failure or
  zero tests as invalid, not as killed). `mutant-run.py` runs ctest tests only: for a Python change in `tools/`, the debugger runs each mutant by hand (sha256 before, replace once with a bytes script, `python -B -m unittest discover -s tools -p "test_*.py"` with `PYTHONDONTWRITEBYTECODE=1`, restore, compare the sha256). Without `-B`, a stale `__pycache__` can give a wrong result.
- Mutant spec text: write a line break in "old" and "new" as `\n` only, also for a CRLF file. `mutant-run.py` changes each `\n` to the line end of the file, so `\r\n` becomes CR CR LF and gives `matches=0` (INVALID). A mutant must keep each parameter used: for example `if (menu_open)` to `if (true)` leaves `menu_open` unused, and `-Werror` stops the build (INVALID).
- The mutant script builds again after it restores the files, so the exe of the debugger's worktree has the restored
  code. Check the times before a copy.
