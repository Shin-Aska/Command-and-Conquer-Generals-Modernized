#!/usr/bin/env python3
"""Package the Headland scene as a single Python application.

Run python Tools/ModDBHeader/build.py [published-game-folder] to include a
native runtime, or use --scene-only for one file usable on Windows and Linux.
Run python generals-modernized-header.pyz [game-folder] --capture to take a shot.
Retail game data stays in its original installation in both modes.
"""

import argparse
from pathlib import Path
import shutil
import tempfile
import zipapp

from header import DEFAULT_GAME, HERE, OUTPUT, stage_game, stage_scene


def build(game, output):
    output.mkdir(parents=True, exist_ok=True)
    target = output / "generals-modernized-header.pyz"
    with tempfile.TemporaryDirectory(dir=output) as work:
        studio = Path(work) / "Headland"
        stage_scene(studio)
        if game:
            stage_game(game, studio)
        shutil.copyfile(HERE / "header.py", studio / "__main__.py")
        shutil.copyfile(HERE / "screenshots.py", studio / "screenshots.py")
        package = Path(work) / target.name
        zipapp.create_archive(studio, package, interpreter="/usr/bin/env python3", compressed=True)
        package.replace(target)
    print(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("game", nargs="?", type=Path, help=f"published game (default {DEFAULT_GAME})")
    source.add_argument("--scene-only", action="store_true", help="leave the native runtime separate")
    parser.add_argument("--output", type=Path, default=OUTPUT, help="directory for the Python application")
    args = parser.parse_args()
    try:
        build(None if args.scene_only else args.game or DEFAULT_GAME, args.output.resolve())
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
