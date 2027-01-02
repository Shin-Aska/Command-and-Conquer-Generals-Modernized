#!/usr/bin/env python3
"""Native mod smoke tests with a disposable profile library.

Linux uses ZH_DATA_DIR/zerohour. The UI and bridge tests create their own mods.
Other cases require ZH_MOD_FIXTURES. Windows uses the staged game and WinSteam roots.
"""
import hashlib
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from bigfile import write_archive
from control_client import Control


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as file:
        for data in iter(lambda: file.read(1 << 20), b""):
            result.update(data)
    return result.hexdigest()


def snapshot(root, exclude=None):
    return {p.relative_to(root): digest(p) for p in root.rglob("*")
            if p.is_file() and exclude not in p.parents}


def profile_controls(control, catalog, layered=False):
    """Exercise the actual Options gadgets at the minimum window size."""
    prefix = "OptionsMenu.wnd:"

    def send(command):
        result = control.send(command)
        if not result.get("ok"):
            raise RuntimeError((command, result))
        return result

    def wait_until(predicate):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            ui = {w["n"][len(prefix):]: w for w in send("uitree")["windows"]
                  if w.get("n", "").startswith(prefix)}
            if predicate(ui):
                return ui
            time.sleep(.1)
        raise RuntimeError(("Timed out in Mods", ui.get("ModsStatus"), ui.get("ListboxMods")))

    def click(name):
        result = send("uiclick " + prefix + name)
        if result["at"]["hit"] != prefix + name:
            raise RuntimeError(("Wrong Mods control received click", name, result))

    def select(name, index):
        row = send("uirow " + prefix + name + " " + str(index))
        if not row["shown"] or row["hitRow"] != index:
            raise RuntimeError(("Mods row is not selectable", name, row))
        send("uiclickat %d %d" % (row["x"], row["y"]))

    def check_labels(ui, names):
        for name in names:
            item = ui[name]
            if (not item.get("tx") or "MISSING:" in item["tx"] or item["wh"] > item["r"][3] or
                    (item["t"] == "button" and item["tw"] > item["r"][2])):
                raise RuntimeError(("Clipped or missing Mods text", name, item))

    wait_until(lambda ui: "TabMods" in ui)
    click("TabMods")
    state = wait_until(lambda ui: "TextEntryModName" in ui)
    check_labels(state, ("ButtonModMove", "ButtonModRemove", "ButtonModRestoreDeleted", "ButtonModReclaim"))
    check_labels(state, ("GroupHeadingModsWater", "ModsWaterSummary", "ModsWaterHelp"))
    check_labels(state, ("GroupHeadingModsClouds", "ModsCloudSummary", "ModsCloudHelp"))
    check_labels(state, ("GroupHeadingModsBloomBox", "ModsBloomBoxSummary"))
    summaries = {
        "ComboBoxModWater": ("ModsWaterSummary", "No custom reflections detected"),
        "ComboBoxModClouds": ("ModsCloudSummary", "No custom cloud texture detected"),
        "ComboBoxModBloomBox": ("ModsBloomBoxSummary", "No compatible BloomBox detected"),
    }

    def check_unsupported(ui):
        for name, (summary, text) in summaries.items():
            if ui[name]["e"] or ui[summary].get("tx") != text:
                raise RuntimeError(("Unexpected effect on an INI-only mod", name, ui[name], ui[summary]))

    if layered:
        # The two profiles share their own files. Only Original inherits a cloud tile.
        for row, title in ((1, "Original"), (2, "Sibling"), (1, "Original")):
            select("ListboxMods", row)
            state = wait_until(lambda ui: ui["TextEntryModName"].get("tx") == title and
                               not ui["ModsCloudSummary"].get("tx", "").startswith("Checking"))
            if row == 2:
                check_unsupported(state)
            elif ([bool(state[name]["e"]) for name in summaries] != [False, True, False] or
                  state["ModsCloudSummary"].get("tx") != "Custom cloud texture detected"):
                raise RuntimeError(("Wrong inherited effects", state["ModsCloudSummary"]))
        send("quit")
        return

    check_unsupported(state)
    check_labels(state, ("ModsStatus",))
    if not all(text in state["ModsStatus"]["tx"] for text in ("main menu", "Accept", "next match")):
        raise RuntimeError(("Missing instructions for active mod effects", state["ModsStatus"]))
    # Vanilla also supplies the preferences for a new import.
    select("ListboxMods", 0)
    effects = tuple(summaries)
    state = wait_until(lambda ui: all(ui[name]["e"] for name in effects))
    for name in effects:
        entries = [send("uirow %s%s %d" % (prefix, name, i))["tx"] for i in range(state[name]["rows"])]
        if entries != ["Enabled", "Disabled"] or state[name]["v"] != 0:
            raise RuntimeError(("Unexpected mod effect choices or default", name, entries, state[name]))
    for index in (1, 0):
        for name in effects:
            previous = {other: state[other]["v"] for other in effects if other != name}
            click(name)
            select(name, index)
            state = wait_until(lambda ui: ui[name]["v"] == index)
            if any(state[other]["v"] != value for other, value in previous.items()):
                raise RuntimeError(("Mod effects changed together", name, previous))
    select("ListboxMods", 1)
    state = wait_until(lambda ui: ui["TextEntryModName"].get("tx") == "Original")
    check_unsupported(state)
    if state["ButtonModMove"]["e"]:
        raise RuntimeError("The running mod can be moved")
    for number in (2, 3):
        if number == 3:
            select("ListboxMods", 1)
        wait_until(lambda ui: ui["TextEntryModName"].get("tx") == "Original")
        click("ButtonModClone")
        state = wait_until(lambda ui: ui["ListboxMods"]["rows"] == number + 1)
        if state["TextEntryModName"].get("tx") != "Original (%d)" % number:
            raise RuntimeError(("Ambiguous default clone name", state["TextEntryModName"]))
        # The inactive row uses an asynchronous preview instead of the live mount.
        state = wait_until(lambda ui: not ui["ModsCloudSummary"].get("tx", "").startswith("Checking"))
        check_unsupported(state)
        move = state["ButtonModMove"]
        if not move["e"] or "MISSING:" in move.get("tx", "") or move["tw"] > move["r"][2]:
            raise RuntimeError(("Move Mod is unavailable for an inactive profile", move))

    before = catalog.read_bytes()
    for pane in ("ComboBoxModPriority", "ButtonModParentAdd"):
        if pane == "ButtonModParentAdd":
            click("ButtonModPackages")
        wait_until(lambda ui: pane in ui)
        click("ButtonModRemove")
        state = wait_until(lambda ui: "ListboxModAffected" in ui)
        if (state["ListboxModAffected"]["rows"] != 3 or pane in state or "CheckModErase" not in state or
                not state["ModsStatus"].get("tx") or "MISSING:" in state["ModsStatus"]["tx"] or
                state["ModsStatus"]["wh"] > state["ModsStatus"]["r"][3]):
            raise RuntimeError(("Removal hides dependencies or warning", state["ModsStatus"]))
        check_labels(state, ("ButtonModConfirm", "ButtonModKeep", "ModsRetainedVersions", "CheckModErase"))
        click("CheckModErase")
        wait_until(lambda ui: "permanently" in ui["ModsStatus"].get("tx", "").lower())
        click("ButtonModKeep")
        restored = wait_until(lambda ui: pane in ui and "ListboxModAffected" not in ui)
        if pane == "ComboBoxModPriority":
            check_unsupported(restored)
        if catalog.read_bytes() != before:
            raise RuntimeError("Canceling removal changed the profile library")

    # Back out of recovery without losing the package pane or changing the library.
    click("ButtonModRestoreDeleted")
    state = wait_until(lambda ui: "ListboxModAffected" in ui)
    check_labels(state, ("ButtonModConfirm", "ButtonModKeep", "ModsRetainedVersions", "ModsStatus"))
    if (state["ListboxModAffected"]["rows"] != 1 or "ButtonModParentAdd" in state or
            "CheckModErase" in state or not state["ButtonModConfirm"]["e"]):
        raise RuntimeError(("Invalid recovery preview", state["ModsStatus"]))
    click("ButtonModKeep")
    wait_until(lambda ui: "ButtonModParentAdd" in ui and "ListboxModAffected" not in ui)
    if catalog.read_bytes() != before:
        raise RuntimeError("Leaving recovery changed the library")
    click("ButtonModRestoreDeleted")
    wait_until(lambda ui: "ListboxModAffected" in ui and not ui["ButtonAccept"]["e"])
    click("TabDisplay")
    wait_until(lambda ui: "ListboxMods" not in ui and ui["ButtonAccept"]["e"])
    click("TabMods")
    wait_until(lambda ui: "ButtonModParentAdd" in ui and "ListboxModAffected" not in ui)

    # Remove a clone which shares all its files, then select just that row for
    # recovery. The other deleted profile must stay out of the installed list.
    click("ButtonModRemove")
    wait_until(lambda ui: "ButtonModConfirm" in ui and not ui["CheckModErase"].get("v"))
    click("ButtonModConfirm")
    wait_until(lambda ui: ui["ListboxMods"]["rows"] == 3)
    click("ButtonModRestoreDeleted")
    state = wait_until(lambda ui: "ListboxModAffected" in ui)
    if state["ListboxModAffected"]["rows"] != 2 or state["ButtonModConfirm"]["e"]:
        raise RuntimeError("Recovery must wait for a selection when multiple mods were removed")
    select("ListboxModAffected", 1)
    state = wait_until(lambda ui: ui["ButtonModConfirm"]["e"])
    check_labels(state, ("ModsRetainedVersions", "ModsStatus"))
    click("ButtonModConfirm")
    state = wait_until(lambda ui: ui["ListboxMods"]["rows"] == 4 and "ListboxModAffected" not in ui)
    if (state["TextEntryModName"].get("tx") != "Original (3)" or not state["ButtonModMove"]["e"] or
            catalog.read_bytes() != before):
        raise RuntimeError("Recovery changed the selected launch profile or restored the wrong clone")

    # Reclaim must work without selecting any installed mod or deleting the player's profile.
    select("ListboxMods", 0)
    wait_until(lambda ui: not ui["ButtonModRemove"]["e"] and not ui["ButtonModMove"]["e"] and
               ui["ButtonModReclaim"]["e"])
    packages = catalog.parent / "packages"
    retained = next(packages.glob("*/Data/INI/Removed.ini"))
    for action in ("ButtonModKeep", "ButtonModConfirm"):
        click("ButtonModReclaim")
        state = wait_until(lambda ui: "ListboxModAffected" in ui)
        if (state["ListboxModAffected"]["rows"] != 1 or "CheckModErase" in state or
                not state["ButtonModConfirm"]["e"] or state["ButtonModReclaim"]["e"] or state["ButtonAccept"]["e"] or
                "KiB" not in state["GroupHeadingModsAffected"].get("tx", "") or
                any(state[name]["wh"] > state[name]["r"][3] or "MISSING:" in state[name].get("tx", "")
                    for name in ("ModsStatus", "ModsRetainedVersions", "GroupHeadingModsAffected"))):
            raise RuntimeError(("Invalid reclaim preview", state["ModsStatus"], state["ModsRetainedVersions"]))
        if not retained.exists():
            raise RuntimeError("Preview or Cancel deleted package files")
        select("ListboxModAffected", 0)
        click(action)
        state = wait_until(lambda ui: "ButtonModReclaim" in ui and ui["ButtonModReclaim"]["e"] and
                           "ListboxModAffected" not in ui)
    if "KiB" not in state["ModsStatus"].get("tx", ""):
        raise RuntimeError(("Cleanup did not report the space freed", state["ModsStatus"]))
    if retained.exists() or catalog.read_bytes() != before or not list(packages.glob("*/Data/INI/ProfileProbe.ini")):
        raise RuntimeError("Cleanup missed the removed mod or changed the installed library")
    click("ButtonModRestoreDeleted")
    wait_until(lambda ui: "ListboxModAffected" not in ui and ui["ButtonModRestoreDeleted"]["e"] and
               "import" in ui["ModsStatus"].get("tx", "").lower())
    click("ButtonModReclaim")
    wait_until(lambda ui: "ButtonModReclaim" in ui and "ListboxModAffected" not in ui and
               "KiB" not in ui["ModsStatus"].get("tx", ""))
    send("quit")


