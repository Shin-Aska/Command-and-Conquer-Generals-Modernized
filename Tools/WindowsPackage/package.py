"""Package HD and Original Portraits executables from the same Windows runtime."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


TOOLS = Path(__file__).resolve().parent
REPO = TOOLS.parents[1]
CODE = REPO / "GeneralsMD/Code"
sys.path.insert(0, str(CODE / "Tools"))
from archive_licenses import stage_archive_licenses
from portrait_pack import PACK_RELATIVE, audit_overlay


def stage_notices(stage, compiler_bin):
    licenses = stage / "licenses"
    licenses.mkdir()
    for name in ("LICENSE.md", "NOTICE.md"):
        shutil.copyfile(REPO / name, licenses / name)
    sources = CODE / "Libraries/Source"
    stage_archive_licenses(licenses)
    for library, source in {
        "FFmpeg": "FFmpeg/dist/LICENSE.txt",
        "SDL3": "SDL3/LICENSE.txt",
        "SDL_shadercross": "SDL_shadercross/LICENSE.txt",
        "glslang": "glslang/LICENSE.txt",
        "SPIRV-Cross": "SPIRV-Cross/LICENSE",
        "miniaudio": "miniaudio/LICENSE",
        "GameSpy": "GameSpy/LICENSE",
        "mbedTLS": "mbedtls/LICENSE",
    }.items():
        shutil.copyfile(sources / source, licenses / (library + ".txt"))
    for library, header in (("zlib", "Compression/ZLib/zlib.h"),
                            ("LZH-Light", "Compression/LZHCompress/CompLibHeader/lzhl.h")):
        text = (sources / header).read_bytes()
        notice, end, _ = text.partition(b"*/")
        if not end or not notice.startswith(b"/*"):
            raise ValueError(f"Missing license header in {header}")
        (licenses / (library + ".txt")).write_bytes(notice + end + b"\n")
    for library in ("gcc", "mcfgthread", "mingw-w64"):
        shutil.copytree(compiler_bin.parent / "licenses" / library, licenses / library)


def build_standalone(stage, output, makensis):
    # The launcher extracts into a cache keyed by the files actually embedded in this edition.
    digest = hashlib.sha256()
    for file in sorted(stage.rglob("*")):
        if file.is_file():
            digest.update(file.relative_to(stage).as_posix().encode("utf-8") + bytes(1))
            with file.open("rb") as payload:
                file_hash = hashlib.sha256()
                for chunk in iter(lambda: payload.read(1024 * 1024), b""):
                    file_hash.update(chunk)
                digest.update(file_hash.digest())
    package_id = digest.hexdigest()
    subprocess.run([makensis, "/V2", f"/DSTAGE={stage}", f"/DOUTPUT={output}",
                    f"/DPACKAGE_ID={package_id}", f"/DGAME_ICON={CODE / 'Main/Generals.ico'}",
                    str(TOOLS / "Standalone.nsi")], check=True)
    print(f"{output.name} runtime cache key {package_id}")


def package(stage, output, compiler_bin, configured_nsis=None):
    audit_overlay(stage)
    makensis = configured_nsis or os.environ.get("MAKENSIS") or shutil.which("makensis")
    if not makensis:
        for key in ("ProgramFiles(x86)", "ProgramFiles"):
            candidate = Path(os.environ.get(key, "")) / "NSIS/makensis.exe"
            if candidate.is_file():
                makensis = str(candidate)
                break
    if not makensis:
        raise SystemExit("Install NSIS 3 or set MAKENSIS to the path to makensis.exe.")

    stage_notices(stage, compiler_bin)
    original = output.with_name(f"{output.stem}-OriginalPortraits{output.suffix}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        work = Path(temporary)
        original_stage = work / "original"

        def omit_portrait_pack(directory, _names):
            return [PACK_RELATIVE.name] if Path(directory) == stage / PACK_RELATIVE.parent else []

        shutil.copytree(stage, original_stage, ignore=omit_portrait_pack)
        audit_overlay(original_stage, original_portraits=True)
        build_standalone(stage, work / output.name, makensis)
        build_standalone(original_stage, work / original.name, makensis)
        for destination in (output, original):
            os.replace(work / destination.name, destination)
            print(f"Published {destination} ({destination.stat().st_size:,} bytes).")


if __name__ == "__main__":
    package(*(Path(arg).resolve() for arg in sys.argv[1:]))
