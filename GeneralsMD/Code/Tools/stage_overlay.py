# Copyright 2026. Additional terms under GNU GPL section 7 apply: see LICENSE.md.
"""Stage the shared Generals Modernized release overlay. See stage-overlay.sh for the POSIX package."""
import argparse
import filecmp
from fnmatch import fnmatchcase
import os
from pathlib import Path
import re
import shutil
import tempfile
import sys
from portrait_pack import PACK_RELATIVE, SOURCE_RELATIVE, source_members, assemble_pack


# Paths are relative to Code/Data, using the same case as the tracked source files.
EXCLUDED = """
INI/AIDataReforged.ini
INI/AnnouncerReforged.ini
INI/AodReforged.ini
INI/ApocalypseReforged.ini
INI/BalanceReforged.ini
INI/CommandSetReforged.ini
INI/EvaReforged.ini
INI/FixesReforged.ini
INI/MultiplayerReforged.ini
INI/ObjectCreationListReforged.ini
INI/PlayerTemplateReforged.ini
INI/RankReforged.ini
INI/ScienceReforged.ini
INI/SpecialPowerReforged.ini
INI/TalentsReforged.ini
INI/TurkiyeReforged.ini
INI/TurkiyeWeaponReforged.ini
INI/UpgradeReforged.ini
INI/VoiceReforged.ini
INI/WeaponReforged.ini
INI/Mouse.ini
INI/ControlBarSchemeReforged.ini
INI/ControlBarProReforged.ini
Window/ControlBar.wnd
Window/GeneralsExpPoints.wnd
Window/GenPowersShortcutBarGLA.wnd
Window/GenPowersShortcutBarChina.wnd
Window/GenPowersShortcutBarUS.wnd
Window/ControlBarPopupDescription.wnd
Window/Menus/MainMenu.wnd
Window/Menus/HDAssetsMenu.wnd
Window/Menus/GameModeBox.wnd
INI/WindowTransitionsReforged.ini
Window/InGameChat.wnd
Window/Menus/Victorious.wnd
Window/Menus/RCBuddyRequestMenu.wnd
Window/Menus/QuitMenu.wnd
Window/Menus/RCGameDetailsMenu.wnd
Window/Menus/QuitMessageBox.wnd
Window/Menus/PopupSaveLoad.wnd
Window/Menus/EstablishConnectionsScreen.wnd
Window/Menus/MessageBox.wnd
Window/Menus/RCNonBuddiesMenu.wnd
Window/Menus/DownloadMenu.wnd
Window/Menus/RCLocalPlayerMenu.wnd
Window/Menus/QuitNoSave.wnd
Window/Menus/LocalDefeat.wnd
Window/Menus/ObserverQuit.wnd
Window/Menus/ReplayMenu.wnd
Window/Menus/ChallengeMenu.wnd
Window/Menus/RCNoProfileMenu.wnd
Window/Menus/Defeat.wnd
Window/Menus/WOLBuddyOverlay.wnd
Window/Menus/SaveLoad.wnd
Window/Menus/RCBuddiesMenu.wnd
Window/Menus/PopupReplay.wnd
Window/Menus/LanMapSelectMenu.wnd
Window/Menus/WOLMapSelectMenu.wnd
Window/Menus/SkirmishMapSelectMenu.wnd
Window/Menus/SkirmishGameOptionsMenu.wnd
Window/Menus/LanGameOptionsMenu.wnd
Window/Menus/GameSpyGameOptionsMenu.wnd
Window/Diplomacy.wnd
Window/Menus/LanLobbyMenu.wnd
Window/Menus/PopupHostGame.wnd
Window/Menus/PopupJoinGame.wnd
Window/Menus/DisconnectScreen.wnd
Window/Menus/CreditsMenu.wnd
Window/Menus/WOLWelcomeMenu.wnd
Window/Menus/WOLCustomLobby.wnd
Window/Menus/WOLQuickMatchMenu.wnd
Window/Menus/GameSpyLoginProfile.wnd
Window/Menus/WOLLadderScreen.wnd
Window/Menus/PopupPlayerInfo.wnd
Cursors/Reforged*.ani
INI/MappedImages/*/ReforgedHud*.ini
INI/MappedImages/*/ReforgedBar*.ini
INI/MappedImages/*/ReforgedFactionPortraits.ini
INI/MappedImages/*/TRCameos.ini
INI/MappedImages/*/TRPowers.ini
INI/MappedImages/*/TRUpgrades.ini
INI/MappedImages/*/*Turkiye*
INI/MappedImages/*/*Talents*
INI/MappedImages/*/ReforgedHud*DirectStrike.ini
INI/MappedImages/*/ReforgedModeArt.ini
Art/W3D/[Tt][Rr]*
Art/W3D/[Zz][Bb]*
Art/W3D/LWFORT*
Art/W3D/LWTOWER*
Art/Textures/[Tt][Rr]*
Art/Textures/[Zz][Bb]*
Art/Textures/ZHCA_TR*
Art/Textures/LWFort_*
Art/Textures/ReforgedHud*
Art/Textures/ReforgedBar*
Art/Textures/ReforgedFactionPortraits.*
Art/Textures/ReforgedHud*DirectStrike*
Art/Textures/ReforgedModeArt*
""".split()
DATA_ENTRIES = ("INI", "Patch.str", "ModStrings", "Cursors", "Scripts", "Turkish", "German", "Ukrainian", "Russian", "French")
ROOT_ENTRIES = ("Install_Final.bmp", "Art/Textures", "Art/W3D", "Window")
DEV_ENTRIES = ("Scenarios", "Cinema")
RETIRED_LABEL = re.compile(rb'(?mi)^[^\s"/]+:[^\s"]*(?:Turkiye|Apocalypse|DirectStrike|LaneWar|Aod|Talent)[^\s"]*[ \t]*\r?\n')
LABEL_END = re.compile(rb'(?mi)^END[ \t]*(?:\r?\n|$)')


