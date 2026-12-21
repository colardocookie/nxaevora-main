---
name: session-handoff
description: Use only when the user tells you to prepare a new session, or when the context reaches 300k tokens. Not at a step end. Write the task file and stop the session.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Session handoff

This skill does the session end of `AGENTS.md`, "Work plan". The 300k limit and the update rules are in that section.
This skill gives the steps only.

## When to use

Use this skill only in these 2 cases (user, 2026-12-16). Write `session-handoff` before you start it.
- The user tells you to prepare a new session.
- The context reaches 300k tokens.
Do not use it at a step end (a), (b) or (c): update the task file and continue in the same session.
Do not start it or propose it for a different cause.

Use it before the status answer to the user. Write the handoff from the task file and the reports that you read
again, not from memory.

## Steps

1. Find the task file of this session: `.agents/tasks/<task>.md` (`WORK_PLAN.md`, "Current tasks"). The
   orchestrator edits it directly. Edit only this task file.
2. Update these parts of the task file. Replace old text, so that each result is in one place:
   - **State**: branch, base commit, worktree, patch files (absolute paths), and the state that each verification
     checked.
   - **Decisions**: each new decision of the user or of the orchestrator, with the date.
   - **Agent runs**: append one line for each run of this session to `.agents/tasks/history/<task>-log.md`: role,
     worker id or task id, brief path, report path, result. The task file names only the runs that the next step
     needs.
   - **Next**: the first action of the next session, as one step.
   - **Open questions**: each question for the user and each open point, one line each.
3. Move the facts of the task file that the next steps do not need (finished steps, old "Next" text) to the end of
   `.agents/tasks/history/<task>-log.md`. The task file stays below 6 KB (`wc -c`).
4. If this session is the coordinator and the step gave a stop, a changed premise or decision, a verification result or
   a failure, update `WORK_PLAN.md` one time. A parallel session does not edit the shared parts: it writes a "Shared
   change request" in its task file and tells the user.
5. If this session is `orca coordinator`, it keeps the board status `active` across the step sessions of one task. At the end of the task, or when the user stops the work, it sets `paused` or `idle` (`AGENTS.md`, "Shared board"). An opencode session does not set the board status.
6. Give the user a status answer in Japanese, then write "新しいセッションで続けてください". Stop.

## Completion criterion

A new session that reads only `AGENTS.md`, `WORK_PLAN.md` and the task file can do the "Next" step, and the task file
is below 6 KB. Check that each
path, id and commit that the next step needs is in the task file, and that no line refers to this conversation.

## How to write

- Write facts and pointers: paths, ids, commits, `path:line`. Write the result of a run, not how the session found it.

## Prohibited

- A summary of the conversation. Write the state, not the history.
- A read of `OLD-WORK_PLAN.md`. A move to it occurs only at the end of a task (`AGENTS.md`, "Work plan").
- The start of the next step after the handoff, also when the next step looks small.
- An edit of the task file of a task that this session did not work on in the step.
- An edit of the shared parts of `WORK_PLAN.md` when this session is not the coordinator.