def campaign_controls(control, scenario):
    """A story can share the menu with playable operations and real Challenge battles."""
    def wait_for(name):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            tree = control.send("uitree")
            ui = {w["n"]: w for w in tree["windows"]}
            if tree["modal"]:
                raise RuntimeError(("Unexpected campaign chooser", tree["modal"]))
            if not tree["anim"] and name in ui:
                return ui
            time.sleep(.1)
        raise RuntimeError(("Missing campaign control", name, list(ui)))

    def click(name):
        result = control.send("uiclick " + name)
        if result.get("at", {}).get("hit") != name:
            raise RuntimeError(("Unable to click campaign control", name, result))

    menu = "MainMenu.wnd:Button"
    wait_for(menu + "SinglePlayer")
    click(menu + "SinglePlayer")
    ui = wait_for(menu + "USA")
    if scenario != "campaigns":
        # The native transition may reveal an omitted button off screen.
        def rows(windows):
            buttons = sorted((w for w in windows.values() if w["n"].startswith(menu) and w["r"][0] < 800),
                             key=lambda w: w["r"][1])
            return [(w["n"][len(menu):], w["r"]) for w in buttons]

        layout = rows(ui)
        challenge = next(w for w in control.send("uitree all")["windows"] if w["n"] == menu + "Challenge")
        if scenario == "redux":
            expected = ["USA", "China", "GLA", "Skirmish", "CustomMission", "SingleBack"]
            if [name for name, _ in layout] != expected or challenge.get("e"):
                raise RuntimeError(("Incorrect adapted menu", layout))
            # The fixture has different translations for the campaign and Challenge keys.
            if ui[menu + "GLA"]["tx"] != challenge["tx"]:
                raise RuntimeError("The adapter did not supply the third campaign title")
        elif scenario == "no-challenge":
            if challenge["e"] or challenge.get("h") or not 0 <= challenge["r"][0] < 800:
                raise RuntimeError(("Expected a visible, disabled Challenge button", challenge))
        elif not challenge["e"] or challenge.get("h") or challenge["r"][0] >= 800:
            raise RuntimeError(("Lost a playable Challenge", scenario, layout))
        elif scenario == "redux-challenge" and ui[menu + "GLA"]["tx"] != ui[menu + "CustomMission"]["tx"]:
            raise RuntimeError("The adapter replaced a custom campaign title")
        sides = ("GLA",) if scenario == "shared-label" else ("USA", "China", "GLA")
        for side in sides:
            click(menu + side)
            wait_for(menu + "DiffBack")
            click(menu + "DiffBack")
            if rows(wait_for(menu + "SingleBack")) != layout:
                raise RuntimeError(("Campaign rows moved after Back", side))
        if scenario in ("redux", "no-challenge"):
            # Returning from another screen initializes the same layout again.
            click(menu + "Skirmish")
            back = "SkirmishGameOptionsMenu.wnd:ButtonBack"
            wait_for(back)
            click(back)
            wait_for(menu + "SinglePlayer")
            click(menu + "SinglePlayer")
            if rows(wait_for(menu + "SingleBack")) != layout:
                raise RuntimeError("Campaign layout changed after returning from Skirmish")
            if scenario == "no-challenge":
                again = next(w for w in control.send("uitree all")["windows"] if w["n"] == menu + "Challenge")
                if again["e"] or again.get("h"):
                    raise RuntimeError("Challenge availability changed after returning from Skirmish")
        else:
            click(menu + "Challenge")
            wait_for(menu + "Medium")
            click(menu + "Medium")
            wait_for("ChallengeMenu.wnd:GeneralPosition2")
        control.send("quit")
        return
    # Reuse a translated label so the comparison works in every language.
    if ui[menu + "USA"]["tx"] != ui[menu + "CustomMission"]["tx"] or ui[menu + "China"]["e"]:
        raise RuntimeError(("Incorrect campaign buttons", ui[menu + "USA"], ui[menu + "China"]))
    fallback = ui[menu + "GLA"].get("tx", "")
    if not fallback or "MISSING:" in fallback:
        raise RuntimeError(("Missing fallback campaign label", fallback))
    # Exercise the browser on a non-Reborn profile with no preview or faction art.
    label = ui[menu + "Chapters"].get("tx", "")
    if not label or "MISSING:" in label:
        raise RuntimeError(("Missing chapter button label", label))
    click(menu + "Chapters")
    browser = "ChaptersMenu.wnd:"
    ui = wait_for(browser + "ButtonLesson")
    if ui[browser + "ButtonMissing"]["e"] or not ui[browser + "ButtonStart"]["e"]:
        raise RuntimeError("The browser did not skip an unavailable campaign")
    click(browser + "ButtonLesson")
    ui = wait_for(browser + "ListboxMap")
    if ui[browser + "ListboxMap"]["rows"] != 2 or not ui[browser + "ButtonStart"]["e"]:
        raise RuntimeError("Missing linked chapters or unavailable opener")
    row = control.send("uirow " + browser + "ListboxMap 1")
    if not row.get("shown") or row.get("hitRow") != 1:
        raise RuntimeError(("Missing second chapter", row))
    control.send("uiclickat %d %d" % (row["x"], row["y"]))
    if wait_for(browser + "ButtonStart")[browser + "ButtonStart"]["e"]:
        raise RuntimeError("Can launch a chapter with a missing map")
    click(browser + "ButtonBack")
    wait_for(menu + "SinglePlayer")
    click(menu + "SinglePlayer")
    wait_for(menu + "TRAINING")
    for side in ("USA", "GLA", "TRAINING"):
        click(menu + side)
        wait_for(menu + "DiffBack")
        click(menu + "DiffBack")
        wait_for(menu + "Challenge")
    click(menu + "Challenge")
    wait_for(menu + "Medium")
    click(menu + "Medium")
    position = "ChallengeMenu.wnd:GeneralPosition"
    ui = wait_for(position + "0")
    playable = {name for name, button in ui.items() if name.startswith(position) and button["e"]}
    if playable != {position + "0", position + "2"}:
        raise RuntimeError(("Incorrect campaign availability", playable))
    click(position + "0")
    if not wait_for("ChallengeMenu.wnd:ButtonPlay")["ChallengeMenu.wnd:ButtonPlay"]["e"]:
        raise RuntimeError("Cannot start an ordinary mission from the Challenge menu")
    control.send("quit")


