# SPDX-License-Identifier: GPL-3.0-or-later
"""Drive a private match through the native control server and compare replays."""

import os
from pathlib import Path
import re
import socket
import subprocess
import sys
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


def run_match(game, overlay, user, root, tag, args, scenario=None, *,
              size=(1280, 800), limit=2400, check_crc=True):
    env = dict(os.environ, ZH_USER_DATA_DIR=str(user), ZH_UNATTENDED="1")
    # The game stores the log prefix in a 32-byte buffer including the NUL.
    prefix = ("input%d%s" % (os.getpid(), tag))[:31]
    log = game.parent / (prefix + "DebugLogFile.txt")
    command = [game, "-root", root, "-overlay", overlay, "-logPrefix", prefix,
               "-noaudio", "-quickstart", "-noshellmap", "-multiInstance", "-maxframes", str(limit)]
    if scenario:
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        command += ["-offscreen", "-win", "-xres", str(size[0]), "-yres", str(size[1]),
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
    if check_crc:
        crc = re.search(r"HEADLESS CRC AT LIMIT: (0x\w+) at frame %d\b" % limit,
                        log.read_text(errors="replace"))
        if not crc:
            raise RuntimeError("Missing checksum in %s" % log)
        print(tag, crc[1], flush=True)
        return crc[1]
