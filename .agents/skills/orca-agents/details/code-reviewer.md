<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Code reviewer

Part of the skill `orca-agents`. "Rules", "Start" and "Wait" are in `SKILL.md`.

## Antigravity worker: code reviewer

The code reviewer is Gemini 4 Neon with effort medium on Google Antigravity (`agy`), as an Orca worker. It counts as
a read-only agent of the limit (see "Rules").

Steps:
1. Make a new Orca worktree for each review: `orca worktree create --name review-<task> --no-parent --base-branch
   origin/main --json`. Check out the commit to review in it, detached.
2. Copy `AGENTS.md` from the main folder to `.agents/tasks/project-rules.md` in the worktree (make the folder). Git
   ignores it, and the brief tells the reviewer to read it. Do not copy it as `AGENTS.md`: `agy` loads that name and
   takes the role of the orchestrator.
3. Start the worker, then end the turn. `worker_done` wakes you:
   `orca orchestration worker-start --spec-file <brief path> --task-title "code reviewer: <task>" --worktree
   path:<worktree path> --agent antigravity --model gemini-4-neon-medium --json`. The model ID sets the effort.
4. After the report, remove the worktree: `orca worktree rm --worktree <selector> --force`.

Use only an Orca worktree. `agy` loads `GEMINI.md` and `AGENTS.md` from its working folder up to the repository root,
and the main folder has the `AGENTS.md` of the orchestrator. An Orca worktree has no `AGENTS.md`, because git
ignores it. `agy usage` shows the quota.