def write_campaigns(path, scenario):
    def campaign(name, label, challenge=False, opponent="", missing=False, tutorial=False):
        lines = ["Campaign " + name, "  CampaignNameLabel " + label, "  FirstMission Start",
                 "  IsChallengeCampaign " + ("yes" if challenge else "no"), "  Mission Start",
                 r"    Map " + (r"Maps\Missing\Missing.map" if missing else r"Maps\MD_USA01\MD_USA01.map")]
        if name == "China" and scenario == "campaigns":
            lines.insert(1, "  ChapterButton = ButtonMissing")
        if tutorial:
            lines[1:1] = ["  MenuSlot = TRAINING", "  ChapterButton = ButtonLesson"]
            lines.extend(["    NextMission Last", "  End", "  Mission Last", r"    Map Maps\Missing\Missing.map"])
        if opponent:
            lines.append("    GeneralName " + opponent)
        return "\n".join(lines + ["  END", "END", ""])

    if scenario == "no-challenge":
        # Stock names can open the retail campaign chooser when both games
        # are installed. Give each story a mod title to test its own menu.
        path.write_text("".join(campaign(side, "GUI:CustomMission") for side in ("USA", "China", "GLA")))
        return
    if scenario != "campaigns":
        # Only the unrelated mod reuses the Challenge caption in Campaign.ini.
        # A playable persona need not be the first one in ChallengeMode.ini.
        label = {"shared-label": "GUI:Generals_Challenge", "redux": "CAMPAIGN:GLA",
                 "redux-challenge": "GUI:CustomMission"}[scenario]
        path.write_text(campaign("USA", "CAMPAIGN:USA") + campaign("China", "CAMPAIGN:China") +
                        campaign("GLA", label) +
                        ("" if scenario == "redux" else campaign("CHALLENGE_2", "CAMPAIGN:USA")))
        if scenario.startswith("redux"):
            archive = "00_CCRARDXART.gib" if scenario == "redux" else "00_CCTDRDXART.tdr"
            faction = "Allied/AlliedBuilding.ini" if scenario == "redux" else "GDI/GDIBuilding.ini"
            marker = path.parent / "Object" / faction
            marker.parent.mkdir(parents=True, exist_ok=True)
            marker.write_text("; faction buildings\n")
            write_archive(path.parents[2] / archive, [(r"Data\INI\Campaign.ini", path)], report=False)
            path.unlink()
        return

    path.write_text(campaign("USA", "GUI:CustomMission") +
                    campaign("GLA", "CAMPAIGN:UntranslatedStory") +
                    campaign("China", "CAMPAIGN:China", missing=True) +
                    campaign("Lesson", "GUI:CustomMission", tutorial=True) +
                    campaign("CHALLENGE_0", "CAMPAIGN:USA") +
                    campaign("CHALLENGE_1", "CAMPAIGN:GLA", challenge=True) +
                    campaign("CHALLENGE_2", "CAMPAIGN:China", challenge=True, opponent="GUI:BioNameEntry_Pos1") +
                    campaign("CHALLENGE_3", "CAMPAIGN:USA", missing=True))


