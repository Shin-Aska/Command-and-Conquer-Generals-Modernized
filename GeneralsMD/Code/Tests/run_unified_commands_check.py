#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the three panels that replace the Unified command grid on Flash Fire."""

import os
from pathlib import Path
import sys
import tempfile
import time

from controlled_match import advance, inputs, run_match, send


def check_panels(control):
    def visible():
        return {w["n"].split(":", 1)[1]: w for w in send(control, "uitree all")["windows"]
                if w["n"].startswith("ControlBar.wnd:") and not w.get("h")}

    def click(x, y):
        inputs(control, f"hover {x} {y}", "step 4", f"click {x} {y}", "step 10")

    def press(button):
        x, y, w, h = button["r"]
        click(x + w // 2, y + h // 2)

    def builder_grid():
        inputs(control, "pick AmericaVehicleDozer", "step 10")
        return {k: w["r"] for k, w in visible().items() if k.startswith("ButtonCommand")}

    # The fixture positions are in world units. The clicks hit their projections
    # in the opening camera, without directly selecting the objects under test.
    advance(control, 100)
    time.sleep(1)  # The bar slides into position on wall time.
    grid = builder_grid()
    press(visible()["ButtonCommand01"])
    click(614, 486)
    click(614, 486)
    building = visible()
    if not building.get("UnderConstructionWindow", {}).get("tx") or "CommandWindow" in building:
        raise RuntimeError("Expected the construction title in place of the command grid")
    pane = building["UnderConstructionWindow"]["r"]
    press(building["ButtonCancelConstruction"])
    if any(o["underConstruction"] for o in send(control, "objects 0")["objects"]) or builder_grid() != grid:
        raise RuntimeError("Cancel did not remove the site and restore the builder's commands")

    zone = "AmericaSupplyDropZone"
    inputs(control, f"spawn 0 {zone} 1 262 624", "step 20")
    click(614, 486)
    timer = visible()
    if timer["OCLTimerWindow"]["r"] != pane or not timer["OCLTimerStaticText"].get("tx"):
        raise RuntimeError("Missing or misplaced drop timer")
    money = send(control, "objects 0")["money"]
    press(timer["OCLTimerSellButton"])
    send(control, "step 180")
    after = send(control, "objects 0")
    if any(o["template"] == zone for o in after["objects"]) or after["money"] != money + 1250:
        raise RuntimeError("Sell did not remove the Supply Drop Zone and refund half its cost")

    # Placing a beacon keeps the previous selection. Reproduce that state in
    # skirmish, where a spawned marker can be selected but not sent to a peer.
    if builder_grid() != grid:
        raise RuntimeError("The builder's commands changed after selling the Drop Zone")
    inputs(control, "spawn 0 MultiplayerBeacon 1 337 600", "step 20")
    click(711, 499)
    beacon = visible()
    if "EditBeaconText" not in beacon or beacon["BeaconWindow"]["r"] != pane:
        raise RuntimeError("Clicking the beacon did not open its editor in the command panel")
    send(control, "step release")


if __name__ == "__main__":
    data = os.environ.get("ZH_DATA_DIR")
    if not data or not (Path(data) / "zerohour").is_dir():
        print("Set ZH_DATA_DIR to the folder containing zerohour to test the Unified command panels.")
        sys.exit(77)
    with tempfile.TemporaryDirectory(prefix="commands-") as folder:
        user = Path(folder)
        (user / "Options.ini").write_text("HudPlacement = 2\nStaticGameLOD = Custom\nUseAlternateMouse = no\n")
        args = ["-map", r"Maps\Flash Fire\Flash Fire.map", "-autoskirmish", "2", "-takeover", "0",
                "-side", "0", "FactionAmerica", "-side", "1", "FactionChina", "-gamespeed", "200"]
        run_match(*map(Path, sys.argv[1:]), user, Path(data).absolute() / "zerohour", "Commands",
                  args, check_panels, size=(1920, 1080), limit=650, check_crc=False)
