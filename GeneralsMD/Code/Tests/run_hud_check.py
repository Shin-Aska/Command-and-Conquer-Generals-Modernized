#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise HUD options and hit targets in an already running isolated match.

Launch the candidate with -offscreen -control and an isolated ZH_USER_DATA_DIR.
Pass its scratch root and active profile explicitly. No game assets are required
by this driver, and no installed profile is opened or modified by the driver.
"""
import argparse
import json
from pathlib import Path
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from control_client import Control


def run(control, scratch, profile, output, select_template):
    def send(command):
        result = control.send(command)
        if not result.get("ok"):
            raise AssertionError((command, result))
        return result

    def tree():
        return send("uitree all")

    def find(name, state=None):
        state = state or tree()
        return next(w for w in state["windows"] if w["n"] == name)

    def settle():
        time.sleep(.15)

    def click(name):
        send("uiclick " + name)
        settle()

    def resume():
        if any(w["n"] == "QuitMenu.wnd:ButtonReturn" and not w.get("h") for w in tree()["windows"]):
            click("QuitMenu.wnd:ButtonReturn")

    def open_options():
        resume()
        click("ControlBar.wnd:ButtonOptions")
        click("QuitMenu.wnd:ButtonOptions")
        click("OptionsMenu.wnd:TabInterface")
        assert not find("OptionsMenu.wnd:SliderHudScale").get("h")

    def combo(name, entry):
        click(name)
        row = send("uirow %s %d" % (name, entry))
        assert row["shown"], row
        send("uiclickat %d %d" % (row["x"], row["y"]))
        settle()
        assert find(name)["v"] == entry

    def scale(entry):
        state = tree()
        slider = find("OptionsMenu.wnd:SliderHudScale", state)
        thumb = next(w for w in state["windows"] if w["p"] == slider["i"])
        sx, sy, width, height = slider["r"]
        tx, ty, tw, th = thumb["r"]
        start_x, start_y = tx - sx + tw // 2, ty - sy + th // 2
        target_x = tw // 2 + round(min(6, entry + .25) * (width - tw) / 6)
        send("uidrag OptionsMenu.wnd:SliderHudScale %d %d %d %d" %
             (start_x, start_y, target_x, start_y))
        settle()
        assert find(slider["n"])["v"] == entry

    profile = profile.resolve()
    assert profile.is_relative_to(scratch.resolve()), "Profile must be inside the supplied scratch root"
    state = tree()
    assert str(scratch.resolve()).lower() in state.get("loadedMap", "").lower(), \
        "Run a generated map inside the isolated scratch root before this test"
    status = send("status")
    assert status["inGame"], "A live isolated match is required"
    if any(w["n"] == "OptionsMenu.wnd:SliderHudScale" and not w.get("h") for w in state["windows"]):
        click("OptionsMenu.wnd:ButtonBack")
    resume()
    evidence = []
    # All scale steps, all placement modes and all accents, with live rebuilding.
    for step in range(7):
        open_options()
        scale(step)
        placement, accent = step % 3, step % 3
        combo("OptionsMenu.wnd:ComboBoxHudPlacement", placement)
        combo("OptionsMenu.wnd:ComboBoxHudAccent", accent)
        click("OptionsMenu.wnd:ButtonAccept")
        time.sleep(.5)
        resume()
        picked = send("pick " + select_template)
        assert picked.get("picked", 0) > 0, picked
        settle()
        state = tree()
        commands = [find("ControlBar.wnd:ButtonCommand%02d" % i, state) for i in range(1, 15)]
        assert all(w["r"][2] > 0 and w["r"][3] > 0 for w in commands)
        assert commands[-1]["r"][0] + commands[-1]["r"][2] <= state["display"][0]
        # Any currently visible command must receive input at its own centre.
        assert any(not w.get("h") for w in commands), "The selected object has no command grid"
        for window in commands:
            if window.get("h") or not window["e"]:
                continue
            x, y, w, h = window["r"]
            hit = send("uihit %d %d" % (x + w // 2, y + h // 2))["hits"][0]
            assert hit["hit"] == window["n"], (window, hit)
        preferences = (profile / "Options.ini").read_text()
        for key, value in (("HudScale", step), ("HudPlacement", placement), ("HudAccent", accent)):
            stored = next((line.split("=", 1)[1].strip() for line in preferences.splitlines()
                           if line.split("=", 1)[0].strip() == key), "0")
            assert int(stored) == value, (key, stored, value)
        evidence.append({"scale": step, "placement": placement, "accent": accent,
                         "commands": commands, "state": {k: v for k, v in state.items() if k != "windows"}})
        # Reopening reads the accepted preference rather than retaining widgets.
        open_options()
        assert find("OptionsMenu.wnd:SliderHudScale")["v"] == step
        assert find("OptionsMenu.wnd:ComboBoxHudPlacement")["v"] == placement
        assert find("OptionsMenu.wnd:ComboBoxHudAccent")["v"] == accent
        click("OptionsMenu.wnd:ButtonBack")
        resume()
        print("HUD: scale %d placement %d accent %d passed" % (step, placement, accent), flush=True)
    output.write_text(json.dumps(evidence, indent=2))
    print("HUD: all seven scale preferences, placements, accents and visible command hit targets passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8851)
    parser.add_argument("--scratch-root", type=Path, required=True)
    parser.add_argument("--profile", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--select-template", required=True, help="A local object with a command grid, e.g. RussiaCommandCenter")
    args = parser.parse_args()
    with Control(args.port, timeout=60) as control:
        run(control, args.scratch_root, args.profile, args.output, args.select_template)


if __name__ == "__main__":
    main()
