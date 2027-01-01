#!/usr/bin/env python3
"""Local TreeDogwood1 comparison for the Linux SDL build.

    python3 GeneralsMD/Code/Tools/tree_preview/preview.py --nature '/path/to/!0_NewNature.big'
    # Reuse both local references to render light and full canopies.
    python3 GeneralsMD/Code/Tools/tree_preview/preview.py --canopy
    # Edit either file in build-linux/tree-preview/edit, then run only the trial.
    python3 GeneralsMD/Code/Tools/tree_preview/preview.py --trial

Only two named members of the installed mod are read. The output includes user
assets and stays in the local build directory. No active profile is needed.
"""
import argparse
import base64
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import bigfile
from cloud_preview import generate_map
from tree_preview.dogwood import build_canopy, model_data

MODEL = "Art/W3D/PTDogwod01.w3d"
SHEET = "Art/Terrain/PTDogwod01.tga"
MAP = "Maps/TreeStudy/TreeStudy.map"
TREE_ANGLE = -0.32896703481674194  # TreeDogwood1 1123, MD_USA01
OPTIONS = """StaticGameLOD = Custom
ClassicGraphics = no
DynamicLOD = no
EnhancedGrass = 0
EnhancedTrees = yes
GroundFoliage = no
HemiAmbient = yes
UseCloudMap = no
UseLightMap = yes
LeafLightingMotion = yes
Anisotropy = 16
MSAA = 2
ShowTrees = yes
TreeSway = no
TextureFilter = 2
TextureReduction = 0
ShowNetBox = no
ShadowQuality = 2
ShadowsForProps = yes
UseShadowVolumes = yes
UseShadowDecals = yes
TerrainRelief = no
InternalHdr = yes
Resolution = 1440 900
"""


def member(archive, path):
    with archive.open("rb") as f:
        for key, offset, size in bigfile._read_index(f):
            if key.replace("\\", "/").lower() == path.lower():
                f.seek(offset)
                return f.read(size)
    raise ValueError(f"{path} missing from {archive}")


def add_dogwood(writer):
    with writer.chunk("Object", 3):
        for value in (640.0, 640.0, 0.0, TREE_ANGLE):
            writer.real(value)
        writer.integer(0)
        writer.ascii("TreeDogwood1")
        writer.dictionary({"originalOwner": "teamPlyrCivilian", "uniqueID": "TreeDogwood1 1123",
                           "objectInitialHealth": 100, "objectEnabled": True, "objectPowered": True})


def encoded(data):
    return base64.b64encode(data).decode("ascii")


def describe(model, texture):
    # Both shipped tree sheets are 32-bit uncompressed BGRA with a bottom-left origin.
    size, height, bits, flags = struct.unpack_from("<HHBB", texture, 12)
    start = 18 + texture[0]
    if (texture[1:3] != b"\x00\x02" or bits != 32 or flags & 48 or height != size
            or size not in (64, 128, 256, 512) or len(texture) < start + size*size*4):
        raise ValueError("Use a square 32-bit uncompressed bottom-left TGA (64, 128, 256 or 512 px)")
    return dict(**model_data(model), size=size, pixels=encoded(texture[start:start+size*size*4]))