def write_chapter_layout(path):
    """A minimal layout the test mod can supply without replacing the main menu."""
    def window(kind, name, bounds, extra=""):
        x, y, right, bottom = bounds
        return (f"WINDOW\n WINDOWTYPE = {kind};\n"
                f" SCREENRECT = UPPERLEFT: {x} {y}, BOTTOMRIGHT: {right} {bottom}, CREATIONRESOLUTION: 800 600;\n"
                f' NAME = "ChaptersMenu.wnd:{name}";\n STATUS = ENABLED;\n STYLE = {kind};\n'
                ' FONT = NAME: "Arial", SIZE: 12, BOLD: 0;\n' + extra)

    path.parent.mkdir(parents=True)
    text = ("FILE_VERSION = 2;\nSTARTLAYOUTBLOCK\n LAYOUTINIT = ChaptersMenuInit;\n"
            " LAYOUTUPDATE = ChaptersMenuUpdate;\n LAYOUTSHUTDOWN = ChaptersMenuShutdown;\nENDLAYOUTBLOCK\n")
    text += window("USER", "ChaptersMenuParent", (0, 0, 800, 600),
                   ' SYSTEMCALLBACK = "ChaptersMenuSystem";\n INPUTCALLBACK = "ChaptersMenuInput";\n')
    for index, name in enumerate(("ButtonMissing", "ButtonLesson", "ButtonStart", "ButtonBack")):
        x = 40 + 180 * index
        text += "CHILD\n" + window("PUSHBUTTON", name, (x, 40, x + 160, 80)) + "END\n"
    text += "CHILD\n" + window("SCROLLLISTBOX", "ListboxMap", (40, 120, 620, 400),
        " LISTBOXDATA = LENGTH: 1, AUTOSCROLL: 0, AUTOPURGE: 0, SCROLLBAR: 0, "
        "MULTISELECT: 0, COLUMNS: 1, FORCESELECT: 1;\n")
    path.write_text(text + "END\nENDALLCHILDREN\nEND\n")


