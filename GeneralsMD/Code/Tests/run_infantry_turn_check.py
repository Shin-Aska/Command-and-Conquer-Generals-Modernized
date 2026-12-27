#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A lone Rebel should make the same sharp turns with either Group steering setting."""

import os
from pathlib import Path
import shutil
import sys
import tempfile

from run_mod_check import run_headless


def turns(game, overlay, user, root, mask):
    # infantrywalk.txt sends unit 229 through a right angle, a sharper bend and a reversal.
    args = ["-noaudio", "-observer", "-map", r"Maps\Twilight Flame\Twilight Flame.map",
            "-autoskirmish", "2", "-takeover", "-side", "0", "FactionAmerica",
            "-side", "1", "FactionChina", "-seed", "7", "-fps", "30", "-gamespeed", "100",
            "-scenario", "infantrywalk", "-tracemove", "229"]
    if mask != "0":
        args += ["-enhancedrules", mask]
    log, text, _ = run_headless(game, overlay, user, root, "Turn" + mask, args, 4540)
    if f";ER={mask};" not in text:
        raise RuntimeError(f"Expected enhanced rules mask {mask} in {log}")
    samples = {}
    for line in text.splitlines():
        if line.startswith("MOVETRACE "):
            fields = line[len("MOVETRACE "):].split(",")
            if len(fields) == 15:
                # Heading and signed forward speed, sampled after steering.
                samples[int(fields[0])] = (float(fields[-2]), float(fields[-1]))
    trace = []
    for start, angle in ((4170, 90), (4290, 135), (4410, 175)):
        try:
            turn = [samples[f] for f in range(start, start + 21)]
        except KeyError as missing:
            raise RuntimeError(f"Missing Rebel trace at frame {missing} in {log}") from missing
        turned = abs((turn[-1][0] - turn[0][0] + 180) % 360 - 180)
        if abs(turned - angle) > 10 or turn[-1][1] < 0.5:
            raise RuntimeError(f"Rebel failed to complete the {angle} degree turn in {log}")
        if min(speed for _, speed in turn) < 0:
            raise RuntimeError(f"Rebel slid backwards during the {angle} degree turn in {log}")
        trace.extend(turn)
    return trace


if __name__ == "__main__":
    data = os.environ.get("ZH_DATA_DIR")
    if not data or not (Path(data) / "zerohour").is_dir():
        sys.exit(77)
    game, source = map(Path, sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="infantry-turn-") as tmp:
        user = Path(tmp)
        overlay = user / "overlay"
        shutil.copytree(source, overlay, copy_function=os.symlink, ignore=shutil.ignore_patterns("Scenarios"))
        (overlay / "Scenarios").mkdir()
        shutil.copy(Path(__file__).resolve().parents[1] / "Data/Scenarios/infantrywalk.txt", overlay / "Scenarios")
        root = Path(data).absolute() / "zerohour"
        if turns(game, overlay, user, root, "0") != turns(game, overlay, user, root, "2"):
            sys.exit("Group steering changed a lone Rebel's turns")
