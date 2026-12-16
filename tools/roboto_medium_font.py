#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Makes the medium weight Latin font of the engine menu (docs/dev/engine/engine-menu.md).

    tools/roboto_medium_font.py <input> <output>

Reads Roboto-Variable.ttf, checks its SHA-256, and writes the static instance wght 500, wdth 100 with the Medium
names. The output is Roboto under the SIL Open Font License 1.1, the license named in assets/fonts/README.md. The tool
writes nothing outside the output file.
"""

import argparse
import hashlib
import sys
from pathlib import Path

# The SHA-256 of Roboto-Variable.ttf from google/fonts (assets/fonts/README.md).
PINNED_SHA256 = "d7598e12c5dbef095ff8272cfc55da0250bd07fbdecbac8a530b9b277872a134"

# The static instance: the Medium weight at the normal width.
AXIS_VALUES = {"wght": 500.0, "wdth": 100.0}
WEIGHT_CLASS = 500


def check_hash(source):
    """Stops when the source font is not the pinned file."""
    if PINNED_SHA256 == "TODO-SHA256":
        sys.exit("roboto_medium_font: PINNED_SHA256 is not filled; the source is not checked")
    digest = hashlib.sha256()
    with source.open("rb") as font:
        for block in iter(lambda: font.read(1 << 20), b""):
            digest.update(block)
    if digest.hexdigest() != PINNED_SHA256:
        sys.exit(f"roboto_medium_font: {source} has SHA-256 {digest.hexdigest()}, expected {PINNED_SHA256}")


def set_medium_names(font):
    """Sets the name records to Medium when the STAT table has no name for the instance."""
    name = font["name"]
    family = name.getDebugName(16) or name.getDebugName(1) or "Roboto"
    values = {
        1: family + " Medium",
        2: "Regular",
        4: family + " Medium",
        6: family.replace(" ", "") + "-Medium",
        16: family,
        17: "Medium",
    }
    for name_id, value in values.items():
        name.setName(value, name_id, 3, 1, 0x409)
        name.setName(value, name_id, 1, 0, 0)


def check_instance(font, source_codepoints, output):
    """Stops when the instance is not static Medium with the code points of the source."""
    if "fvar" in font:
        sys.exit(f"roboto_medium_font: {output} still has an fvar table")
    weight = font["OS/2"].usWeightClass if "OS/2" in font else None
    if weight != WEIGHT_CLASS:
        sys.exit(f"roboto_medium_font: {output} has OS/2.usWeightClass {weight}, expected {WEIGHT_CLASS}")
    codepoints = set(font.getBestCmap() or {})
    if codepoints != source_codepoints:
        sys.exit(f"roboto_medium_font: {output} has {len(codepoints)} code points, the source has {len(source_codepoints)}")


def write_medium(source, output):
    """Fixes the axes and writes the static Medium font."""
    try:
        from fontTools.ttLib import TTFont
        from fontTools.varLib.instancer import instantiateVariableFont
    except ImportError as error:
        sys.exit(f"roboto_medium_font: fontTools is missing ({error}); install it with pip")

    source_font = TTFont(source, recalcTimestamp=False)
    source_codepoints = set(source_font.getBestCmap() or {})
    font = TTFont(source, recalcTimestamp=False)
    try:
        instantiateVariableFont(font, AXIS_VALUES, inplace=True, updateFontNames=True)
    except ValueError:
        font = TTFont(source, recalcTimestamp=False)
        instantiateVariableFont(font, AXIS_VALUES, inplace=True, updateFontNames=False)
        set_medium_names(font)
    check_instance(font, source_codepoints, output)
    font.save(str(output))


def main():
    parser = argparse.ArgumentParser(description="Make the medium weight Latin font of the engine menu.")
    parser.add_argument("input", type=Path, help="the source font, assets/fonts/Roboto-Variable.ttf")
    parser.add_argument("output", type=Path, help="the output font, assets/fonts/Roboto-Medium.ttf")
    args = parser.parse_args()

    check_hash(args.input)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    write_medium(args.input, args.output)
    print(f"wrote {args.output} ({args.output.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
