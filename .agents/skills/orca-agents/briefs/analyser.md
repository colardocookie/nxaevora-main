<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: analyser

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: analyser

Use it for one analysis question that does not fit the other agents: how a value, an object or a call path goes through
the code of the project, where a setting has an effect, or which parts can cause a fault that the user saw. Give one
question for each brief. The brief must contain these items:

1. The question in 1 to 3 sentences, and the symptom or the fact that starts it (for example "1 pixel steps on all edges
   at 720p, 1440p and 2160p, not at 1080p").
2. The scope: the files, folders, functions or log files to read first (with the path), and the parts that are out of
   scope. The facts that the caller already knows, so that the agent does not find them again.
3. The tools: `git grep`, `git log`, read-only scripts in `tools/`, and the notes in `docs/`. The agent does not build,
   does not run `cmake` or `ctest` (in Git Bash they damage the CMake cache) and does not run a script that writes into
   the repository. Disassembly of the game: `.agents/brief-template.md`, section 1c. More than that is the job of the
   game explorer.
4. The task: follow the value or the path from its source to its use. For each candidate cause, tell the mechanism (what
   the code expects, what it gets instead), the evidence (file and line, a short quote of the code), and how the caller
   can check it (a log line, a setting, a screenshot). Separate what the code shows from a guess. Do not suggest a delay,
   a retry or a special case as a fix.
5. The format of the report: the candidates first, the most probable first, each with at most 5 lines. Then the facts
   checked and rejected (one line each), then the open questions (at most 3 lines each). Write "no findings" if there are
   none.
6. The limits: read-only, do not edit, do not commit, do not start the game, do not copy extracted game files into the
   report (addresses, symbol names and short disassembly are allowed), write the report to `<report path>`.

## Fixed text (section 3)

## 3. Analyser

```markdown
## Question

<1 to 3 sentences. The symptom or the fact that starts the question.>

## Scope

Repository: `D:/.Developments/nxaevora/project-main`. Code: <files, folders and functions to read first, with path>.

Facts already checked (do not check again):
- <fact, with file:line>

Out of scope: <parts>.

## Tools

`git grep`, `git log`, reading files, `grep` on the logs, the notes in `docs/`. Read a log with `grep`, `head` or
`tail` only (the logs are large), and use `grep -v "host handler for"`. Do not build, do not run `cmake` or `ctest` (in
Git Bash they damage the CMake cache), do not run a script that writes into the repository. Game disassembly: see
"Disassembly" in this brief.

## Task

1. <Follow the value or the path from its source to its use.>
2. For each candidate cause, tell the mechanism (what the code expects, what it gets instead), the evidence (file:line,
   short quote) and how the caller can check it (a log line, a setting). Do not suggest a delay, a retry or a special
   case as a fix.

## Format of the report

1. Candidates, the most probable first, at most 5 lines each.
2. Facts checked and rejected, one line each.
3. Open questions, at most 3 lines each.

## Limits

Read-only: do not edit any file in the repository, do not commit, do not push, do not build, do not start the game. Do
not copy extracted game files into the report (addresses, symbol names and short disassembly are allowed). Write the
report to `<S>/reports/<name>-<n>.md`.
```
