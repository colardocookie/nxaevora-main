<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: designer

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: designer

The brief must contain these items:

1. The goal of the design, in 1 to 3 sentences, and the decision that the caller will make with the result.
2. The scope: the files, functions or subsystems that the design must cover, with paths. The facts that the caller
   already knows (with `path:line`).
3. The project rules: read `.agents/tasks/project-rules.md` in the worktree first (sections "Rules" and "Code").
4. **Repository evidence (mandatory)**: every design claim must cite the actual code with `path:line` and a verbatim
   quote. Claims without code evidence will be rejected by the orchestrator. Do not design from general Vulkan, NVN
   or Switch SDK knowledge alone. Read the code first, then design.
5. The task: produce a design that states the mechanism (what the code does today, what it must do instead, and why),
   the data structures or state changes, the error handling and fallback, and the tests that prove the design.
6. The format of the report: one section for the current state (with `path:line` evidence), one for the proposed
   change (with the files and functions it touches), one for the error handling and fallback, one for the tests,
   and a list of open questions. Mark a guess with "GUESS".
7. The limits: read-only, do not edit, do not start the game, write the report to `<report path>`, then send
   `worker_done` with the path of the report and one line of result.

## Fixed text (section 10)

## 10. Designer

```markdown
## Goal

<Goal in 1 to 3 sentences. The decision that the caller will make with the result.>

## Scope

Repository: `D:/.Developments/nxaevora/project-main`. Worktree: `<Orca worktree path>`.
Files or subsystems to design for:
- <path or subsystem>: <what to design>

Facts already checked (do not check again):
- <fact, with file:line>

## Project rules

First read `.agents/tasks/project-rules.md` in the worktree (sections "Rules" and "Code" only). It is a copy of the
project rules.

## Repository evidence (mandatory)

Every design claim MUST cite the actual code: `path:line` with a verbatim quote of the relevant lines.
Claims without code evidence will be rejected by the orchestrator.
Do NOT design from general Vulkan, NVN or Switch SDK knowledge alone. Read the code first, then design.
If a claim cannot be verified in the code, mark it "GUESS" and list it under open questions.

## Task

Produce a design that states:
1. The current mechanism: what the code does today, with `path:line` evidence for each claim.
2. The proposed change: what must change, which files and functions it touches, and why.
3. Data structures or state changes: new fields, new state, lifetime rules.
4. Error handling and fallback: what happens on OOM, on invalid input, on a missing object.
5. Tests: which host tests prove the design, and what each test asserts.

## Format of the report

1. Current state: one item per fact, each with `path:line` and a verbatim quote.
2. Proposed change: one item per change, each with the files and functions it touches.
3. Error handling and fallback: one item per case.
4. Tests: one item per test, with the file and what it asserts.
5. Open questions: at most 3 lines each. Mark a guess with "GUESS".

## Limits

Read-only. Do not edit, do not commit, do not push, do not build, do not start the game. Write the report to
`<S>/reports/<name>-<n>.md`. When the report is written, send `worker_done` with the path of the report and one line
of result.
```
