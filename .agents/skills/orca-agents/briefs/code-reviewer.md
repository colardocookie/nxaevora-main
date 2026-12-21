<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: code reviewer

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: code reviewer

The brief must contain these items:

1. The goal of the change, in 1 to 3 sentences, and the files or the commit range to review
   (for example `git diff HEAD~1` or the names of the files).
2. The project rules to check, in the copy `.agents/tasks/project-rules.md` in the worktree (read it first): section "Code" (one job for each function, named constants, errors keep
   their context, comments of 4 lines at most, English), the license line in a new file, and that no game file is staged.
3. The mechanism rule: a fix must explain why the game does what it does. Report a delay, a retry or a special case
   that has no cause.
4. The task: find faults in correctness (wrong behavior, crash, race, leak, wrong error handling), in the rules, and
   in the missing tests or scenes for the user to run. Do not report style that the rules do not cover.
5. The format of the report: one entry for each finding with the file and line, the fault, a concrete input or state
   that causes it, and a suggested fix. Put the most severe first. Write "no findings" if there are none.
6. The limits: read-only, do not edit, do not start the game, write the report to `<report path>`, then send
   `worker_done` with the path of the report and one line of result.

## Fixed text (section 6)

## 6. Code reviewer

```markdown
## Change

<Goal in 1 to 3 sentences.> Review `<git diff range or files>` in the review worktree `<Orca worktree path>`.
First read `.agents/tasks/project-rules.md` in the worktree (sections "Rules" and "Code" only). It is a copy of the project rules.

## Task

Find faults in correctness (wrong behavior, crash, race, leak, wrong error handling, lock order, lifetime), in the
project rules and in the tests (a missing test, an expected value taken from the code under test, a scene that the user
must run). Check: the section "Code" of the project rules, the SPDX line and the copyright line in a new file, no game file in the
change. A fix must tell the mechanism: report a delay, a retry or a special case without a cause. Do not report style
that the rules do not cover.

## Format of the report

Two lists. Write "no findings" for an empty list.
1. Blocking (the change must not merge with it): file:line, the fault, a concrete input or state that causes it, a
   suggested fix. The most severe first.
2. Optional (an improvement, the change can merge without it): file:line and one line.
<For a review after a fix: review only `<new diff range>` and the parts that it touches. Do not review the full
change again.>

## Limits

Read-only. Do not edit, do not commit, do not push, do not build, do not start the game. Write the report to
`<S>/reports/<name>-<n>.md`. When the report is written, send `worker_done` with the path of the report and one line
of result.
```
