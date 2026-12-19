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
# Configure a small checkout, then change its index without reconfiguring by
# hand. Also exercise the no-Git source archive and failure paths.
set -euo pipefail
if ! command -v git >/dev/null 2>&1; then
	echo "skip: no git"
	exit 77
fi
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
source_dir="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/fingerprint-manifest-check.XXXXXX")"
trap 'rm -rf -- "${tmp:?}"' EXIT
tree="$tmp/checkout"
code="$tree/GeneralsMD/Code"
build="$tmp/build"
manifest="$build/BuildFingerprint.manifest"
check="$code/Tools/fingerprint-manifest.sh"
cmake="${1:-cmake}"

g() {
	git -C "$tree" -c user.name=check -c user.email=check@invalid \
		-c init.defaultBranch=main -c commit.gpgsign=false "$@"
}
expect_failure() {
	if "$@" >"$tmp/message" 2>&1; then
		echo "FAIL: unexpected success: $*"
		exit 1
	fi
}

mkdir -p "$code"/{Tools,cmake,Libraries/Source/FFmpeg/{dist,dist-arm64},Libraries/Source/SDL3}
cp "$source_dir/Tools/fingerprint-manifest.sh" "$check"
cp "$source_dir/cmake/BuildFingerprint.cmake" "$code/cmake/"
cat > "$code/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.20)
project(fingerprint NONE)
include(cmake/BuildFingerprint.cmake)
zh_fingerprint_manifest("${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/BuildFingerprint.manifest")
CMAKE
printf 'one\n' > "$code/a.txt"
printf '*\n!.gitignore\n!shipped.h\n' > "$code/Libraries/Source/SDL3/.gitignore"
touch "$code/Libraries/Source/SDL3/shipped.h" "$code/Libraries/Source/FFmpeg/"{dist,dist-arm64}/rebuilt.dll
g init -q
g add -A
g commit -q -m base
touch "$code/local.txt" "$code/Libraries/Source/SDL3/download.h"
"$cmake" -S "$code" -B "$build"
bash "$check" --check "$manifest"
grep -Fxq 'Libraries/Source/SDL3/shipped.h' "$manifest"
if grep -E 'local.txt|download.h|rebuilt.dll' "$manifest"; then exit 1; fi
test ! -e "$code/BuildFingerprint.manifest"

# A brand new file may already exist in the working tree before git add.
g add GeneralsMD/Code/local.txt
expect_failure bash "$check" --check "$manifest"
grep -q 'local.txt' "$tmp/message"
"$cmake" --build "$build"
bash "$check" --check "$manifest"
g mv GeneralsMD/Code/{local.txt,"renamed file.txt"}
"$cmake" --build "$build"
bash "$check" --check "$manifest"
g rm -qf "GeneralsMD/Code/renamed file.txt"
"$cmake" --build "$build"
bash "$check" --check "$manifest"

# The same files, including the locally unpacked SDK, without a Git index.
cp -R "$tree/GeneralsMD" "$tmp/archive"
"$cmake" -S "$tmp/archive/Code" -B "$tmp/archive-build"
cmp "$manifest" "$tmp/archive-build/BuildFingerprint.manifest"

cp "$manifest" "$tmp/duplicate"
printf 'a.txt\n' >> "$tmp/duplicate"
expect_failure bash "$check" --check "$tmp/duplicate"
grep -q 'more than once' "$tmp/message"
grep -qx 'a.txt' "$tmp/message"

# Refuse conflicted entries in both the generator and the independent check.
g checkout -qb other
printf 'other\n' > "$code/a.txt"
g commit -qam other
g checkout -q main
printf 'main\n' > "$code/a.txt"
g commit -qam main
expect_failure g merge -q other
cp "$manifest" "$tmp/before"
expect_failure "$cmake" -S "$code" -B "$build"
grep -q 'unmerged' "$tmp/message"
cmp "$manifest" "$tmp/before"
expect_failure bash "$check" --check "$manifest"
grep -q 'unmerged' "$tmp/message"
grep -qx 'a.txt' "$tmp/message"