def string_overlay(source):
    data = source.read_bytes()
    kept = []
    offset = 0
    for label in RETIRED_LABEL.finditer(data):
        end = LABEL_END.search(data, label.end())
        if end is None:
            raise ValueError(f"Unterminated string block in {source}")
        kept.append(data[offset:label.start()])
        offset = end.end()
    return b"".join(kept) + data[offset:]


def copy_asset(source, dest, entry):
    content = None
    if entry == "INI":
        # The multiplayer CRC includes the carriage return on each INI line.
        content = re.sub(rb"(?<!\r)\n", b"\r\n", source.read_bytes())
    elif entry in DATA_ENTRIES and source.suffix.lower() == ".str":
        content = string_overlay(source)
    if dest.is_file():
        if content is None and filecmp.cmp(source, dest, shallow=False):
            return
        if content is not None and content == dest.read_bytes():
            return
    dest.parent.mkdir(parents=True, exist_ok=True)
    # Older private packages may hardlink retail files. Replace the directory entry
    # instead of modifying the data in a linked Steam file.
    with tempfile.NamedTemporaryFile(dir=dest.parent, delete=False) as temp:
        name = temp.name
    try:
        if content is None:
            shutil.copyfile(source, name)
        else:
            Path(name).write_bytes(content)
        shutil.copymode(source, name)
        os.replace(name, dest)
    finally:
        if os.path.exists(name):
            os.unlink(name)


def stage(data, out, update_package=False, dev_only=False, native_d3d=False, require_portraits=False):
    data = data.resolve(strict=True)
    out = out.resolve()
    if out == data or data in out.parents or out in data.parents:
        raise ValueError(f"Source and package directories overlap: {data}, {out}")
    parts = [part.lower() for part in out.parts]
    if update_package and ("steamapps", "common") in zip(parts, parts[1:]):
        raise ValueError(f"Choose a private package outside Steam: {out}")
    if not dev_only and not (data / "INI").is_dir():
        raise ValueError(f"Missing overlay masters: {data / 'INI'}")
    portrait_source = data.parent / SOURCE_RELATIVE
    if not dev_only:
        if portrait_source.exists() or require_portraits:
            source_members(portrait_source, require_coverage=require_portraits)
        else:
            print(f"Portrait artwork unavailable in this partial checkout: {portrait_source}", file=sys.stderr)
    entries = DEV_ENTRIES if dev_only else DATA_ENTRIES + ROOT_ENTRIES
    # Earlier Windows builds published unfiltered masters. Remove only known managed
    # paths. Preserve differing copies outside the package, including edited layouts.
    obsolete = ("Audio",) + DEV_ENTRIES if update_package else ()
    if native_d3d:
        entries += ("dx11shaders.shipped",)
    elif update_package:
        obsolete += ("dx11shaders.shipped",)
    backup = None

    def retire(dest, source):
        nonlocal backup
        dest.resolve().relative_to(out)
        if source.is_file() and filecmp.cmp(source, dest, shallow=False):
            dest.unlink()
            return
        if backup is None:
            backup = Path(tempfile.mkdtemp(prefix=out.name + "-old-overlay-", dir=out.parent))
            print(f"Preserving older overlay files in {backup}")
        saved = backup / dest.relative_to(out)
        saved.parent.mkdir(parents=True, exist_ok=True)
        dest.replace(saved)

    for entry in entries + obsolete:
        folder = data / entry
        target = out / ("Data" if entry in DATA_ENTRIES or entry == "Audio" else "") / entry
        if folder.is_dir():
            sources = (p for p in folder.rglob("*") if p.is_file())
        elif folder.is_file():
            sources = (folder,)
        else:
            continue
        if folder.is_dir() and entry not in obsolete:
            target.resolve().relative_to(out)
            target.mkdir(parents=True, exist_ok=True)
        for source in sources:
            dest = target / source.relative_to(folder) if folder.is_dir() else target
            dest.resolve().relative_to(out)
            relative = source.relative_to(data).as_posix()
            excluded = entry in obsolete or any(fnmatchcase(relative, rule) for rule in EXCLUDED)
            if excluded and update_package and dest.is_file():
                retire(dest, source)
            elif not excluded and not source.name.startswith("._"):
                copy_asset(source, dest, entry)

        # A retired variant may already have disappeared from the masters since the
        # last publication. Keep it recoverable but out of the game's search path.
        if update_package and target.is_dir() and entry in entries:
            for dest in target.rglob("*"):
                if not dest.is_file():
                    continue
                source = folder / dest.relative_to(target)
                if not source.exists() and any(fnmatchcase(source.relative_to(data).as_posix(), rule)
                                               for rule in EXCLUDED):
                    retire(dest, source)

    if not dev_only:
        portrait_target = out / PACK_RELATIVE
        if portrait_source.is_dir():
            assemble_pack(portrait_target, portrait_source)
        elif update_package and portrait_target.is_file():
            retire(portrait_target, portrait_source)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("out", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--update-package", action="store_true")
    mode.add_argument("--dev-only", action="store_true")
    parser.add_argument("--native-d3d", action="store_true", help="stage the native renderer's shader archive")
    parser.add_argument("--require-portraits", action="store_true", help="release gate: require the finished portrait pack")
    args = parser.parse_args()
    stage(args.data, args.out, args.update_package, args.dev_only, args.native_d3d, args.require_portraits)
