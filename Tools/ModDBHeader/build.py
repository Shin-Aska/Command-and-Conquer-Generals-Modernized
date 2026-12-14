"""Build the private Windows photo executable from a published Generals Modernized folder.

Run python Tools/ModDBHeader/build.py [path/to/published/game] after windows-game.ps1 Publish.
Only the project runtime and the new map go into the bundle. Retail archives stay installed.
"""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

from coast import HERE, ROOT, make_map


def build(game):
    output = ROOT / "build64/ModDBHeader"
    output.mkdir(parents=True, exist_ok=True)
    compiler = Path(os.environ["WINDIR"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    target = output / "GeneralsModernized-Header.exe"
    with tempfile.TemporaryDirectory(dir=output) as work:
        bundle = Path(work) / "Headland.zip"
        with ZipFile(bundle, "w", ZIP_DEFLATED, compresslevel=4) as archive:
            for filename in ("generals.exe", "libgcc_s_seh-1.dll", "libmcfgthread-2.dll",
                             "avcodec-62.dll", "avformat-62.dll", "avutil-60.dll",
                             "swresample-6.dll", "swscale-9.dll", "Install_Final.bmp",
                             "Portraits/modernizedimageportraits.big"):
                archive.write(game / filename, filename)
            for directory in ("Art", "Data", "Window"):
                for path in sorted((game / directory).rglob("*")):
                    if path.is_file() and path.suffix.lower() != ".big":
                        archive.write(path, path.relative_to(game))
            archive.writestr("Maps/Headland/Headland.map", make_map())
            archive.write(HERE / "map.ini", "Maps/Headland/map.ini")
            archive.write(HERE / "scene.txt", "Scenarios/Headland.txt")
            archive.write(HERE / "camera.txt", "Cinema/Headland.txt")
            archive.write(HERE / "Options.ini", "Profile/Options.ini")
        subprocess.run([compiler, "/nologo", "/optimize+", "/target:winexe", "/platform:x64",
                        f"/out:{target}", f"/resource:{bundle},Headland.zip",
                        f"/win32icon:{ROOT / 'GeneralsMD/Code/Main/Generals.ico'}",
                        "/reference:System.IO.Compression.dll",
                        "/reference:System.IO.Compression.FileSystem.dll",
                        "/reference:System.Drawing.dll", "/reference:System.Windows.Forms.dll",
                        HERE / "Header.cs"], check=True)
    print(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", nargs="?", type=Path, default=Path.home() / "Games/GeneralsModernized")
    build(parser.parse_args().game.resolve())