def run_mod_ui(game, manager, overlay, scenario):
    data = os.environ.get("ZH_DATA_DIR")
    if not data or not (Path(data) / "zerohour").is_dir():
        print("Requires a Zero Hour test installation")
        return 77
    root = Path(data).absolute() / "zerohour"
    with tempfile.TemporaryDirectory(prefix="mod-ui-") as tmp:
        user, source = Path(tmp) / "user", Path(tmp) / "Original"
        user.mkdir()
        (source / "Data/INI").mkdir(parents=True)
        prepare = [manager, "--prepare-game-test", user, source]
        profiles = scenario in ("profiles", "layered")
        if not profiles:
            write_campaigns(source / "Data/INI/Campaign.ini", scenario)
            if scenario == "campaigns":
                write_chapter_layout(source / "Window/Menus/ChaptersMenu.wnd")
        elif scenario == "layered":
            (source / "Data/INI/ProfileProbe.ini").write_text("; child profile\n")
            prepare = [manager, "--prepare-effects-test", user, source]
        else:
            (source / "Data/INI/ProfileProbe.ini").write_text("; profile controls\n")
            removed = Path(tmp) / "Removed"
            (removed / "Data/INI").mkdir(parents=True)
            (removed / "Data/INI/Removed.ini").write_text(";" * 8192)
            prepare.append(removed)
        env = dict(os.environ, ZH_USER_DATA_DIR=str(user), ZH_UNATTENDED="1")
        subprocess.run(prepare, env=env, check=True)
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        command = [game, "-root", root, "-overlay", overlay, "-control", str(port),
                   "-quickstart", "-noshellmap", "-multiInstance", "-noaudio",
                   "-offscreen", "-win", "-xres", "800", "-yres", "600",
                   "-logPrefix", "profiles%d" % os.getpid()]
        if profiles:
            command.append("-optionsmenu")
        with subprocess.Popen(command, cwd=tmp, env=env) as child:
            try:
                deadline = time.monotonic() + 120
                while child.poll() is None and time.monotonic() < deadline:
                    try:
                        connection = Control(port=port, timeout=30)
                        break
                    except ConnectionRefusedError:
                        time.sleep(.1)
                else:
                    raise RuntimeError("Mod UI did not start")
                with connection:
                    if not profiles:
                        campaign_controls(connection, scenario)
                    else:
                        profile_controls(connection, user / "generals-modernized/Mods.ini", scenario == "layered")
                return child.wait(timeout=30)
            finally:
                if child.poll() is None:
                    child.kill()


