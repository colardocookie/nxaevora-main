<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: docs writer

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Fixed text (section 9)

## 9. Docs writer

Before the start, make a new Orca worktree and start the worker (skill `orca-agents`, "Antigravity worker: docs writer").

```markdown
# Brief: docs writer, <task name>

Report rule: the report is short and exact. No introduction, no summary, no praise, no repeated text. Each item has at
most 5 lines. Report only what you verified. Keep facts and guesses apart (mark a guess with "GUESS"). Use ASD-STE100
for the report. The docs themselves use the style below, not ASD-STE100.

## Task

<1 to 3 sentences. Name what is NOT part of the task.>

## Place to work

Work only in the Orca worktree `<worktree path>` (base `<base>`). Do not edit `D:/.Developments/nxaevora/project-main`.
Files you can change: <files>. If the task needs another file, do not change it: write the reason in the report.
Line ends: <file> has CRLF. Keep them, and write new files with the line ends of the folder.
Use absolute paths. Do not commit and do not push.
Allowed paths outside the worktree: `C:/msys64/tmp`, `<S>/analysis/<name>/`, `<S>/patches/`, `<S>/reports/`. If a
step needs another path, do not ask for permission: write the need in the report and continue.
Shell: PowerShell 5.1. It has no `&&`: use `;` and `if ($?) { ... }`. Run Python as `python <script>`.

## Decisions of the caller (do not change them)

1. <File layout, section order, what moves where.>

## Facts and sources

<Reports, commits and code places that hold the facts.> Read code only to check a fact that you write. A fact that
needs an investigation: write it as an open question.

## Style

- Plain English in full sentences. One fact in each sentence where you can. Lists where the text lists items.
- Write each fact in one place. Other places link to it.
- No telegraphic style: keep the articles, write no `=` or `/` in place of words.
- `README.md`, `ROADMAP.md` and `CONTRIBUTING.md` (rule of the user): no em dash between clauses, no
  semicolon between sentences, no spaced hyphen as a dash, no rule-of-three flourishes.
- A word count is a guide, not a limit.
- A new file outside `engine/` starts with the SPDX line and the copyright line, in the form of the other files of its
  folder.

## Checks before the patch

- Fact check: each backtick token and each number of the old text is in the new text, except the parts that the
  decisions remove. Use a script in `<S>/analysis/<name>/`. List each removed token with the reason.
- `python tools/check_spdx.py` and `python tools/check_game_data.py` pass.
- Each relative link and each named path exists (`git ls-files`).

## Result

One patch file `<S>/patches/<name>-<n>.patch`, the full change against `<base>`:
`python C:/msys64/tmp/patch-state.py snapshot <worktree> <base> <patch path>`. A report of at most 30 lines in
`<S>/reports/<name>-<n>.md`: the files with their word counts, the fact check result, the check results, the open
questions. Do not commit, do not push, do not start the game.

When the report and the patch are written, send `worker_done` with the path of the report and one line of result.
```

## Notes

- Docs writer: `check_spdx.py` and `check_game_data.py` stop on a deleted file that is not staged: the orchestrator runs them on a copy with the patch applied by `git apply --index`. The docs writer can drop or change facts in a rewrite: give it a token and number check of the old text.
