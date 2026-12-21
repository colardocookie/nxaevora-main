---
name: role-router
description: Choose the role and write the brief before the orchestrator starts a helper agent.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Role router

The roles are in `AGENTS.md`, "Roles". The limits of a small search and the edits of the agent files are in `AGENTS.md`,
"This orchestrator", "Small searches and agent files". The agent table and the start steps are in the skill `orca-agents`,
"Agents" and "Start". This skill gives the selection and the brief only.

## Steps

1. Write the work in one line: the question or the change, and the output (answer, report, patch or verification).
2. Use the table. Take the first row that fits.

   | Work | Role |
   |---|---|
   | One question in at most 3 files or areas: definitions, callers, tests, error lines, rename remains, a named official document | small search: no agent, no brief (`AGENTS.md`, "Small searches and agent files") |
   | One analysis question on project code, logs or docs: trace a value or a path, list the candidates of a cause | analyser |
   | A survey over many parts (code, tests, CI, docs, skills), every user of a feature | investigator |
   | What a game or SDK function does and what it expects from the runtime | game explorer |
   | Host code and tests of one task of a written design, as a patch | code writer (handler writer for an accepted NVN table, docs writer for Markdown docs in git) |
   | Verification of a writer patch or a fix, a build or test failure | code debugger |

   Other roles (library analyst, code reviewer): `orca-agents`, "Agents".
3. For a small search, compare the work with the limits of the first row. If the work is larger, use the
   investigator row (many parts) or the analyser row (one deep question).
4. If the work is on the game, do the board search first (`AGENTS.md`, "Shared board", "Board first").
5. Write the brief from `.agents/brief-template.md`, the section of the role, with section 1b for work on the game.
6. Stop. The start of the agent is the next action (`orca-agents`, "Start").

## Completion criterion

One role is selected, and its brief is written with the scope, the question or the task, and the end condition.

## Prohibited

- The work of a role done by the orchestrator or given to a subagent (`AGENTS.md`, "Roles").
- One large question split into many small searches to stay in the limits. Give it to the investigator or the analyser.
- A brief for research that a report already has (`AGENTS.md`, "Reports").
- A second agent on a worktree that an agent uses (`AGENTS.md`, "Verification").
