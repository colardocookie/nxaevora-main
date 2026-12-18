<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# After the report

Part of the skill `orca-agents`. "Rules", "Start" and "Wait" are in `SKILL.md`.

## After the report

Check the claims of the agent against the code or the disassembly before you use them. The report is an input, not a
fact. Then tell the user the result in Japanese.

Check the evidence that a decision uses, and the parts that are missing, contradict or have no evidence (`CLAUDE.md`,
"Reports"). There is no fixed count of checks. For the investigator, a missing item is the main risk: check that each
area of the scope has a section with its search words, and search again only for an area that is missing or thin.
For the analyser, open the file and line of each candidate that you use and check that the code says what the report
says. For the library analyst, check each row that a handler uses and that has no evidence or contradicts other facts. For the handler
writer and the code writer, read the whole patch and run `git apply --check`, then send it to the code debugger for
verification.
For the code debugger, read the diff between the writer's patch and the debugger's patch fully. Check each cause
against the code, and check that no assertion or test was weakened. Do not build or test again when the report is
complete: check only the parts that are missing, contradict or have no evidence.
A commit that uses the work of an agent gets the line of its model. Add both lines when both models did work.

- Code reviewer: `Co-Authored-By: Gemini 4 Neon (Antigravity) <noreply@google.com>`
- Code debugger: `Co-Authored-By: Gemini 4 Hydrogen (Antigravity) <noreply@google.com>`
- Docs writer: `Co-Authored-By: Gemini 4 Hydrogen (Antigravity) <noreply@google.com>` (runs before 2026-12-17: `Co-Authored-By: Claude Haiku 5.5 <noreply@anthropic.com>`)
- Investigator, analyser, game explorer, library analyst, handler writer, code writer: `Co-Authored-By: OpenCode (DeepSeek V4.1 Flash) <noreply@opencode.ai>`
