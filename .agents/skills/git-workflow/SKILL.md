---
name: git-workflow
description: Required before a commit, a push, a PR (`gh pr create`) and a merge of `origin/main` into a task branch. Gives the commit title tags, the message, the Co-Authored-By lines, the push command and the PR rules.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Git workflow

- `engine` is vendored (upstream commit 8efbf9c4, no submodule, no patch files). Edit it like other
  source and list the changes in `docs/build/runtime-changes.md`. The upstream `CLAUDE.md`, `.claude/`, `.github/`
  and `.mcp.json` are not in the copy.
- `CLAUDE.md`, `AGENTS.md`, `.claude` (a local junction to `.agents/`) and the local parts of `.agents/` (`.gitignore`) are local only. Never stage them. A branch
  made before `c58007f` (for example `origin/ci/windows-build-test`) still tracks them and its checkout overwrites
  them: use a worktree for it.
- `main` is protected. Never push to it. Each change goes through a branch and a PR that passes the check
  `Windows build and test`, is up to date with `main`, and has all conversations resolved.
- **The user checks the CI**. Do not wait for a CI run with a shell command (for
  example `gh run watch`), also not in the background. After a push, tell the user that the CI started and stop.
- **A PR body follows `.github/pull_request_template.md`.** Read it before `gh pr create`. Keep all sections and
  fill each field (game version, scene, run count, `ctest` result). In "AI tools", keep only the line that applies
  and name each tool and model. Mark each checklist item that applies, after you check it in the diff (for example
  the SPDX line of each new file). CodeRabbit fails the description check for a missing field.
- **Commit each verified unit.** Ask the user for the word at each unit that passes its tests, not once at the end of
  the task. A long dirty worktree has no return point and no `git bisect`. The review gets the patch and the commit.
  - Each unit goes to its feature branch as one commit. Keep the main worktree at a known-good commit and build and
    run from a task worktree. A broken build goes back with `git switch --detach <known-good>`.
  - Before a risky change, use `git switch -c wip/<name>` and commit every 30 to 60 minutes. Squash before the PR.
  - `git reflog` and `git stash` are the fallback, not the plan.
- **Commit and push only on the word of the user.** When the user says "コミットとプッシュして" (commit and push),
  commit the ready change and push its branch. Never force-push a pushed branch.
  - Stage files by name and check the staged diff. Never commit game files, keys or dumps (`game/` is in
    `.gitignore`).
  - Write the message to a file and use `git commit -F <file>`, then run `git show --stat` and compare it with the
    files of the change.
  - Push from the Bash tool with the `gh` credential helper: `git -c credential.helper= -c
    'credential.helper=!gh auth git-credential' push -u origin <branch>` (the Git Credential Manager can wait for a
    hidden window).
- **A commit title starts with one tag** that tells the area of the change, for example
  `[FS] Let an add-on's RomFS win over romfs=`. Use the tag of the main change: code with its tests and docs takes the
  tag of the code. A PR title uses the same tag. The tags:
  - `[Docs]`: docs, `README.md`, `ROADMAP.md` only.
  - `[Graphics]`: NVN, GPU, renderer, shaders. `[FS]`: file system, RomFS, saves. `[Input]`: input and camera.
  - `[Runtime]`: other HLE services, kernel, memory, threads. `[Recomp]`: recompiler, recompile driver, `recomp/`.
  - `[Game]`: fixes for the game only (Arceus timing layer, patches). `[UI]`: in-game UI. `[Launcher]`: launcher.
  - `[Tests]`: tests only. `[Build]`: CMake, CI, build files. `[Tools]`: `tools/`.
- Keep the commit body short: what changed and why, in a few lines. Details go in the docs.
- Each commit message ends with the line of the orchestrator: `Co-Authored-By: Mistral Vibe <vibe@mistral.ai>` (for a
  change that Claude Opus 5.5 made: `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`). Below it, add one line
  for each `orca-agents` model that did work for the change (a review or a research that the change uses), and name
  that work in one line of the body. No such work, no extra line.
  - Code reviewer: `Co-Authored-By: Gemini 4 Neon (Antigravity) <noreply@google.com>`
  - Code debugger: `Co-Authored-By: Gemini 4 Hydrogen (Antigravity) <noreply@google.com>`
  - Docs writer: `Co-Authored-By: Gemini 4 Hydrogen (Antigravity) <noreply@google.com>` (runs before 2026-12-17:
    `Co-Authored-By: Claude Haiku 5.5 <noreply@anthropic.com>`)
  - Investigator, analyser, game explorer, library analyst, handler writer, code writer:
    `Co-Authored-By: OpenCode (DeepSeek V4.1 Flash) <noreply@opencode.ai>`

## Notes

- GitHub deletes the head branch of a merged PR (`delete_branch_on_merge`). After a merge: `git fetch --prune`, then delete the local branch.
- A merge of a contributor PR can interrupt a task: commit first, then merge `origin/main` into
  the task branch (no rebase of a pushed branch), build and `ctest` again. `docs/build/runtime-changes.md` is edited
  by both sides (small conflicts).
- Flow of a contributor PR merge: `OLD-WORK_PLAN.md`, section "Moved from the work plan before PR #90 (2026-11-24)".
- Branch: `git switch -c <name> origin/main --no-track`. Push from the Bash tool with the `gh` credential helper (`AGENTS.md`, "Git"), `timeout` 600000. A tracked file
  below a folder named `game` (for example `docs/records/game/`) matches the `game/` ignore rule: stage it with `git add -u -- <path>`. After the merge: `git fetch`, `git switch main`, `git merge --ff-only`, delete
  the local branch. The check `Windows build and test` takes about 7 min.
- PR: one unit the user can test alone. Body from `.github/pull_request_template.md`. A small PR can skip CodeRabbit
  (`@coderabbitai ignore`). Before `gh pr create`: `git merge-base --is-ancestor origin/main HEAD`, else merge
  `origin/main`, build, `ctest`. Tell the user not to press "Update branch" while a local merge is not pushed.
- CodeRabbit: answer each comment with the fix commit. Dismiss a CHANGES_REQUESTED review with `gh api -X PUT
  repos/nxaevora/NXAevora/pulls/<n>/reviews/<id>/dismissals -f event=DISMISS -f message=...` when the user asks.
