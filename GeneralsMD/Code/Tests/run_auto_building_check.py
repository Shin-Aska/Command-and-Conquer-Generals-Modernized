#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Place three buildings through one selected builder on Flash Fire, then replay."""

import os
from pathlib import Path
import sys
import tempfile
import time

from controlled_match import advance, inputs, run_match, send


def orders(control, side, enabled):
    def objects():
        return send(control, "objects 0")["objects"]

    def builders():
        return [obj for obj in objects() if obj["kind"] == "builder"]

    def sites():
        return {obj["id"]: obj["built"] for obj in objects()
                if obj["kind"] == "structure" and not obj["template"].endswith("CommandCenter")}

    def click(x, y):
        inputs(control, "click %d %d" % (x, y), "step 6")

    def place(x, y):
        # Barracks for the Toxin general, power plants for dozers.
        click(789 if side == "GLAToxinGeneral" else 686, 935)
        inputs(control, "hover %d %d" % (x, y), "step 4", "click %d %d" % (x, y), "step 10")

    advance(control, 150)
    # The bar slides in on wall time even while the simulation is stepped.
    time.sleep(1)
    click(962, 527)  # Command Center
    click(692, 931)
    click(692, 931)
    advance(control, 850)
    if len(builders()) != 3:
        raise RuntimeError(("Could not train two more builders", builders()))
    click(*{"GLAToxinGeneral": (983, 644), "America": (933, 644), "China": (978, 629)}[side])
    if control.status()["selected"] != 1:
        raise RuntimeError("Select exactly one builder")
    balance = send(control, "objects 0")["money"]
    place(650, 489)
    cost = balance - send(control, "objects 0")["money"]
    original = sites()
    # Arrival times differ between workers and the two vehicle types.
    while len(original) == 1 and not any(original.values()) and control.status()["frame"] < 1500:
        send(control, "step 15")
        original = sites()
    if len(original) != 1 or not 0 < next(iter(original.values())) < 100:
        raise RuntimeError(("First building should be in progress", original))
    first = next(iter(original))
    place(1250, 560)
    place(936, 332)
    send(control, "step 65")
    working = sum(builder["task"] == "build" for builder in builders())
    if len(sites()) != 3 or working != (3 if enabled else 1):
        raise RuntimeError(("Unexpected idle builder pickup", builders(), sites()))
    if enabled and sites()[first] <= original[first]:
        raise RuntimeError(("Builder abandoned its current site", original, sites()))
    advance(control, 2300)
    finished = sites()
    if len(finished) != 3 or list(finished.values()).count(100) != (3 if enabled else 1):
        raise RuntimeError(("Unexpected completed buildings", finished))
    # No income in this opening. Resuming a paid site must not charge again.
    if cost <= 0 or send(control, "objects 0")["money"] != balance - 3 * cost:
        raise RuntimeError("Expected a single payment per building")
    send(control, "step release")


def check(game, overlay, user, root, side, enabled):
    (user / "Options.ini").write_text("HudPlacement = 2\nStaticGameLOD = Custom\nUseAlternateMouse = no\n")
    # Select only one rule. Old matches with just Repeat production must
    # continue to redirect the selected builder to the latest placement.
    tag = side.replace("GLAToxinGeneral", "GLA") + ("Auto" if enabled else "Repeat")
    args = ["-map", r"Maps\Flash Fire\Flash Fire.map", "-autoskirmish", "2",
            "-takeover", "0", "-aidiff", "easy", "-gamespeed", "200", "-startingcash", "500000",
            "-side", "0", "Faction" + side, "-side", "1", "FactionChina" if side == "America" else "FactionAmerica",
            "-enhancedrules", "2000" if enabled else "1000"]
    live = run_match(game, overlay, user, root, tag, args,
                     lambda control: orders(control, side, enabled), size=(1920, 1080))
    replay = user / "Replays" / "00000000.rep"
    if not replay.is_file() or run_match(game, overlay, user, root, tag + "Replay",
                                         ["-replay", replay.stem]) != live:
        raise RuntimeError("%s replay missing or diverged" % tag)


if __name__ == "__main__":
    data = os.environ.get("ZH_DATA_DIR")
    if not data or not (Path(data) / "zerohour").is_dir():
        print("Set ZH_DATA_DIR to the folder containing zerohour to test Auto-building.")
        sys.exit(77)
    for faction, auto in [("GLAToxinGeneral", False), ("GLAToxinGeneral", True),
                          ("America", True), ("China", True)]:
        with tempfile.TemporaryDirectory(prefix="builders-") as scratch:
            check(*map(Path, sys.argv[1:]), Path(scratch), Path(data).absolute() / "zerohour",
                  faction, auto)
