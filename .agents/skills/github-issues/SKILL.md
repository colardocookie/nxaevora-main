---
name: github-issues
description: Required before `gh issue create`, before the labels of an issue or a PR, and at each phase end (triage, limit, `icebox`, bugs). Gives the issue rules of the user.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# GitHub issues

A problem that the work finds and the current PR does not solve goes into a GitHub issue.
Examples: a bug outside the task, an optional improvement of a review, a missing test, a race.
- You can make such an issue without approval. Ask the user first for other kinds of issues.
- **Labels are required**: each issue and PR has at least 1 type label (`bug`,
  `enhancement`, `graphics`, `documentation`, `accessibility`, `question`), exactly 1 `size: small|medium|large` and
  exactly 1 `priority: low|medium|high`. Give them with `--label` to `gh issue create` and `gh pr create`. The
  meanings are in `CONTRIBUTING.md`, "Labels". The maintainers check the labels of a PR in the review. The workflow
  `Issue triage` adds `needs-triage` to an issue without them.
- An issue is public: English plain prose ("Text for users"). No game data, no log content, no local paths (`<S>`,
  scratchpad reports). Give the evidence as a file and function name, and the commit or PR.
- `.agents/WORK_PLAN.md`, "Open tasks", keeps only the issue number and one line. Local items (agents, skills, the
  work setup) stay in the work plan only.
- A PR that solves an issue has `Fixes #<n>` in its body.
- **Intake**. A code review turns its optional findings into one issue with a checklist, not one
  issue for each finding. Each issue gives its next action and its target: a phase of `ROADMAP.md` or the label
  `icebox`. Do not make an issue without a next action. A bug is always tracked.
- **Limit**. At most 40 open issues without `icebox`. Above the limit, a new issue is only for a
  bug or `priority: high`; every other item goes to `icebox`. As an exception to "Do not make the current task
  larger", an optional fix can stay in the current PR when it changes only files that the PR already changes, is one
  function or less, and needs no new test target or design decision. A session that makes an issue also closes or
  triages one older issue in the same step.
- **Triage**. At each phase end, close a duplicate, an issue that does not reproduce, and an issue
  that the project will not do, with a reason. The first triage of a backlog moves a low-priority item that no phase
  needs to `icebox`; age is not a condition. After that, close an issue with no next action for 30 days, or move it
  to `icebox`.
- **`icebox`**. An improvement, an idea or a small optional item that is not part of a phase. It
  does not count in the limit and its priority does not schedule it. Check it at each phase end. After 2 phases with
  no decision, close it with a reason. A bug never goes to `icebox`.
- **Bugs**. The number of open `priority: low` bugs does not grow: a new `priority: low` bug needs
  one older `priority: low` bug closed with a reason, unless it is a regression. At each phase end, close or schedule
  at least as many `priority: low` bugs as the phase opened.
- `WORK_PLAN.md`, "State", shows the open count and the `priority: high` count.

## Notes

- `icebox` list: `gh issue list --label icebox --state open`. The 40-issue limit excludes these issues. Check the list at each phase end.
