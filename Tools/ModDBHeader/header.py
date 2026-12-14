#!/usr/bin/env python3
"""Run the Generals Modernized Headland photo scene with Python 3.

Use F12 for additional shots, or --capture for one unattended 4K session.
The normal game installation and player profile are left untouched.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from zipfile import ZipFile

from screenshots import export


HERE = Path(__file__).resolve().parent
ARCHIVE = getattr(__loader__, "archive", None)
WINDOWS = os.name == "nt"
EXE = "generals.exe" if WINDOWS else "generals"
BUILD = HERE.parent.parent / ("build64" if WINDOWS else "build-linux")
OUTPUT = Path(ARCHIVE).resolve().parent if ARCHIVE else BUILD / "ModDBHeader"
DEFAULT_GAME = Path.home() / "Games/GeneralsModernized"
if not WINDOWS and (not ARCHIVE or (OUTPUT.parent / "GeneralsModernized").is_dir()):
    DEFAULT_GAME = OUTPUT.parent / "GeneralsModernized"


def stage_scene(studio):
    # Only source runs and the packager need the map writer from the checkout.
    from coast import make_map

    folder = studio / "Maps/Headland"
    folder.mkdir(parents=True)
    (folder / "Headland.map").write_bytes(make_map())
    for source, target in (("map.ini", "Maps/Headland/map.ini"),
                           ("scene.txt", "Scenarios/Headland.txt"),
                           ("camera.txt", "Cinema/Headland.txt"),
                           ("Options.ini", "Profile/Options.ini")):
        (studio / target).parent.mkdir(exist_ok=True)
        shutil.copyfile(HERE / source, studio / target)


def stage_game(game, studio):
    # Use only the published runtime and project overlay. Never bundle GameData,
    # the player's files, or optional retail archives from an installation.
    if (game / "generals.exe").is_file():
        overlay = game
        for name in ("generals.exe", "libgcc_s_seh-1.dll", "libmcfgthread-2.dll",
                     "avcodec-62.dll", "avformat-62.dll", "avutil-60.dll",
                     "swresample-6.dll", "swscale-9.dll"):
            shutil.copyfile(game / name, studio / name)
    elif (game / "bin/generals").is_file():
        overlay = game / "share/generals-modernized/overlay"
        shutil.copyfile(game / "bin/generals", studio / "generals")
    elif (game / "generals").is_file():
        overlay = game / "overlay"
        shutil.copyfile(game / "generals", studio / "generals")
    else:
        raise ValueError(f"No Generals Modernized executable found in {game}")

    shutil.copyfile(overlay / "Install_Final.bmp", studio / "Install_Final.bmp")
    portraits = Path("Portraits/modernizedimageportraits.big")
    if (overlay / portraits).is_file():
        (studio / "Portraits").mkdir()
        shutil.copyfile(overlay / portraits, studio / portraits)
    for name in ("Art", "Data", "Window"):
        shutil.copytree(overlay / name, studio / name, copy_function=shutil.copyfile,
                        ignore=lambda _, names: [n for n in names if n.lower().endswith(".big")])


def window_units():
    if WINDOWS:
        import ctypes
        from ctypes.wintypes import RECT

        bounds = RECT()
        user32 = ctypes.windll.user32
        user32.SetProcessDPIAware()
        if not user32.SystemParametersInfoW(48, 0, ctypes.byref(bounds), 0):  # SPI_GETWORKAREA
            return 80
        width, height = bounds.right - bounds.left, bounds.bottom - bounds.top
    else:
        try:
            import tkinter
        except ImportError:
            return 80  # 1280x720 without Tk
        try:
            screen = tkinter.Tk()
            screen.withdraw()
            width, height = screen.winfo_screenwidth(), screen.winfo_screenheight()
            screen.destroy()
        except tkinter.TclError:
            return 80
    units = min((width - 32) // 16, (height - 56) // 9)
    return min(160, max(64, units // 4 * 4))


def launch(studio, shots, capture, freecam, root):
    profile = studio / "Profile"
    units = 240 if capture else window_units()
    command = [str(studio / EXE), "-win", "-multiInstance", "-nomultiplayer", "-noaudio",
               "-quickstart", "-noshellmap", "-nochroma", "-noDynamicLOD", "-particlecap", "5000",
               "-msaa", "2", "-map", str(Path("Maps/Headland/Headland.map")), "-autoskirmish", "2",
               "-takeover", "-observer", "-side", "0", "FactionAmerica", "-side", "1",
               "FactionChinaTankGeneral", "-seed", "4", "-scenario", "Headland", "-screenshot",
               "104", "-xres", str(units * 16), "-yres", str(units * 9)]
    command += (["-freecam", "1000", "300", "189", "90", "-11.5"] if freecam
                else ["-cinema", "Headland"])
    if root:
        command += ["-root", str(root.resolve())]
    if not WINDOWS:
        (studio / EXE).chmod(0o755)  # ZIP extraction does not restore executable bits.
        command += ["-overlay", str(studio)]

    env = dict(os.environ, ZH_USER_DATA_DIR=str(profile), ZH_UNATTENDED="1",
               ZH_SUN_SHADOW_CAPTURE_CLOCK="logic")
    startup = None
    if capture:
        command += ["-maxframes", "135", "-turbo"]
        if WINDOWS:
            startup = subprocess.STARTUPINFO()
            startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            startup.wShowWindow = subprocess.SW_HIDE
        else:
            env["ZH_HIDDEN_WINDOW"] = "1"

    count = 0
    with subprocess.Popen(command, cwd=studio, env=env, startupinfo=startup) as game:
        try:
            while game.poll() is None:
                try:
                    game.wait(timeout=0.4)
                except subprocess.TimeoutExpired:
                    count += export(profile, shots)
        finally:
            if game.poll() is None:
                game.kill()
    count += export(profile, shots, final=True)
    if game.returncode:
        raise RuntimeError(f"Generals Modernized exited with code {game.returncode}")
    if capture and not count:
        raise RuntimeError("The game exited without saving a screenshot")


def run(args):
    output = args.output.resolve()
    shots = output / "Screenshots"
    shots.mkdir(parents=True, exist_ok=True)
    studio = Path(tempfile.mkdtemp(prefix="Headland-", dir=output))
    try:
        if ARCHIVE:
            with ZipFile(ARCHIVE) as bundle:
                bundle.extractall(studio)
        else:
            stage_scene(studio)
        root = args.root
        if (studio / "generals.exe").exists() or (studio / "generals").exists():
            if args.game:
                raise ValueError("This bundle already includes a game runtime")
        else:
            game = (args.game or DEFAULT_GAME).resolve()
            stage_game(game, studio)
            if not root and (game / "GameData/INIZH.big").is_file():
                root = game / "GameData"
        if not (studio / EXE).is_file():
            raise ValueError(f"This platform needs a native game build containing {EXE}")
    except BaseException:
        shutil.rmtree(studio)
        raise
    try:
        launch(studio, shots, args.capture, args.freecam, root)
    except BaseException:
        print(f"Kept the game logs and private profile in {studio}", file=sys.stderr)
        raise
    shutil.rmtree(studio)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", nargs="?", type=Path,
                        help=f"published game folder, if separate (default {DEFAULT_GAME})")
    parser.add_argument("--root", type=Path, help="Zero Hour data folder, if not auto-detected")
    parser.add_argument("--output", type=Path, default=OUTPUT,
                        help=f"parent of the Screenshots directory (default {OUTPUT})")
    parser.add_argument("--freecam", action="store_true", help="use the free camera")
    parser.add_argument("--capture", action="store_true", help="capture at 3840x2160 and exit")
    try:
        run(parser.parse_args())
    except (OSError, RuntimeError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
