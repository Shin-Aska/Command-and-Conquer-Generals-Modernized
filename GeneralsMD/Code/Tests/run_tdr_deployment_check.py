#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise both MCV marker types using real Tiberian Dawn Redux 1.5.5 input.

Uses the same private fixture roots as run_mod_check.py. The mod manager
extracts data from the installer into a disposable library without running it.
"""

import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from control_client import Control


def send(control, command):
    reply = control.send(command)
    if not reply.get("ok"):
        raise RuntimeError((command, reply))
    return reply


def advance(control, target):
    # Step in bounded chunks so the control connection stays responsive.
    while True:
        frame = control.status()["frame"]
        if frame >= target:
            break
        send(control, "step %d" % min(target - frame, 300))


def inputs(control, *commands):
    for command in commands:
        send(control, command)
        if command.startswith(("click ", "hover ", "pick ")):
            # The UI dispatches mouse input on wall time, even in lockstep.
            # Keep successive selection and placement clicks distinct.
            time.sleep(.45 if command.startswith("click ") else .15)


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


def play(child, port, scenario):
    deadline = time.monotonic() + 180
    while time.monotonic() < deadline and child.poll() is None:
        try:
            connection = Control(port=port, timeout=90)
            break
        except ConnectionRefusedError:
            time.sleep(.1)
    else:
        raise RuntimeError("Game control did not start")
    with connection as control:
        while time.monotonic() < deadline:
            state = control.status()
            if state.get("inGame") and state.get("frame", 0) > 1:
                send(control, "step 1")
                scenario(control)
                return
            time.sleep(.05)
        raise RuntimeError("Match did not start")


def check(game, manager, overlay, user, root, installer):
    env = dict(os.environ, ZH_USER_DATA_DIR=str(user), ZH_UNATTENDED="1")
    mod = subprocess.check_output([manager, "--prepare-game-test", user, installer],
                                  text=True, env=env).strip()
    profile = user / "generals-modernized" / "profiles" / mod
    profile.mkdir(parents=True, exist_ok=True)
    (profile / "Options.ini").write_text(
        "HudPlacement = 1\nStaticGameLOD = Custom\nUseShadowDecals = yes\n")

    def run(tag, args, scenario=None):
        prefix = "tdr%d%s" % (os.getpid(), tag)
        log = game.parent / (prefix + "DebugLogFile.txt")
        command = [game, "-root", root, "-overlay", overlay, "-logPrefix", prefix,
                   "-noaudio", "-quickstart", "-noshellmap", "-multiInstance",
                   "-maxframes", "18000" if tag == "mission" else "2400"]
        if scenario:
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                port = sock.getsockname()[1]
            command += ["-offscreen", "-win", "-xres", "1280", "-yres", "800",
                        "-seed", "1", "-control", str(port)]
        else:
            command += ["-headless", "-noFPSLimit"]
        print("Running %s, log %s" % (tag, log), flush=True)
        with subprocess.Popen(command + args, env=env, cwd=user, stdout=subprocess.DEVNULL,
                              stderr=subprocess.STDOUT) as child:
            try:
                if scenario:
                    play(child, port, scenario)
                if child.wait(timeout=240):
                    raise RuntimeError("%s failed, see %s" % (tag, log))
            finally:
                if child.poll() is None:
                    child.kill()
        if tag != "mission":
            crc = re.search(r"HEADLESS CRC AT LIMIT: (0x\w+) at frame 2400\b",
                            log.read_text(errors="replace"))
            if not crc:
                raise RuntimeError("Missing checksum in %s" % log)
            print(tag, crc[1], flush=True)
            return crc[1]

    run("mission", ["-campaign", "USA", "Mission01"], mission)
    for side, player, opponent in [("GDI", "America", "China"), ("NOD", "China", "America")]:
        replay = profile / "Replays" / "00000000.rep"
        if replay.exists():
            replay.unlink()
        live = run(side, ["-map", r"Maps\Tournament Desert\Tournament Desert.map",
                          "-autoskirmish", "2", "-aidiff", "easy", "-side", "0",
                          "Faction" + player, "-side", "1", "Faction" + opponent],
                   lambda control: redeploy(control, side))
        if not replay.is_file() or run(side + "Replay", ["-replay", replay.stem]) != live:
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
