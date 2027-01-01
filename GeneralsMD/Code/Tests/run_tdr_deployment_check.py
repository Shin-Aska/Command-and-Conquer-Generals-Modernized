#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise both MCV marker types using real Tiberian Dawn Redux 1.5.5 input.

Uses the same private fixture roots as run_mod_check.py. The mod manager
extracts data from the installer into a disposable library without running it.
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from controlled_match import advance, inputs, run_match, send


def expect(control, side, **counts):
    state = send(control, "objects 0")
    units = [obj["template"] for obj in state["objects"]]
    for template, wanted in counts.items():
        if units.count(side + template) != wanted:
            raise RuntimeError("At frame %d expected %d %s%s, found %s" %
                               (state["frame"], wanted, side, template, units))


def mission(control):
    def check_selection(**counts):
        # Campaign players have no skirmish slot. Query the local player's
        # selection count by template instead of using the objects command.
        for template, wanted in counts.items():
            count = send(control, "pick GDI" + template)["picked"]
            if count != wanted:
                raise RuntimeError("Expected %d GDI%s, found %d" % (wanted, template, count))

    # After the beach landing, use Deploy, choose ground, upgrade the yard,
    # and construct a power plant. No scripted build or object spawning.
    advance(control, 2016)
    check_selection(VehicleMCV=1)
    time.sleep(.3)
    inputs(control, "click 852 114", "step 4", "click 438 690", "step 4",
           "hover 650 173", "step 4", "click 650 173", "step 10")
    advance(control, 2538)
    check_selection(VehicleMCV=0, ConstructionYard_DeployObject=0, ConstructionYard=1)
    inputs(control, "step 6", "click 436 691", "step 30",
           "step 180", "pick GDIConstructionYardNew", "step 4", "click 436 691",
           "step 12", "hover 777 431", "step 4", "click 777 431", "step 25")
    advance(control, 3399)
    check_selection(VehicleMCV=0, ConstructionYard=0, ConstructionYardNew=1, PowerPlant=1)
    send(control, "quit")


def redeploy(control, side):
    # Tournament Desert, start 0. Use the command buttons for upgrade,
    # construction, packing up the base and redeploying away from the start.
    advance(control, 128)
    expect(control, side, ConstructionYard=1)
    inputs(control, "click 624 451", "step 12", "click 438 688", "step 12")
    advance(control, 590)
    inputs(control, "click 625 450", "step 14", "click 439 686", "step 12",
           "hover 758 453", "step 4", "click 758 453", "step 14")
    advance(control, 1190)
    expect(control, side, ConstructionYardNew=1, PowerPlant=1)
    inputs(control, "click 622 450", "step 16", "click 876 685", "step 24",
           "click 801 686", "step 40", "step 170")
    advance(control, 1488)
    expect(control, side, ConstructionYardNew=0, VehicleMCV=1)
    inputs(control, "click 640 448", "step 8", "click 878 683", "step 26",
           "click 803 689", "step 9", "hover 499 393", "step 10", "click 499 393", "step 10")
    advance(control, 2397)
    expect(control, side, ConstructionYard=1, VehicleMCV=0, PowerPlant=1,
           ConstructionYard_DeployObject=0)
    # Let the engine reach the frame limit outside the step command.
    send(control, "step release")


def check(game, manager, overlay, user, root, installer):
    env = dict(os.environ, ZH_USER_DATA_DIR=str(user), ZH_UNATTENDED="1")
    mod = subprocess.check_output([manager, "--prepare-game-test", user, installer],
                                  text=True, env=env).strip()
    profile = user / "generals-modernized" / "profiles" / mod
    profile.mkdir(parents=True, exist_ok=True)
    (profile / "Options.ini").write_text(
        "HudPlacement = 1\nStaticGameLOD = Custom\nUseShadowDecals = yes\n")

    run_match(game, overlay, user, root, "mission", ["-campaign", "USA", "Mission01"],
              mission, limit=18000, check_crc=False)
    for side, player, opponent in [("GDI", "America", "China"), ("NOD", "China", "America")]:
        replay = profile / "Replays" / "00000000.rep"
        if replay.exists():
            replay.unlink()
        args = ["-map", r"Maps\Tournament Desert\Tournament Desert.map",
                "-autoskirmish", "2", "-aidiff", "easy", "-side", "0",
                "Faction" + player, "-side", "1", "Faction" + opponent]
        live = run_match(game, overlay, user, root, side, args, lambda control: redeploy(control, side))
        if not replay.is_file() or run_match(game, overlay, user, root, side + "Replay",
                                             ["-replay", replay.stem]) != live:
            raise RuntimeError("%s replay missing or diverged" % side)


if __name__ == "__main__":
    fixtures, data = os.environ.get("ZH_MOD_FIXTURES"), os.environ.get("ZH_DATA_DIR")
    if not fixtures or not data:
        print("Set ZH_MOD_FIXTURES and ZH_DATA_DIR to run the TDR deployment test.")
        sys.exit(77)
    installer = Path(fixtures).resolve() / "InstallCCTDReduxv1.5.5.exe"
    root = Path(data).absolute() / "zerohour"
    if not installer.is_file() or not root.is_dir():
        print("Requires Tiberian Dawn Redux 1.5.5 and Zero Hour game data.")
        sys.exit(77)
    with tempfile.TemporaryDirectory(prefix="tdr-") as temp:
        check(*map(Path, sys.argv[1:]), Path(temp), root, installer)
