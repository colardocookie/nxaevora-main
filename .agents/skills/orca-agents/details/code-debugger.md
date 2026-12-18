<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Code debugger

Part of the skill `orca-agents`. "Rules", "Start" and "Wait" are in `SKILL.md`.

## Antigravity worker: code debugger

The code debugger is Gemini 4 Hydrogen with effort medium on Google Antigravity (`agy`), as an Orca worker (user
2026-12-09). It works in the Orca worktree of the patch: the writer's worktree after the writer ended, or a new Orca
worktree with the patch applied. Never start it with `--worktree current`: `agy` loads the `AGENTS.md` of the main
folder (`details/code-reviewer.md`). Do not copy `CLAUDE.md` into the worktree: the brief gives the rules.
Command (one line, from the main folder):

```text
orca orchestration worker-start --spec-file <brief path> --task-title "code debugger: <task>" --worktree path:<worktree path> --agent antigravity --model gemini-4-hydrogen-medium --json
```

The model ID sets the effort. The brief ends with the `worker_done` line. Read the full diff of the debugger and check
each cause.
First run (2026-12-10, PR #229): the worker reached `C:/msys64/tmp` and `<S>` with no permission prompt, ran a full
build and `ctest` with no time limit stop, used PowerShell 5.1 with the MSYS2 form, and sent `worker_done`.
