---
name: orca-agents
description: Required before the start of a helper agent in Orca and before a follow-up to one. Roles - investigator, analyser, game explorer, library analyst, handler writer, code writer, code debugger, code reviewer, docs writer. Use it also when the user asks for a second opinion on a change.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Orca agents

Each agent is an Orca orchestration worker. This file has what each start needs. Read a file of `details/` only when
the table "Details" names it for your action.

## Agents

| Role | Agent id and model | Job |
|---|---|---|
| analyser | `opencode` | One analysis question on code, logs or docs |
| investigator | `opencode` | A survey over many parts, as a structured report |
| game explorer | `opencode` | What a game or SDK function does and expects |
| library analyst | `opencode` | A table for 10 to 15 NVN library functions |
| handler writer | `opencode` | Host handlers and tests for an accepted table, as a patch |
| code writer | `opencode` | Host code and tests of one task of a written design, as a patch |
| code reviewer | `antigravity`, `gemini-4-neon-medium` | Review of generated code |
| code debugger | `antigravity`, `gemini-4-hydrogen-medium` | Verification of a patch, build and test fixes |
| docs writer | `antigravity`, `gemini-4-hydrogen-low` | Markdown docs in git, as a patch |

The model of `opencode` is `opencode-go/deepseek-v4.1-flash#high`, except for the analyser and the game explorer:
they use `opendesign/deepseek-v4.1-flash#high` (user, 2026-12-17). The suffix `#high` selects the effort (user,
2026-12-16): always pass it. Do not pass `--effort`: Orca refuses it. If `#high` is not accepted on `opendesign`,
tell the user and do not start the worker with another model.

## Rules

- **Maximum 4 agents at the same time**, for all sessions together: at most 1 code debugger, at most 2 writers (code
  writer, handler writer) and at most 2 read-only agents (analyser, investigator, game explorer, code reviewer). The
  docs writer does not count. Count the workers that did not settle before each start:
  `orca orchestration worker-list --json | python -c "import sys,json;[print(w['dispatchId'],w['state'],w.get('outcome','-'),w.get('agent','-'),w['workspace'].split('::')[-1]) for w in json.load(sys.stdin)['result']['workers'] if w.get('liveness')!='exited']"`.
  If the limit is full, end your turn and wait for a report.
- **No polling.** No timer, no watch script, no loop of `orca orchestration check` (it takes the mail, and Orca cannot
  wake you). Do not type into the terminal of a worker.
- **One worktree, one agent.** Start the next agent on a worktree only after the worker before it settled.
- **Patch or report only.** No agent edits the repository, commits, pushes or starts the game. Writers and the code
  debugger work in their worktree and give a patch file.
- **No game data** in a report: only addresses, symbol names and short disassembly. Copy `.agents/brief-template.md`,
  section 1c, into each brief of the roles that it names.
- **Short reports.** Put this at the top of each brief: the report is short and exact, with no introduction, summary,
  praise or repeated text. At most 5 lines for each item. Only verified facts. Write "no findings" when there are none.

## Start

1. Load the guide one time in a session: `orca skills get orchestration`.
2. Write the brief in ASD-STE100: read `briefs/common.md` and the file of the role in `briefs/`, and fill only the
   fields of the task. The report path is `<S>/reports/<name>-<n>.md`.
3. For a new unit or a parallel task, fetch `origin/main` and make a worktree from the main folder:
   `orca worktree create --name <task> --no-parent --base-branch origin/main --json`. Use `--worktree current` only for
   a read-only `opencode` agent that reads the logs or `game/`, or for a scratchpad worktree that the brief names.
4. Start the worker. This line is for the `opencode` roles. The other roles have their own line and steps in `details/`:

   ```text
   orca orchestration worker-start --spec-file <brief path> --task-title "<role>: <task>" --worktree path:<worktree path> --agent opencode --model 'opencode-go/deepseek-v4.1-flash#high' --json
   (analyser and game explorer: --model 'opendesign/deepseek-v4.1-flash#high')
   ```

5. Keep the `dispatch_id`, the `task_id` and the `run_id`. If the receipt has `next`, follow it. If the start fails, do
   not run it again and do not start a second worker for the same brief: read `details/troubleshooting.md`.
6. End your turn. Do no work that depends on the result.

## Wait

Orca wakes you for these events:
- `worker_done`: read the report file. The message is not the result. Then do `details/after-report.md`.
- `question`: `orca orchestration reply --id <message_id> --body "<answer>"` when the brief or the rules of the user
  give the answer. If not, ask the user first.
- `escalation`, `exited` or `lost`: read `details/troubleshooting.md`.

## Details

| Before this action | Read |
|---|---|
| Start of a code reviewer ("Antigravity worker: code reviewer") | `details/code-reviewer.md` |
| Start of a code debugger ("Antigravity worker: code debugger") | `details/code-debugger.md` |
| Start of a docs writer ("Antigravity worker: docs writer") | `details/docs-writer.md` |
| A follow-up, a delta patch, the removal of a worktree ("Follow-up work"), or shell commands in a brief ("Reading and shell") | `details/follow-up.md` |
| Use of a report or a patch, `Co-Authored-By` lines ("After the report") | `details/after-report.md` |
| A failed start, a stopped worker, a permission prompt, the effort setting ("Notes") | `details/troubleshooting.md` |
