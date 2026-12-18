<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Troubleshooting

Part of the skill `orca-agents`. "Rules", "Start" and "Wait" are in `SKILL.md`.

## Failed start

The agent id is `opencode`: it runs OpenCode 2 (2.5.1, user 2026-12-15). Orca refuses `--model` for the id `opencode2`
(the same exe), and the user turned that id off in Orca.
If `worker-start` fails, do not run it again: read `failedStage` and load the reference
`references/recovery-and-cleanup.md` of the guide. Never start a second worker for the same brief.

## Stopped or lost worker

- `escalation` with `stopReason`, `exited` or `lost`: the worker stopped without `worker_done`. Look at its output
  with `orca orchestration worker-read --dispatch <dispatch_id>` and check the report file. Then send a correction
  (`orca orchestration send --to dispatch:<dispatch_id> --subject "<topic>" --body "<text>"`), or tell the user.
- Lost track: `orca orchestration inbox --terminal run:<run_id> --limit 50`.

## Permissions and effort

Permissions of `opencode`: `~/.config/opencode/opencode.jsonc` allows the paths of its `external_directory` rules (the
Orca scratchpad, the main folder, `C:/msys64/tmp`, the user Temp folder) and asks for every other outside folder. It
does not deny `git commit` and `git push` (the user removed the rules on 2026-11-30): each brief must say that the
agent gives a patch only. Check with `opencode debug config`. If a worker still asks for an allowed path, the pattern
does not match: report the path to the user.

The worker cannot see its own effort. The start selects it with the suffix `#high` of `--model` (tested 2026-12-16 on
OpenCode 2.5.1). OpenCode 2 writes its sessions to `~/.local/share/opencode/opencode.db`, tables `session_v2` and
`session_message`. `$.model.variant` in the `data` of an `assistant` message must be `high`. If it is missing or
different, the start had no suffix or a wrong one: tell the user.

## Notes

- The DeepSeek output is weaker: read every patch fully, name a mutant for each new test (the code debugger runs it),
  check the evidence of a report.
- An OpenCode worker can stop at a permission prompt for the `opencode` folder in the Temp folder of the user or the system
  Temp folder. Only the user can answer it in the Orca terminal of the worker: tell the user ("Allow once", never "Allow always"). Prevent it: the brief names an analysis folder in `<S>/analysis/<name>/` for helper scripts and logs, with absolute paths only. OpenCode resolves a relative path such as `../analysis` against the main folder, not against the worktree, and asks. A brief that needs a third-party source gives a copy in `<S>/analysis/<name>/` or the CPM cache `<S>/mock-ui/.cache/cpm`.
- Remove a worktree with `git worktree remove --force <path>`, then `git worktree prune` (it works also with a build folder). If the paths are too long: `cmd /c rd /s /q \\?\<Windows path>`, then `git worktree prune`.
