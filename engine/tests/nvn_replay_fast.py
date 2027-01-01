# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Exercise the replay shortcuts with a counting renderer and a colliding list table."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
src = here.parent / "src"
native = (src / "nx/gpu/nvn/nvn_native.c").read_text()
engines = (src / "nx/gpu/maxwell/engines.c").read_text()
callbacks = native[native.index("static void replay_vk_enter"):native.index("void nvn_native_replay_env")]
for match in re.finditer(r"objs_lock_take(?:_shared)?\(\);|list_lock_ex\(&lists_lock\);", callbacks):
    assert callbacks[:match.start()].rstrip().endswith("replay_vk_leave(host);")
code = engines[engines.index("int maxwell3d_plain_same("):engines.index("void maxwell3d_method(")]
code += callbacks[:callbacks.index("static void replay_host_method")]
code += callbacks[callbacks.index("static const NvnOpList* replay_host_find_list"):callbacks.index("/* The replay thread")]
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp, "fast.h").write_text(code)
    exe = Path(tmp, "fast")
    subprocess.run([*sys.argv[1:], "-I", src, "-I", tmp, here / "nvn_replay_fast.c", "-o", exe], check=True)
    subprocess.run([exe], check=True)