def run_headless(game, overlay, user, root, tag, args, frames, *, save_at=None, expect_refusal=False):
    prefix = "gm%d%s" % (os.getpid(), tag)
    log = game.parent / (prefix + "DebugLogFile.txt")
    command = [game, "-headless", "-quickstart", "-noshellmap", "-multiInstance",
               "-noFPSLimit", "-maxframes", str(frames), "-logPrefix", prefix]
    if sys.platform != "win32":
        command += ["-root", root, "-overlay", overlay]
    if save_at:
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        command += ["-control", str(port)]
    env = dict(os.environ, ZH_USER_DATA_DIR=str(user), ZH_UNATTENDED="1")
    with subprocess.Popen(command + args, cwd=game.parent, env=env) as child:
        try:
            if save_at:
                deadline = time.monotonic() + 120
                while time.monotonic() < deadline and child.poll() is None:
                    try:
                        with Control(port=port) as control:
                            reply = control.send("saveat %d ModTest" % save_at)
                            if not reply.get("saveat"):
                                raise RuntimeError(reply)
                        break
                    except ConnectionRefusedError:
                        time.sleep(.01)
            exit_code = child.wait(timeout=240)
            if exit_code and not (expect_refusal and exit_code == 1):
                raise RuntimeError("%s failed, see %s" % (tag, log))
        finally:
            if child.poll() is None:
                child.kill()
    text = log.read_text(errors="replace")
    crc = re.search(r"HEADLESS CRC: (0x[0-9a-fA-F]+) at frame %d\b" % frames, text)
    if save_at and not re.search(r"ModTest saved at frame %d\b" % save_at, text):
        raise RuntimeError("Missing scheduled save in %s" % log)
    if not crc and not expect_refusal:
        raise RuntimeError("Missing checksum at frame %d in %s" % (frames, log))
    return log, text, crc.group(1) if crc else None


