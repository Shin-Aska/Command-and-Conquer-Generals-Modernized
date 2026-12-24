#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise HUD options and hit targets in an already running isolated match.

Launch the candidate with -hiddenwindow -control and an isolated ZH_USER_DATA_DIR.
The options menu needs a display with the requested resolution available.
Pass its scratch root and active profile explicitly. No game assets are required
by this driver, and no installed profile is opened or modified by the driver.
"""
import argparse
from itertools import combinations
import json
from pathlib import Path
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from control_client import Control


def run(control, scratch, profile, output, select_template, power_selector=None):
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

    def check_targets(windows, display):
        for window in windows:
            if window.get("h"):
                continue
            x, y, w, h = window["r"]
            assert 0 <= x < x + w <= display[0] and 0 <= y < y + h <= display[1], window
            if window["e"]:
                hit = send("uihit %d %d" % (x + w // 2, y + h // 2))["hits"][0]
                assert hit["hit"] == window["n"], (window, hit)

    def check_separation(windows):
        for first, second in combinations(windows, 2):
            x, y, w, h = first["r"]
            a, b, width, size = second["r"]
            assert x + w <= a or a + width <= x or y + h <= b or b + size <= y, (first, second)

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
        target_x = tw // 2 + round(entry * (width - tw) / 37)
        send("uidrag OptionsMenu.wnd:SliderHudScale %d %d %d %d" %
             (start_x, start_y, target_x, start_y))
        settle()
        state = tree()
        assert find(slider["n"], state)["v"] == entry
        if entry:
            assert find("OptionsMenu.wnd:ValueHudScale", state)["tx"] == f"{15 + 5 * entry}%"

    profile = profile.resolve()
    assert profile.is_relative_to(scratch.resolve()), "Profile must be inside the supplied scratch root"
    state = tree()
    assert str(scratch.resolve()).lower() in state.get("loadedMap", "").lower(), \
        "Run a generated map inside the isolated scratch root before this test"
    status = send("status")
    assert status["inGame"], "A live isolated match is required"
    initial_display = state["display"]
    if any(w["n"] == "OptionsMenu.wnd:SliderHudScale" and not w.get("h") for w in state["windows"]):
        click("OptionsMenu.wnd:ButtonBack")
    resume()
    evidence = []
    # Cover Auto, both endpoints, and the six sizes from earlier builds.
    # The slider uses positions while Options.ini stores percentages.
    layouts = [(0, 0, 0), (20, 0, 2), (75, 2, 1), (80, 1, 0), (85, 2, 2),
               (90, 0, 2), (95, 1, 1), (100, 2, 0), (200, 1, 0)]
    for percent, placement, accent in layouts:
        step = (percent - 20) // 5 + 1 if percent else 0
        open_options()
        if not percent:
            # The track has to reach every stop even at the minimum resolution.
            for position in range(1, 38):
                scale(position)
        scale(step)
        combo("OptionsMenu.wnd:ComboBoxHudPlacement", placement)
        combo("OptionsMenu.wnd:ComboBoxHudAccent", accent)
        click("OptionsMenu.wnd:ButtonAccept")
        time.sleep(.5)
        resume()
        picked = send("pick " + select_template)
        assert picked.get("picked", 0) > 0, picked
        settle()
        state = tree()
        assert state["display"] == initial_display, "Changing the HUD resized the game window"
        # Include the extra columns in mods such as Contra. Keep checking that
        # every stock slot exists even when a selection leaves some slots empty.
        prefix = "ControlBar.wnd:ButtonCommand"
        slots = {int(w["n"][len(prefix):]): w for w in state["windows"]
                 if w["n"].startswith(prefix) and w["n"][len(prefix):].isdigit()}
        assert set(range(1, 15)) <= slots.keys(), slots.keys()
        commands = [slots[i] for i in sorted(slots)]
        assert all(w["r"][2] > 0 and w["r"][3] > 0 for w in commands)
        assert commands[-1]["r"][0] + commands[-1]["r"][2] <= state["display"][0]
        # Any currently visible command must receive input at its own centre.
        assert any(not w.get("h") for w in commands), "The selected object has no command grid"
        utilities = [find("ControlBar.wnd:" + name, state) for name in
                     ("ButtonOptions", "ButtonIdleWorker", "ButtonPlaceBeacon",
                      "PopupCommunicator", "ButtonLarge", "ButtonGeneral")]
        check_targets(commands + utilities, state["display"])
        if placement == 2 and state["display"][0] * 9 >= state["display"][1] * 16:
            # A native mod bar can be perfectly clickable. Verify that these
            # are the Unified sockets even when the source WND is 16:9.
            height = state["display"][1]
            scaled = (height * percent + 50) // 100
            general = find("ControlBar.wnd:ButtonGeneral", state)
            money = find("ControlBar.wnd:MoneyDisplay", state)
            assert abs(general["r"][2] - scaled * 72 / 600) <= 1.1, general
            assert abs(money["r"][2] - scaled * 118 / 600) <= 1.1, money

            # Check unoccupied slots too. A different selection can populate
            # those slots without going through the layout code again.
            check_separation(commands + utilities)

            # Pro bars paint the shortcut frame outside the icon's hit box.
            # The frame must clear the promotions button as well.
            for window in state["windows"]:
                if "GenPowersShortcutBar" in window["n"] and ":ButtonParent" in window["n"] and not window.get("h"):
                    x, y, w, h = window["r"]
                    assert y + h <= general["r"][1], (window, general)

            parent = "GeneralsExpPoints.wnd:GenExpParent"
            click("ControlBar.wnd:ButtonGeneral")
            menu = tree()
            panel = find(parent, menu)
            assert not panel.get("h")
            left, top, width, panel_height = panel["r"]
            assert 0 <= top < top + panel_height <= money["r"][1], (panel, money)
            assert 0 <= left < left + width <= menu["display"][0], panel
            # A native panel can pass the input checks too. Require the Unified
            # frame, its header button and all visible choices inside the plate.
            assert width == (392 * max(scaled, min(height, 540)) + 300) // 600, panel
            assert abs(2 * left + width - menu["display"][0]) <= 2, panel
            ranks = [w for w in menu["windows"] if not w.get("h")
                     and w["n"].startswith("GeneralsExpPoints.wnd:ButtonRank")]
            assert ranks, panel
            done = "GeneralsExpPoints.wnd:ButtonExit"
            close = find(done, menu)
            assert not close.get("h") and close["e"], close
            assert close["r"][1] + close["r"][3] < min(w["r"][1] for w in ranks), close
            choices = ranks + [close]
            for choice in choices:
                x, y, w, h = choice["r"]
                assert left <= x < x + w <= left + width and top <= y < y + h <= top + panel_height, choice
            check_separation(choices)
            check_targets(choices, menu["display"])
            click(done)
            assert find(parent).get("h")

            if power_selector:
                # Some mods expose a separate menu of powers provided by
                # other objects. Clicking its selector must populate the grid.
                selector = find(power_selector)
                assert selector["e"] and not selector.get("h"), selector
                check_targets([selector], state["display"])
                click(power_selector)
                powers = [w for w in tree()["windows"] if w["n"].startswith(prefix) and not w.get("h")]
                assert powers, "The selector opened an empty powers menu"
                assert {w["n"] for w in powers} != {w["n"] for w in commands if not w.get("h")}, \
                    "The selected unit's commands are still showing"
                check_targets(powers, state["display"])
                assert send("pick " + select_template).get("picked", 0) > 0
                settle()
            names = ("ButtonLarge", "MoneyDisplay", "WinUAttack", "PowerWindow",
                     "LeftHUD", "ButtonCommand01", "RightHUD")

            def rects():
                current = tree()
                return {name: find("ControlBar.wnd:" + name, current)["r"] for name in names}

            before = rects()
            click("ControlBar.wnd:ButtonLarge")
            low = rects()
            for name in ("ButtonLarge", "MoneyDisplay", "WinUAttack", "PowerWindow"):
                assert low[name][1] + low[name][3] <= height, (name, low[name])
            for name in ("LeftHUD", "ButtonCommand01", "RightHUD"):
                assert low[name][1] >= height, (name, low[name])
            click("ControlBar.wnd:ButtonLarge")
            assert rects() == before, "Restoring the bar moved a control"
        elif percent in (20, 200):
            # A screen-height offset can raise a tiny bar or drop a large
            # restore button offscreen. Check the collapsed state itself.
            toggle = "ControlBar.wnd:ButtonLarge"
            cash = "ControlBar.wnd:MoneyDisplay"
            names = (toggle, cash, prefix + "01")
            before = {name: find(name, state)["r"] for name in names}
            click(toggle)
            low = tree()
            check_targets([find(toggle, low)], low["display"])
            for name in (toggle, cash):
                _, y, _, h = find(name, low)["r"]
                assert before[name][1] < y and y + h <= low["display"][1], (name, y, h)
            assert find(prefix + "01", low)["r"][1] >= low["display"][1]
            click(toggle)
            restored = tree()
            assert {name: find(name, restored)["r"] for name in names} == before
        preferences = (profile / "Options.ini").read_text()
        for key, value in (("HudScale", percent), ("HudPlacement", placement), ("HudAccent", accent)):
            stored = next((line.split("=", 1)[1].strip() for line in preferences.splitlines()
                           if line.split("=", 1)[0].strip() == key), "0")
            assert int(stored) == value, (key, stored, value)
        evidence.append({"scale": percent, "placement": placement, "accent": accent,
                         "commands": commands, "state": {k: v for k, v in state.items() if k != "windows"}})
        # Reopening reads the accepted preference rather than retaining widgets.
        open_options()
        assert find("OptionsMenu.wnd:SliderHudScale")["v"] == step
        assert find("OptionsMenu.wnd:ComboBoxHudPlacement")["v"] == placement
        assert find("OptionsMenu.wnd:ComboBoxHudAccent")["v"] == accent
        click("OptionsMenu.wnd:ButtonBack")
        resume()
        print("HUD: scale %s placement %d accent %d passed" %
              (f"{percent}%" if percent else "Auto", placement, accent), flush=True)
    output.write_text(json.dumps(evidence, indent=2))
    print("HUD: scale preferences, placements, accents and visible command hit targets passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8851)
    parser.add_argument("--scratch-root", type=Path, required=True)
    parser.add_argument("--profile", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--select-template", required=True, help="A local object with a command grid, e.g. RussiaCommandCenter")
    parser.add_argument("--power-selector", help="A visible menu shortcut, e.g. GenPowersShortcutBarUS.wnd:ButtonCommand1 for Contra Air Force")
    args = parser.parse_args()
    with Control(args.port, timeout=60) as control:
        run(control, args.scratch_root, args.profile, args.output, args.select_template, args.power_selector)


if __name__ == "__main__":
    main()
