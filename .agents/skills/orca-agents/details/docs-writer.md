<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Docs writer

Part of the skill `orca-agents`. "Rules", "Start" and "Wait" are in `SKILL.md`.

## Antigravity worker: docs writer

The docs writer is Gemini 4 Hydrogen with effort low on Google Antigravity (`agy`), as an Orca worker (user
2026-12-17, before: Claude Haiku 5.5). It does not count in the limit of "Rules". Not tried in a run yet: at the first
run, check the patch, the report and the `worker_done` closely.

Scope: the Markdown docs in git (`docs/`, `README.md`, `ROADMAP.md`, `CONTRIBUTING.md`, `engine/docs/`). It reads code
only to check a fact that it writes. A fact that needs an investigation is an open question in its report (the
analyser or the investigator finds it). Code, code comments, `CLAUDE.md` and `.agents/` are not its work.

Steps:
1. Make a new Orca worktree for each run: `orca worktree create --name docs-<task> --no-parent --base-branch
   origin/main --json`. Check out the base in it, detached, and apply the patches that the docs change needs, in
   sequence. Use only an Orca worktree: it has no `CLAUDE.md` or `AGENTS.md`, because git ignores them. It has the public part of `.agents/`.
2. Never start it with `--worktree current`: `agy` loads the `AGENTS.md` of the main folder
   (`details/code-reviewer.md`). Do not copy `CLAUDE.md` or `AGENTS.md` into the worktree. The brief gives the text
   rules (`briefs/docs-writer.md`).
3. Start the worker (one line, from the main folder), then end the turn. `worker_done` wakes you:
   `orca orchestration worker-start --spec-file <brief path> --task-title "docs writer: <task>" --worktree
   path:<worktree path> --agent antigravity --model gemini-4-hydrogen-low --json`. The model ID sets the effort.
4. Follow-up: start a new worker with a short brief that names the base commit, the last patch and the change (see
   `details/follow-up.md`).
5. Check the patch as `details/after-report.md` says. A docs-only patch needs no build. A docs change with an effect on a
   build or a run (build steps, setting examples, scripts) gets the checks that Opus names.
6. Remove the worktree after the patch is applied: `orca worktree rm --worktree <selector> --force`.

Read each docs patch line by line: one run changed a true statement about the future launcher. If a worker stops at a prompt or writes no patch, tell the user.

The brief uses `briefs/docs-writer.md` section 9 and ends with the `worker_done` line.
