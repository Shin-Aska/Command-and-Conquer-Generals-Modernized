#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""USA 4 must hide the ground east of the playable map after the intro."""

import os
from pathlib import Path
import struct
import sys
import tempfile

from controlled_match import advance, run_match, send


def photograph(control):
    advance(control, 3350)
    send(control, "screenshot")
    send(control, "step 8")  # Let the renderer finish the readback.
    send(control, "quit")


def check_shroud(path):
    # W3DDisplay writes a 24-bit bottom-up BMP. At 960 pixels each row is aligned.
    bmp = path.read_bytes()
    if bmp[:2] != b"BM" or struct.unpack_from("<iiHHI", bmp, 18) != (960, 540, 1, 24, 0):
        raise RuntimeError("Unexpected screenshot format")
    offset, = struct.unpack_from("<I", bmp, 10)

    def lit_fraction(left, top):
        lit = 0
        for y in range(top, top + 80):
            start = offset + 3 * ((539 - y) * 960 + left)
            for i in range(start, start + 3 * 160, 3):
                lit += max(bmp[i:i + 3]) > 12
        return lit / (160 * 80)

    # Sample the drop zone and the hillside beyond the east edge. Allow for
    # particles over the shroud and require visible ground inside the map.
    inside = lit_fraction(140, 250)
    outside = lit_fraction(760, 90)
    if inside < 0.4 or outside > 0.2:
        raise RuntimeError(f"USA 4 ground visible inside {inside:.1%}, outside {outside:.1%}")


if __name__ == "__main__":
    data = os.environ.get("ZH_DATA_DIR")
    if not data or not (Path(data) / "zerohour").is_dir():
        print("Set ZH_DATA_DIR to the folder containing zerohour to test campaign shroud.")
        sys.exit(77)
    with tempfile.TemporaryDirectory(prefix="shroud-") as scratch:
        user = Path(scratch)
        # Classic applies the shroud immediately, independent of wall-clock fade time.
        (user / "Options.ini").write_text("ClassicGraphics = yes\nOpenAtMaxZoom = yes\n"
                                         "CameraBoundaryMargin = 200\nMSAA = 0\n")
        # Simulate the intro and its boundary switch, drawing only the last few frames.
        args = ["-campaign", "USA", "Mission04", "-novideo", "-nomusic", "-nologo",
                "-noDynamicLOD", "-fps", "30", "-gamespeed", "100", "-camera", "2170", "1050",
                "-jumpToFrame", "3220", "-turbo"]
        run_match(*map(Path, sys.argv[1:]), user, Path(data).absolute() / "zerohour",
                  "Shroud", args, photograph, size=(960, 540), limit=3420, check_crc=False)
        check_shroud(user / "sshot001.bmp")
