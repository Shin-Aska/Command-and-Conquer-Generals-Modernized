"""Run with python -m unittest discover -s Tools/ModDBHeader."""

import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile
import zlib

from build import build
from screenshots import export


def bitmap():
    # 64x36 with distinct blue values per row, stored bottom-up.
    pixels = b"".join(bytes((y, 7, 42)) * 64 for y in reversed(range(36)))
    return struct.pack("<2sI4xIIiiHH24x", b"BM", 54 + len(pixels), 54, 40, 64, 36, 1, 24) + pixels


class HeaderTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        self.shots = self.work / "Screenshots"
        self.shots.mkdir()

    def test_exports_complete_frames_and_handles_reused_names(self):
        source = self.work / "sshot001.bmp"
        source.write_bytes(bitmap()[:-1])
        self.assertEqual(export(self.work, self.shots), 0)
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            export(self.work, self.shots, final=True)
        for _ in range(2):
            source.write_bytes(bitmap())
            os.utime(source, (1700000000, 1700000000))
            self.assertEqual(export(self.work, self.shots), 1)
            self.assertFalse(source.exists())
        self.assertEqual(len(list(self.shots.iterdir())), 6)
        for path in self.shots.glob("*-raw.bmp"):
            self.assertEqual(path.read_bytes(), bitmap())
        for suffix, start, height in (("full", 0, 36), ("header", 9, 16)):
            png = next(self.shots.glob(f"*-{suffix}.png")).read_bytes()
            self.assertEqual(struct.unpack_from(">II", png, 16), (64, height))
            pixels = zlib.decompress(png[png.index(b"IDAT") + 4:])
            expected = b"".join(b"\0" + bytes((42, 7, y)) * 64 for y in range(start, start + height))
            self.assertEqual(pixels, expected)

    def test_python_package(self):
        build(None, self.work)
        with ZipFile(next(self.work.glob("*.pyz"))) as bundle:
            self.assertIn("__main__.py", bundle.namelist())
            self.assertEqual(bundle.read("Maps/Headland/Headland.map")[:4], b"CkMp")
            self.assertIn(b"StaticGameLOD = Ultra", bundle.read("Profile/Options.ini"))
            self.assertFalse(any(p.endswith((".big", ".exe", "generals")) for p in bundle.namelist()))

    @unittest.skipIf(os.name == "nt", "uses a POSIX executable as a stand-in for the Linux game")
    def test_linux_package_and_external_runtime(self):
        game = self.work / "Published game"
        overlay = game / "share/generals-modernized/overlay"
        for name in ("Art", "Data", "Window", "Portraits"):
            (overlay / name).mkdir(parents=True)
        (overlay / "Install_Final.bmp").touch()
        (overlay / "Portraits/modernizedimageportraits.big").touch()
        (overlay / "Data/retail.BIG").touch()
        (game / "GameData").mkdir()
        (game / "GameData/INIZH.big").touch()
        (game / "bin").mkdir()
        (game / "bin/generals").write_text("""#!/usr/bin/env python3
import os, sys
from pathlib import Path
def value(flag):
    return sys.argv[sys.argv.index(flag) + 1]
profile = Path(os.environ['ZH_USER_DATA_DIR'])
assert profile == Path.cwd() / 'Profile' and (profile / 'Options.ini').is_file()
assert Path(value('-overlay')) == Path.cwd() and Path(value('-root')).name == 'GameData'
assert Path('Maps/Headland/Headland.map').is_file() and Path('Scenarios/Headland.txt').is_file()
assert Path('Portraits/modernizedimageportraits.big').is_file() and not Path('Data/retail.BIG').exists()
assert value('-xres') == '3840' and value('-yres') == '2160' and value('-screenshot') == '104'
assert value('-cinema') == 'Headland' and os.environ['ZH_HIDDEN_WINDOW'] == '1'
""" + f"(profile / 'sshot001.bmp').write_bytes({bitmap()!r})\n")
        for embedded in (False, True):
            build(game if embedded else None, self.work)
            app = next(self.work.glob("*.pyz"))
            args = ["--root", game / "GameData"] if embedded else [game]
            subprocess.run([sys.executable, app, *args, "--capture"], cwd=self.work, check=True)
        self.assertEqual(len(list(self.shots.glob("*-header.png"))), 2)
        self.assertFalse((game / "Profile").exists())
        self.assertFalse(list(self.work.glob("Headland-*")))
