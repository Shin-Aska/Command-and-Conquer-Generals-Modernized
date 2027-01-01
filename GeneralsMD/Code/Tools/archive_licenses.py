# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage the same archive reader notices in each binary distribution."""
from pathlib import Path
import shutil
import sys


def stage_archive_licenses(destination):
    sources = Path(__file__).resolve().parents[1] / "Libraries/Source/Archive"
    shutil.copyfile(sources / "bzip2/LICENSE", destination / "bzip2-LICENSE.txt")
    shutil.copyfile(sources / "xz/COPYING.0BSD", destination / "liblzma-LICENSE.txt")

    # libarchive's COPYING refers to the individual authors and terms in
    # the source headers. Group identical notices without changing the text.
    library = sources / "libarchive"
    notices = {}
    for path in sorted((library / "libarchive").glob("*.[ch]")):
        text = path.read_bytes().lstrip()
        while text.startswith(b"/*"):
            notice, end, text = text.partition(b"*/")
            if not end:
                raise ValueError(f"Unterminated notice in {path}")
            if any(term in notice.lower() for term in
                   (b"copyright", b"license", b"public domain", b"redistribution")):
                notices.setdefault(notice + end, []).append(path.name)
            text = text.lstrip()
    if not notices:
        raise ValueError("Missing libarchive source notices")
    with (destination / "libarchive-LICENSE.txt").open("wb") as out:
        out.write((library / "COPYING").read_bytes())
        for notice, files in notices.items():
            out.write(b"\n" + ", ".join(files).encode() + b"\n" + notice + b"\n")


if __name__ == "__main__":
    stage_archive_licenses(Path(sys.argv[1]))