def render(build, root, folder, model, texture):
    overlay = folder / "overlay"
    overlay.mkdir()
    # Mount the normal engine data without writing into any of its directories.
    for src in (build / "overlay").iterdir():
        if src.name not in ("Art", "Maps"):
            (overlay / src.name).symlink_to(src)
    for src in (build / "overlay/Art").glob("*/*"):
        dst = overlay / "Art" / src.parent.name / src.name
        if dst.relative_to(overlay).as_posix().lower() not in (MODEL.lower(), SHEET.lower()):
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.symlink_to(src)
    for path, data in ((MAP, generate_map.build_map(add_objects=add_dogwood)), (MODEL, model), (SHEET, texture)):
        dst = overlay / path
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(data)

    # Neutral ground keeps the terrain atlas size and backdrop identical in both runs.
    ground = overlay / "Art/TerrainHD/TXDirt01a.tga"
    ground.parent.mkdir(parents=True, exist_ok=True)
    if ground.is_symlink():
        ground.unlink()
    ground.write_bytes(struct.pack("<BBB9xHHBB", 0, 0, 2, 256, 256, 24, 0)
                       + bytes((119, 130, 133)) * (256*256))
    user = folder / "user"
    user.mkdir()
    (user / "Options.ini").write_text(OPTIONS)
    env = {k: v for k, v in os.environ.items() if not k.startswith("ZH_")}
    env.update(ZH_USER_DATA_DIR=str(user), ZH_UNATTENDED="1", ZH_AUDIO_BACKEND="null",
               ZH_OFFSCREEN_HZ="0", SDL_GPU_DRIVER="vulkan", ZH_SUN_SHADOW_CAPTURE_CLOCK="logic")
    # Match the direction of the refinery view. The crop contains no exact camera metadata.
    az, el, distance = math.radians(207), math.radians(31), 87
    pos = (640-distance*math.cos(el)*math.cos(az), 640-distance*math.cos(el)*math.sin(az),
           37.5+17+distance*math.sin(el))
    prefix = f"tree_study_{os.getpid()}_"
    command = [str(build / "generals"), "-root", str(root), "-overlay", str(overlay),
               "-offscreen", "-multiInstance", "-noaudio", "-win", "-xres", "1440", "-yres", "900",
               "-quickstart", "-noshellmap", "-nologo", "-novideo", "-noFPSLimit", "-noshroud",
               "-cinema", "tree", "-freecam", *map(str, pos), "207", "-31", "-turbo", "-screenshot",
               "48", "-maxframes", "51", "-logPrefix", prefix, "-map", MAP, "-autoskirmish", "2",
               "-takeover", "-seed", "1", "-side", "0", "FactionAmerica", "-side", "1", "FactionChina",
               "-observer"]
    result = subprocess.run(command, cwd=folder, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=120)
    log = build / (prefix + "DebugLogFile.txt")
    text = log.read_text(errors="replace") if log.exists() else ""
    shot = user / "sshot001.bmp"
    if (result.returncode or not shot.exists() or "TREETYPE 0: PTDogwod01" not in text
            or "TREETYPE 1:" in text or "NewNature.big" in text):
        raise RuntimeError(f"Check {log}\n{result.stdout[-1600:].decode(errors='replace')}")
    for suffix in ("DebugLogFile.txt", "DebugLogFilePrev.txt"):
        (build / (prefix + suffix)).unlink(missing_ok=True)
    # Lossless format conversion only. The page can also display native BMPs directly.
    if shutil.which("magick"):
        png = subprocess.check_output(["magick", str(shot), "-strip", "png24:-"])
        return "data:image/png;base64," + encoded(png)
    return "data:image/bmp;base64," + encoded(shot.read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=Path, default=HERE.parents[3] / "build-linux")
    parser.add_argument("--root", type=Path, help="Zero Hour directory with ZH_Generals")
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--nature", type=Path, help="Path to the HD nature BIG")
    source.add_argument("--trial", action="store_true", help="Render the local edit pair against the cached HD reference")
    source.add_argument("--canopy", action="store_true", help="Compare lighter and fuller crowns for both trees")
    args = parser.parse_args()
    build = args.build.resolve()
    root = (args.root or build / "play-root").resolve()
    out = build / "tree-preview"
    edit = out / "edit"
    edit.mkdir(parents=True, exist_ok=True)
    cache = out / "references.json"
    if not args.nature and not cache.exists():
        parser.error("Render the references first with --nature")
    records = {} if args.nature else json.loads(cache.read_text())

    def capture(key, model, sheet):
        start = time.monotonic()
        info = describe(model, sheet)
        with tempfile.TemporaryDirectory(dir=out) as scratch:
            info["image"] = render(build, root, Path(scratch), model, sheet)
        records[key] = info
        print(f"{key}  {len(info['indices'])//3} triangles  {info['size']} px  {time.monotonic()-start:.2f} s")

    if args.trial:
        capture("trial", (edit / Path(MODEL).name).read_bytes(), (edit / Path(SHEET).name).read_bytes())
    elif args.canopy:
        # Reuse the exact source files, even when the mod is unmounted or edit/ has changed.
        for key in ("original", "hd"):
            if "source" not in records[key]:
                parser.error("Refresh the references with --nature to cache the source meshes")
            model, sheet = map(base64.b64decode, records[key]["source"])
            for level in ("light", "full"):
                generated = build_canopy(model, full=level == "full")
                variant = key + "_" + level
                capture(variant, generated, sheet)
                # The browser can reuse the original sheet for both variants.
                del records[variant]["pixels"]
                folder = out / "canopy" / key / level
                folder.mkdir(parents=True, exist_ok=True)
                (folder / Path(MODEL).name).write_bytes(generated)
                (folder / Path(SHEET).name).write_bytes(sheet)
    else:
        for key, models, sheets in (("original", root / "ZH_Generals/W3D.big", root / "TerrainZH.big"),
                                    ("hd", args.nature, args.nature)):
            model, sheet = member(models, MODEL), member(sheets, SHEET)
            capture(key, model, sheet)
            records[key]["source"] = [encoded(model), encoded(sheet)]
            if key == "hd":
                for path, data in ((MODEL, model), (SHEET, sheet)):
                    dst = edit / Path(path).name
                    if not dst.exists():
                        dst.write_bytes(data)
    if not args.trial:
        cache.write_text(json.dumps(records, separators=(",", ":"), allow_nan=False))
    for record in records.values():
        record.pop("source", None)
    payload = json.dumps(records, separators=(",", ":"), allow_nan=False)
    html = (HERE / "compare.html").read_text()
    (out / "index.html").write_text(html.replace("/*ASSETS*/", payload))
    print(out / "index.html")


if __name__ == "__main__":
    main()
