---
name: orchestrator-read
description: Required before the first read of a patch, a report, a log or source in each session, and before any read beyond a 5-line evidence check. Choose the command and the stop condition, then state "orchestrator-read: <material>".
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Orchestrator read

The reading rules are in `WORK_PLAN.md`, "How to work", "Reading rules". The limits for a small
search are in `AGENTS.md`, "This orchestrator", "Small searches and agent files". This skill maps each kind of material to its commands.

## When to use

Use this skill at each of these points:
- Before the first read of a patch, a report, a log or source in a session.
- Before a read that is larger than a check of one place in a source file.

Before the read, write `orchestrator-read: <material>`, for example `orchestrator-read: upscaler-writer-2.patch`.
The task file, `WORK_PLAN.md` and `AGENTS.md` are not in the scope of this skill.

## Steps

1. Write all facts that you must check now, one line for each. Example: "the patch changes `temporal.c` only". Put the
   checks that do not need the result of each other in one call (`AGENTS.md`, "Rules").
2. Use the commands of the kind of material. Read only the output lines that you need.

   | Material | First command | Next command |
   |---|---|---|
   | Patch | `git apply --stat <patch>` | `git diff -U0 -- <file>` in the worktree with the patch applied (`--cached` after `git apply --index`) |
   | Report | `head -n 40 <report>` | `grep -n "<term>" <report>` |
   | Log | `Get-Content <log> -Tail 50` | `Select-String -Pattern "<term>" <log>` (Git Bash: `grep -v "host handler for" <log> \| tail`) |
   | Source | `Grep` with the symbol or the term | `Read` with `offset` and `limit`, at most 5 lines at the match |

3. If the check needs more than 1 question, more than 3 files or areas, or a full log, give it to the investigator or
   the analyser (skill `role-router`).
4. Stop when the evidence confirms or refutes each fact.

## Completion criterion

Each fact is checked, and its evidence is one `path:line` or one output line. Stop. Start a new read only for a new
fact.

## Prohibited

- A full read of a patch, a report or a log. A second full read of a file.
- A read of `OLD-WORK_PLAN.md` other than `Grep`, then `Read` with `offset` and `limit`.
- A check again of a part of a report that has evidence. Check only the parts that are missing, contradict or have
  no evidence (`AGENTS.md`, "Reports").
- Research that a DeepSeek role owns (`AGENTS.md`, "Roles").
