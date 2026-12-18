<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Follow-up work and shell

Part of the skill `orca-agents`. "Rules", "Start" and "Wait" are in `SKILL.md`.

## Follow-up work

- Small follow-up (the place, the reason and the expected result are clear, no design decision, no open
  investigation): start a new short worker with a brief of `.agents/brief-template.md` section 5b. Do not `send` it to
  the old worker: the old worker sends its full history with each request.
- Follow-up that needs the design decisions or the open investigation of the old worker: continue that worker with
  `orca orchestration send --to dispatch:<id>` (it reopens a closed worker).
- One worktree, one agent: start the next agent on a worktree only after the worker before it settled
  (the worker count command in "Rules"). Two agents never edit the same worktree at the same time.
- A new unit or a parallel task uses an Orca-managed worktree (`orca worktree create --name <task> --no-parent
  --base-branch origin/main --json`). The code reviewer uses a new Orca worktree for each review. The docs writer uses a new Orca worktree for each run. Remove
  an Orca worktree with `orca worktree rm --worktree <selector> --force`; remove a scratchpad worktree with
  `git worktree remove --force <path>` and `git worktree prune`.
- Give the facts and the location of their evidence (`path:line`, report path). Do not give the conversation or the
  old brief in full.
- Patches (helper `C:/msys64/tmp/patch-state.py`, commands `snapshot`, `delta`, `check`, `same`):
  - The first submission is the full change against the base commit (`snapshot`).
  - A follow-up submission is the change against the last submitted state (`delta`): the base commit plus the earlier
    patches in their sequence. A worktree with uncommitted changes has `HEAD` at the base, not at the last submitted
    state.
  - The brief names the base commit, the earlier patch files in their sequence, and the worktree.
  - A receiver that needs the full change gets it from the stated base (`snapshot`, or the patches in sequence).
  - Check a patch with `check` against the base (a temporary index, no worktree change). On a worktree that has the
    change already, compare with `same`. Do not apply the same full patch again in the forward direction there.
  - Keep the existing changes: do not reset, stash or clean a worktree to make a check. The limits on commit and push
    stay.

## Reading and shell

- The shell tool of the OpenCode agents on this machine is PowerShell 5.1. Use the same form for the code debugger until its first run shows its shell. Write the
  commands of a brief in PowerShell form. MSYS2 script: `$env:MSYSTEM='CLANG64'; $env:CHERE_INVOKING='1'; &
  C:/msys64/usr/bin/bash.exe -l /tmp/<script>.sh <args>`. Do not give the Git Bash form (`MSYSTEM=... /c/msys64/...`)
  or a bare `bash` to an OpenCode agent. PowerShell 5.1 has no `&&`: use `;` and `if ($?) { ... }`.
- Use the shared scripts: `C:/msys64/tmp/wt-build.sh`, `C:/msys64/tmp/mutant-run.py`, `C:/msys64/tmp/patch-state.py`,
  `<S>/analysis/read_sdk.py`. Do not write a one-time script for a job that one of them does. Do not run the same
  check again on a state that did not change.
- Reading rules for the analyser, the investigator and the game explorer: `.agents/brief-template.md` section 1a.
