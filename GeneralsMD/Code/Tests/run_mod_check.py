#!/usr/bin/env python3
"""Native mod smoke tests with a disposable profile library.

Linux uses ZH_DATA_DIR/zerohour. The --profiles case creates its own mod.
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


def profile_controls(control, catalog):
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
        send("uiclick " + prefix + name)

    wait_until(lambda ui: "TabMods" in ui)
    click("TabMods")
    wait_until(lambda ui: "TextEntryModName" in ui)
    for number in (2, 3):
        if number == 3:
            row = send("uirow " + prefix + "ListboxMods 1")
            if not row["shown"] or row["hitRow"] != 1:
                raise RuntimeError(("Original profile is not selectable", row))
            send("uiclickat %d %d" % (row["x"], row["y"]))
        wait_until(lambda ui: ui["TextEntryModName"].get("tx") == "Original")
        click("ButtonModClone")
        state = wait_until(lambda ui: ui["ListboxMods"]["rows"] == number + 1)
        if state["TextEntryModName"].get("tx") != "Original (%d)" % number:
            raise RuntimeError(("Ambiguous default clone name", state["TextEntryModName"]))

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
        click("ButtonModCancel")
        wait_until(lambda ui: pane in ui and "ListboxModAffected" not in ui)
        if catalog.read_bytes() != before:
            raise RuntimeError("Canceling removal changed the profile library")
    send("quit")


def run_profile_ui(game, manager, overlay):
    data = os.environ.get("ZH_DATA_DIR")
    if not data or not (Path(data) / "zerohour").is_dir():
        print("Requires a Zero Hour test installation")
        return 77
    root = Path(data).absolute() / "zerohour"
    with tempfile.TemporaryDirectory(prefix="mod-ui-") as tmp:
        user, source = Path(tmp) / "user", Path(tmp) / "Original"
        user.mkdir()
        (source / "Data/INI").mkdir(parents=True)
        (source / "Data/INI/ProfileProbe.ini").write_text("; profile controls\n")
        env = dict(os.environ, ZH_USER_DATA_DIR=str(user), ZH_UNATTENDED="1")
        subprocess.run([manager, "--prepare-game-test", user, source], env=env, check=True)
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        command = [game, "-root", root, "-overlay", overlay, "-control", str(port),
                   "-quickstart", "-noshellmap", "-multiInstance", "-noaudio", "-optionsmenu",
                   "-offscreen", "-win", "-xres", "800", "-yres", "600",
                   "-logPrefix", "profiles%d" % os.getpid()]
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
                    raise RuntimeError("Options did not start")
                with connection:
                    profile_controls(connection, user / "generals-modernized/Mods.ini")
                return child.wait(timeout=30)
            finally:
                if child.poll() is None:
                    child.kill()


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
        prefix = "gm%d%s%s" % (os.getpid(), name, tag)
        log = game.parent / (prefix + "DebugLogFile.txt")
        command = [game, "-headless", "-quickstart", "-noshellmap", "-multiInstance",
                   "-noFPSLimit", "-maxframes", str(frames), "-logPrefix", prefix]
        if sys.platform != "win32":
            command += ["-root", roots[0], "-overlay", overlay]
        if save:
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                port = sock.getsockname()[1]
            command += ["-control", str(port), "-lanlobby"]
        env = dict(os.environ, ZH_USER_DATA_DIR=str(user))
        with subprocess.Popen(command + args, cwd=game.parent, env=env) as child:
            try:
                if save:
                    deadline = time.monotonic() + 120
                    while time.monotonic() < deadline and child.poll() is None:
                        try:
                            with Control(port=port) as control:
                                reply = control.send("saveat 750 ModTest")
                                if not reply.get("saveat"):
                                    raise RuntimeError(reply)
                            break
                        except ConnectionRefusedError:
                            time.sleep(.05)
                exit_code = child.wait(timeout=240)
                if exit_code and not (tag.startswith("mismatch") and exit_code == 1):
                    raise RuntimeError("%s failed, see %s" % (tag, log))
            finally:
                if child.poll() is None:
                    child.kill()
        text = log.read_text(errors="replace")
        crc = re.search(r"HEADLESS CRC: (0x[0-9a-fA-F]+) at frame %d\b" % frames, text)
        if tag.startswith("mismatch"):
            refusal = ("replay requires different mod content" if tag == "mismatch" else
                       "refused a save with different mod content")
            if refusal not in text or crc or "AmericaSupplyCenter.UpgradeCameo1=None" not in text:
                raise RuntimeError("Missing %s refusal, see %s" % (tag, log))
            return
        if not crc or (save and ("ModTest saved at frame 750" not in text or
                                "network switches on the line dropped" not in text or
                                any(building not in text for building in buildings))):
            raise RuntimeError("Missing mod result in %s" % log)
        if ("AmericaSupplyCenter.UpgradeCameo1=Upgrade_AmericaSupplyLines" not in text or
                not re.search(r"MOD SOURCES checked [1-9][0-9]*, mismatches 0\b", text)):
            raise RuntimeError("Incorrect mod priority in %s" % log)
        if reborn and "MOD COMMAND AirF_SpecialPowerShortcutUSA slot 27 = Command_SelectAircraftCarriersFromShortcut" not in text:
            raise RuntimeError("Reborn slot 27 missing in %s" % log)
        return crc.group(1)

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
    if sys.argv[4:] == ["--profiles"]:
        sys.exit(run_profile_ui(*(Path(x).resolve() for x in sys.argv[1:4])))
    if not os.environ.get("ZH_MOD_FIXTURES") or (sys.platform != "win32" and not os.environ.get("ZH_DATA_DIR")):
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
    for download in ("Zero_Hour_Reborn_Omega_1.08_Setup.exe", "ShockWaveV1201.zip", "ROTRBeta_185.zip"):
        with tempfile.TemporaryDirectory(prefix="gm-game-") as tmp:
            run(game, manager, overlay, Path(tmp),
                Path(os.environ["ZH_MOD_FIXTURES"]).resolve() / download, roots)
