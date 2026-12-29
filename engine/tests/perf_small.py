# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Run the held-page index against a linear physical-page model."""
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
src = here.parent / "src"
buf = (src / "nx/gpu/vk/buffer.c").read_text()
code = buf[buf.index("static void walk_unref("):buf.index("static void walk_remove(", buf.index("static void walk_unref("))]
code += buf[buf.index("#define HELD_BUCKETS"):buf.index("/* e has landed")]
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp, "index.h").write_text(code)
    exe = Path(tmp, "index")
    subprocess.run([*sys.argv[1:], "-I", src, "-I", tmp, here / "perf_small.c", "-o", exe], check=True)
    subprocess.run([exe], check=True)
