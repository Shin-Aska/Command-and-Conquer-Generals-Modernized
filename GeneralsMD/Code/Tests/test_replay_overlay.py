#!/usr/bin/env python3
"""Ship the playback strip and transfer fallback while retaining native menu layouts."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


CODE = Path(__file__).resolve().parents[1]
PLAYBACK = "Window/ReplayControl.wnd"
TRANSFER = "Window/DiplomacyTransfer.wnd"
ARCHIVE_LAYOUTS = (
    "Window/Menus/ReplayMenu.wnd",
    "Window/Menus/PopupReplay.wnd",
    "Window/ControlBar.wnd",
    "Window/GeneralsExpPoints.wnd",
    "Window/Diplomacy.wnd",
    "Window/InGameChat.wnd",
    "Window/Menus/MainMenu.wnd",
    "Window/Menus/GameModeBox.wnd",
    "Window/Menus/SaveLoad.wnd",
    "Window/Menus/PopupSaveLoad.wnd",
    "Window/Menus/MessageBox.wnd",
    "Window/Menus/ChallengeMenu.wnd",
    "Window/Menus/SkirmishGameOptionsMenu.wnd",
)


class ReplayOverlay(unittest.TestCase):
    def test_playback_and_transfer_fallback_preserve_native_layouts(self):
        with tempfile.TemporaryDirectory(prefix="replay-overlay-") as temporary:
            work = Path(temporary)
            data = work / "Data"
            (data / "INI").mkdir(parents=True)
            playback = data / PLAYBACK
            playback.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(CODE / "Data" / PLAYBACK, playback)
            shutil.copyfile(CODE / "Data" / TRANSFER, data / TRANSFER)
            for relative in ARCHIVE_LAYOUTS:
                target = data / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text("stale layout: must resolve from the installed archive\n")
            (data / "Scenarios").mkdir()
            (data / "Scenarios" / "example.ini").write_text("development scenario\n")

            overlay = work / "overlay"
            subprocess.run(["bash", str(CODE / "Tools/stage-overlay.sh"), str(data), "", str(overlay)], check=True)
            self.assertEqual({str(path.relative_to(overlay)) for path in overlay.rglob("*.wnd")}, {PLAYBACK, TRANSFER})
            self.assertEqual((overlay / PLAYBACK).read_bytes(), playback.read_bytes())
            self.assertEqual((overlay / TRANSFER).read_bytes(), (CODE / "Data" / TRANSFER).read_bytes())

            # Development uses the same normal overlay. Its supplemental overlay stays scenario-only.
            supplemental = work / "overlay-dev"
            subprocess.run(["bash", str(CODE / "Tools/stage-overlay.sh"), str(data), "", str(supplemental), "--dev"], check=True)
            self.assertFalse((supplemental / "Window").exists())
            self.assertTrue((supplemental / "Scenarios/example.ini").is_file())


if __name__ == "__main__":
    unittest.main()