def bridge_save(game, manager, overlay, root):
    """Check the landmark bridges and preplaced Firebases across a GLA 1 save and reload."""
    with tempfile.TemporaryDirectory(prefix="bridge-save-") as tmp:
        user, source = Path(tmp) / "user", Path(tmp) / "Bridges"
        user.mkdir()
        # solo.ini keeps the mission's own map.ini intact. Leave IsBridge on
        # both landmark bridges, but remove the KindOf tags from their template.
        rules = source / "Maps/MD_GLA01/solo.ini"
        rules.parent.mkdir(parents=True)
        rules.write_text("Object EuropeanLandmarkBridge\n"
                         "  IsBridge = Yes\n"
                         "  KindOf = STRUCTURE IMMOBILE\n"
                         "End\n")
        subprocess.run([manager, "--prepare-game-test", user, source], check=True)
        live = ["-noaudio", "-file", r"Maps\MD_GLA01\MD_GLA01.map"]
        load = ["-noaudio", "-loadsave", "ModTest.sav"]

        def check(tag, args, save_at=None):
            log, text, crc = run_headless(game, overlay, user, root, tag, args, 300, save_at=save_at)
            if "Loading solo.ini" not in text or text.count("Xfer Object EuropeanLandmarkBridge id=") != 2:
                raise RuntimeError("Expected the override and two landmark bridges in %s" % log)
            # Both Firebases receive a map transform before their drawables exist.
            # Deferring garrison stations must keep both buildings in the save.
            if text.count("Xfer Object AmericaFireBase id=") != 2:
                raise RuntimeError("Expected both preplaced Firebases in %s" % log)
            if "past the save's object counter" in text:
                raise RuntimeError("Temporary objects survived the load, see %s" % log)
            return crc

        uninterrupted = check("BridgeLive", live, save_at=120)
        restored = check("BridgeLoad", load)
        if uninterrupted != restored:
            raise RuntimeError("Bridge save diverged at frame 300: %s vs %s" % (uninterrupted, restored))
        print("Bridge save and uninterrupted game match at frame 300:", restored)


