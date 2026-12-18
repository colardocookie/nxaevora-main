<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief: investigator

Read `common.md` first. This file gives the items that the brief must contain, then the fixed text to copy.

## Items of the brief: investigator

Use it for a survey that is too large for the analyser: many files, folders and kinds of parts, with no single question
(for example the inventory of phase 7: every user of the decryption, the keys and the NSP, XCI and NCA readers). The
brief must contain these items:

1. The subject in 1 to 3 sentences, and the decision that the caller will make with the result.
2. The scope: the list of areas to search (code folders, tests, CMake, CI, docs, skills, `game/` layout) with the paths,
   the search words to start with, and the parts that are out of scope. The facts that the caller already knows.
3. The tools: the same as the analyser. The agent does not build and does not run `cmake` or `ctest`. Disassembly of the
   game: `.agents/brief-template.md`, section 1c.
4. The task: for each area, list every item that the subject touches, with `path:line`, a short description (what it
   does with the subject) and the links to other items (calls, settings, tests that cover it). Tell which items have no
   other user. Separate what the code shows from a guess.
5. The format of the report: one section for each area, one line for each item (at most 3 lines). Then a short list of
   the links between areas, then the open questions. The report can be long, but each item is short. Write "none found"
   for an area with no items, and tell which search words you used.
6. The limits: the same as the analyser. Write the report to `<report path>`.

## Fixed text (section 7)

## 7. Investigator

```markdown
## Subject

<1 to 3 sentences. The decision that the caller will make with the result.>

## Scope

Repository: `D:/.Developments/nxaevora/project-main`. Areas to search (one report section for each):
- <area>: <paths>
Search words to start with: <words>. Add the words that you find on the way.

Facts already checked (do not check again):
- <fact, with file:line>

Out of scope: <parts>.

## Tools

`git grep`, `git log`, reading files, the notes in `docs/`. Do not build, do not run `cmake` or `ctest` (in Git Bash
they damage the CMake cache), do not run a script that writes into the repository. Game disassembly: see "Disassembly"
in this brief.

## Task

For each area, list every item that the subject touches: `path:line`, what it does with the subject, and its links to
other items (callers, settings, tests that cover it). Tell which items have no other user. Mark a guess with "GUESS".

## Format of the report

1. One section for each area, one line for each item (at most 3 lines). "None found" for an empty area, with the
   search words used.
2. Links between areas, one line each.
3. Open questions, at most 3 lines each.

## Limits

Read-only: do not edit any file in the repository, do not commit, do not push, do not build, do not start the game. Do
not copy extracted game files or keys into the report. Write the report to `<S>/reports/<name>-<n>.md`.
```
