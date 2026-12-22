<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Brief template for the Orca agents

Use this file to write a brief for an agent of the skill `orca-agents`. The fixed text and the items of each
brief are in `.agents/skills/orca-agents/briefs/`: read `common.md` and the file of the role only.

How to use:

1. Copy the common header (section 1) and the block of the role (section 3, 4, 5, 5b, 6, 7 or 10). For the analyser, the
   investigator and the game explorer, also copy section 1a. For each task on the game, also copy section 1b
   (`AGENTS.md`, "Shared board", "Board first"). For the investigator, the analyser, the game explorer, the library
   analyst, the code writer, the handler writer, the code debugger and the designer, also copy section 1c.
2. Replace each `<...>` field. Delete a line that does not apply. Do not change the fixed text without a reason.
3. Write the brief to `<S>/reports/brief-<name>.md` and start the worker with `--spec-file <that path>` (skill
   `orca-agents`, "Start"). The brief is the whole task: the worker sees no other text.
   Put this line at the end of the brief: "When the report (and the patch) is written, send `worker_done` with the
   path of the report and one line of result."
4. Use the values of section 2. Write full absolute paths in the brief. The agent does not know `<S>`.

Good examples of complete briefs: `<S>/reports/brief-6a.md`, `brief-6b.md`, `brief-5-writer.md` (code writer),
`brief-analyser-4.md` (analyser), `brief-lod-explorer-3.md` (game explorer).

## Where each section is now

- Sections 1, 1a, 1b, 1c, 2 and 8: `briefs/common.md`.
- Section 3 (analyser): `briefs/analyser.md`.
- Section 4 (game explorer): `briefs/game-explorer.md`.
- Sections 5 and 5b (code writer, handler writer, follow-up): `briefs/code-writer.md`.
- Section 5a (code debugger): `briefs/code-debugger.md`.
- Section 6 (code reviewer): `briefs/code-reviewer.md`.
- Section 7 (investigator): `briefs/investigator.md`.
- Section 9 (docs writer): `briefs/docs-writer.md`.
- Section 10 (designer): `briefs/designer.md`.
- Library analyst (items only): `briefs/library-analyst.md`.