def run(game, manager, overlay, user, source, roots):
    shock = source.name == "ShockWaveV1201.zip"
    reborn = source.name == "Zero_Hour_Reborn_Omega_1.08_Setup.exe"
    name = "ShockWave" if shock else "Reborn" if reborn else "ROTR"
    original = digest(source)
    retail = [snapshot(root) for root in roots]
    mod_id = subprocess.check_output([manager, "--prepare-game-test", user, source], text=True).strip()
    library = user / "generals-modernized"
    profile = library / "profiles" / mod_id
    for sentinel in ["Save/ModTest.sav", "Replays/00000000.rep", "Hotkeys.ini"]:
        path = user / sentinel
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(b"Vanilla sentinel")
    vanilla = snapshot(user, library)
    frames = 3000

    def match(tag, args, save=False):
        log, text, crc = run_headless(game, overlay, user, roots[0], name + tag,
                                      ["-lanlobby"] + args if save else args, frames,
                                      save_at=750 if save else None, expect_refusal=tag.startswith("mismatch"))
        if tag.startswith("mismatch"):
            refusal = ("replay requires different mod content" if tag == "mismatch" else
                       "refused a save with different mod content")
            if refusal not in text or crc or "AmericaSupplyCenter.UpgradeCameo1=None" not in text:
                raise RuntimeError("Missing %s refusal, see %s" % (tag, log))
            return
        if save and ("network switches on the line dropped" not in text or
                     any(building not in text for building in buildings)):
            raise RuntimeError("Missing mod result in %s" % log)
        if ("AmericaSupplyCenter.UpgradeCameo1=Upgrade_AmericaSupplyLines" not in text or
                not re.search(r"MOD SOURCES checked [1-9][0-9]*, mismatches 0\b", text)):
            raise RuntimeError("Incorrect mod priority in %s" % log)
        if reborn and "MOD COMMAND AirF_SpecialPowerShortcutUSA slot 27 = Command_SelectAircraftCarriersFromShortcut" not in text:
            raise RuntimeError("Reborn slot 27 missing in %s" % log)
        return crc

    if shock:
        game_map = ["-map", r"Maps\Barren Badlands [SHW]\Barren Badlands [SHW].map"]
        factions = ("FactionAmericaArmorGeneral", "FactionGLASalvageGeneral")
        buildings = ("Armor_AmericaCommandCenter", "Salv_GLACommandCenter")
    elif reborn:
        game_map = ["-randommap", "0", "2"]
        factions = ("FactionAmericaAirForceGeneral", "FactionChinaTankGeneral")
        buildings = ("AirF_AmericaCommandCenter", "Tank_ChinaCommandCenter")
    else:
        game_map = ["-randommap", "0", "2"]
        # ROTR reuses these two Zero Hour identifiers for Russia and the ECA.
        factions = ("FactionAmericaLaserGeneral", "FactionAmericaSuperWeaponGeneral")
        buildings = ("RussiaCommandCenter", "EuropeCommandCenter")
    live = match("live", game_map + ["-autoskirmish", "2", "-aidiff", "brutal", "-seed", "0", "-observer",
                                    "-side", "0", factions[0], "-side", "1", factions[1]], True)
    (profile / "Replays/00000000.rep").rename(profile / "Replays/ModTest.rep")
    if not (profile / "Save/ModTest.sav").is_file():
        raise RuntimeError("No profile save")
    replay = match("replay", ["-replay", "ModTest"])
    load = match("load", ["-loadsave", "ModTest.sav"])
    if snapshot(user, library) != vanilla or digest(source) != original:
        raise RuntimeError("Vanilla, game installation or download changed")
    if not live == replay == load:
        raise RuntimeError("CRC mismatch: live %s, replay %s, load %s" % (live, replay, load))
    print("%s, live/replay/load identical at frame %d: %s" % (name, frames, live), flush=True)
    # Use a throwaway Vanilla directory to test a replay manually copied across profiles.
    copied = user / "Replays/OtherMod.rep"
    copied.write_bytes((profile / "Replays/ModTest.rep").read_bytes())
    match("mismatch", ["-vanilla", "-replay", "OtherMod"])
    (user / "Save/ModTest.sav").write_bytes((profile / "Save/ModTest.sav").read_bytes())
    match("mismatchSave", ["-vanilla", "-loadsave", "ModTest.sav"])
    if [snapshot(root) for root in roots] != retail:
        raise RuntimeError("Retail files changed")


if __name__ == "__main__":
    if sys.argv[4:] in (["--profiles"], ["--campaigns"]):
        scenarios = ("profiles", "layered") if sys.argv[4] == "--profiles" else (
            "campaigns", "redux", "redux-challenge", "shared-label", "no-challenge")
        for scenario in scenarios:
            result = run_mod_ui(*(Path(x).resolve() for x in sys.argv[1:4]), scenario)
            if result:
                sys.exit(result)
        sys.exit(0)
    bridge = sys.argv[4:] == ["--bridge-save"]
    if sys.platform != "win32" and not os.environ.get("ZH_DATA_DIR"):
        print("Requires a Zero Hour test installation")
        sys.exit(77)
    if not bridge and not os.environ.get("ZH_MOD_FIXTURES"):
        print("Private fixtures unavailable")
        sys.exit(77)
    game, manager, overlay = (Path(x).resolve() for x in sys.argv[1:4])
    if sys.platform == "win32":
        paths = subprocess.check_output([manager, "--steam-roots"], cwd=game.parent, encoding="utf-8").splitlines()
        if len(paths) != 2 or not all(paths):
            print("Both game installations are required by the Windows standalone test")
            sys.exit(77)
        roots = list(map(Path, paths))
    else:
        roots = [Path(os.environ["ZH_DATA_DIR"]).resolve() / "zerohour"]
        other = roots[0].parent / "generals"
        if other.is_dir():
            roots.append(other)
    if not all(root.is_dir() for root in roots):
        raise RuntimeError("Missing retail data")
    if bridge:
        bridge_save(game, manager, overlay, roots[0])
        sys.exit(0)
    for download in ("Zero_Hour_Reborn_Omega_1.08_Setup.exe", "ShockWaveV1201.zip", "ROTRBeta_185.zip"):
        with tempfile.TemporaryDirectory(prefix="gm-game-") as tmp:
            run(game, manager, overlay, Path(tmp),
                Path(os.environ["ZH_MOD_FIXTURES"]).resolve() / download, roots)
