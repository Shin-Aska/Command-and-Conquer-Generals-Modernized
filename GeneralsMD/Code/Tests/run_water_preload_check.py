#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise water first seen mid-mission in Zero Hour USA 02 and Generals China 03."""

import csv
import os
from pathlib import Path
import sys
import tempfile
import time

from controlled_match import advance, inputs, run_match, send


def render_until(control, tick):
    # A multi-frame step deliberately skips intermediate pictures.
    send(control, "step release")
    while control.status()["frame"] < tick:
        time.sleep(0.025)


def measure(game, overlay, root, user, first, last, campaign, play):
    (user / "Options.ini").write_text(
        "ClassicGraphics = no\nStaticGameLOD = High\nGraphicsQuality = 7\n"
        "UseAlternateMouse = no\nUseAlternateMouseReforged = no\n"
        "WaterStyle = 1\nWaterShadingResolution = 1\nGameSpeed = 100\nSimulationTickRate = 30\n")
    timing = user / "timing.csv"
    os.environ.update(ZH_RENDER_PRELOAD="1", ZH_OFFSCREEN_HZ="0", ZH_CAMERA_ROUTE=str(user / "view.csv"),
                      ZH_GPU_CREATION_LOG="1", ZH_GPU_TIMING_LOGIC=f"{first},{last}",
                      ZH_GPU_TIMING_CSV=str(timing))
    args = ["-novideo", "-nomusic", "-nologo", "-noFPSLimit", "-noDynamicLOD",
            "-fps", "30", "-gamespeed", "100", "-turbo", "-campaign", *campaign]
    run_match(game, overlay, user, root, "Water", args, play,
              size=(960, 540), limit=0, check_crc=False)
    with timing.open() as stream:
        rows = list(csv.DictReader(stream))
    if [int(row["logic_frame"]) for row in rows] != list(range(first, last + 1)):
        raise RuntimeError("Incomplete water camera route")
    # Count cache insertions so this also fails on fast drivers or a warm
    # disk cache. Frame time includes unrelated streaming and GPU work.
    for row in rows:
        if int(row["water_programs_built"]) or int(row["water_pipelines_built"]):
            raise RuntimeError(f"Water compiled mid-scene at frame {row['logic_frame']}: {row}")
    return rows


def check_pan(game, overlay, root, user):
    # This route starts after the intro releases the camera. The water at
    # the base is a different elevation from the lake and river in the hills.
    first, period = 2180, 180
    last = first + 2 * period - 1
    route = user / "view.csv"
    with route.open("w") as stream:
        stream.write("logic_frame,offset_x,offset_y,zoom_scale,angle_offset\n")
        for start in (first, first + period):
            for tick, x, y in ((0, 0, 0), (6, 0, 0), (62, -365, 1590), (80, -212, 1850),
                               (110, 815, 1850), (125, 975, 1510), (170, 0, 0), (179, 0, 0)):
                stream.write(f"{start + tick},{x},{y},1,0\n")

    def play(control):
        render_until(control, last + 2)
        send(control, "quit")

    rows = measure(game, overlay, root, user, first, last, ["USA", "Mission02", "-jumpToFrame", "2100"], play)
    for window in (rows[:period], rows[period:]):
        for field in ("water_main", "water_other", "water_rivers", "water_scaled"):
            if not any(int(row[field]) for row in window):
                raise RuntimeError(f"Pan starting at {window[0]['logic_frame']} did not exercise {field}")
        if any(int(row["water_rivers"]) for row in window[:6]):
            raise RuntimeError("Route started with the hill river already visible")


def check_breach(game, overlay, root, user):
    first, last = 3400, 3779
    # Run the scripted intro on the logic clock. Jumping straight to the
    # attack skips camera movement and leaves the player's units locked.
    # Schedule the capture beyond the test so no image is written.
    os.environ.update(ZH_SUN_SHADOW_CAPTURE_CLOCK="logic", ZH_WATER_CAPTURE_CLOCK="logic")
    (user / "view.csv").write_text(
        "logic_frame,offset_x,offset_y,zoom_scale,angle_offset\n"
        "2940,0,0,1,0\n3050,367,-394,1,0\n3850,367,-394,1,0\n")

    def play(control):
        render_until(control, 2900)
        send(control, "step 1")
        # Select the starting force and order it to attack the dam.
        advance(control, 2943)
        send(control, "select all")
        advance(control, 2948)
        send(control, "select all")
        advance(control, 2950)
        advance(control, 3079)
        if not control.status()["selected"]:
            raise RuntimeError("China 03 intro did not release the starting force")
        inputs(control, "hover 535 210")
        advance(control, 3100)
        inputs(control, "click 535 210")
        advance(control, 3160)
        render_until(control, last + 2)
        send(control, "quit")

    rows = measure(game, overlay, root, user, first, last,
                   ["GEN_China", "Mission03", "-screenshot", "3900"], play)
    # This fixed view starts with the grid and gains a second non-sea
    # draw (the spillway) after the breach. Require both sustained states.
    if (any(int(r["water_other"]) != 1 for r in rows[:30])
            or any(int(r["water_other"]) < 2 or not int(r["water_events"])
                   or not int(r["water_scaled"]) for r in rows[-30:])):
        raise RuntimeError("China 03 did not draw both the grid and the active spillway")


if __name__ == "__main__":
    data = os.environ.get("ZH_DATA_DIR")
    if not data or not (Path(data) / "zerohour").is_dir():
        print("Set ZH_DATA_DIR to the folder containing zerohour to check water preloading.")
        sys.exit(77)
    root = Path(data).absolute() / "zerohour"
    breach = "--breach" in sys.argv[3:]
    if breach and not (root / "ZH_Generals").is_dir():
        print("China 03 requires the original Generals campaign in zerohour/ZH_Generals.")
        sys.exit(77)
    check = check_breach if breach else check_pan
    with tempfile.TemporaryDirectory(prefix="water-preload-") as scratch:
        check(Path(sys.argv[1]).absolute(), Path(sys.argv[2]).absolute(), root, Path(scratch))
