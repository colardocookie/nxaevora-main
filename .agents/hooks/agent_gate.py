# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
# Blocks every subagent except the Haiku helpers (exceptions of the user to the subagent ban:
# haiku-reader 2026-11-14, haiku-editor 2026-11-16).
import json
import sys

ALLOWED = ("haiku-reader", "haiku-editor")

try:
    data = json.load(sys.stdin)
except (ValueError, OSError):
    print("agent_gate: unreadable hook input, the subagent is blocked", file=sys.stderr)
    sys.exit(2)

kind = (data.get("tool_input") or {}).get("subagent_type")
if kind not in ALLOWED:
    print(f"agent_gate: subagent '{kind}' is not allowed. Only {', '.join(ALLOWED)} are allowed. "
          "Use the Orca agents for other work.", file=sys.stderr)
    sys.exit(2)
sys.exit(0)
