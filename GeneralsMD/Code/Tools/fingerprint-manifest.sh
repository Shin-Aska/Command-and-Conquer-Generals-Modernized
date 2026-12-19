#!/usr/bin/env bash
#	Copyright 2026 İlyas Akın
#	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
#
#	This program is free software: you can redistribute it and/or modify
#	it under the terms of the GNU General Public License as published by
#	the Free Software Foundation, either version 3 of the License, or
#	(at your option) any later version.
#
#	This program is distributed in the hope that it will be useful,
#	but WITHOUT ANY WARRANTY; without even the implied warranty of
#	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#	GNU General Public License for more details.
#
#	You should have received a copy of the GNU General Public License
#	along with this program.  If not, see <http://www.gnu.org/licenses/>.
#
# Independent reference for CMake's build fingerprint. Print the sorted
# tracked paths or compare them to a configured build's manifest.
#
#   fingerprint-manifest.sh
#   fingerprint-manifest.sh --check [build/generated/fingerprint/BuildFingerprint.manifest]
#
# Without a path, check a fresh configure-time list in a temporary directory.
set -euo pipefail

CODE="$(cd "$(dirname "$0")/.." && pwd)"
if ! command -v git >/dev/null 2>&1 || ! git -C "$CODE" rev-parse --git-dir >/dev/null 2>&1; then
	echo "skip: no Git index to compare with the build fingerprint"
	exit 77
fi

unmerged="$(git -C "$CODE" diff --name-only --relative --diff-filter=U -- .)"
if [ -n "$unmerged" ]; then
	echo "FAIL: unmerged paths in the index:"
	printf '%s\n' "$unmerged"
	exit 1
fi

list() {
	git -C "$CODE" ls-files -z . | tr '\0' '\n' \
		| grep -v '^Libraries/Source/FFmpeg/dist/' \
		| grep -v '^Libraries/Source/FFmpeg/dist-arm64/' \
		| grep -v '^BuildFingerprint\.manifest$' \
		| LC_ALL=C sort -u
}

if [ "${1:-}" != "--check" ]; then
	list
	exit 0
fi

WORK="$(mktemp -d "${TMPDIR:-/tmp}/fingerprint-manifest.XXXXXX")"
trap 'rm -rf -- "${WORK:?}"' EXIT
MANIFEST="${2:-$WORK/BuildFingerprint.manifest}"
if [ "$#" -eq 1 ]; then
	cmake -DOUTPUT="$MANIFEST" -P "$CODE/cmake/BuildFingerprint.cmake"
fi
list > "$WORK/expected"
twice="$(LC_ALL=C sort "$MANIFEST" | uniq -d)"
if [ -n "$twice" ]; then
	echo "FAIL: the manifest lists these paths more than once:"
	printf '%s\n' "$twice"
	exit 1
fi
if ! cmp -s "$WORK/expected" "$MANIFEST"; then
	echo "FAIL: the build fingerprint differs from the Git index. Reconfigure the build."
	diff -u "$WORK/expected" "$MANIFEST" | sed -n '1,20p' || true
	exit 1
fi
echo "ok: the fingerprint lists exactly the tracked files ($(wc -l < "$MANIFEST" | tr -d ' '))"
