#!/usr/bin/env bash
#	Copyright 2026 Ä°lyas AkÄ±n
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
# Check vendor.sh's CI boundary without network access or third-party/game downloads.
set -euo pipefail
code="$(cd "$(dirname "$0")/.." && pwd)"
temporary=$(mktemp -d "${TMPDIR:-/tmp}/test-vendor-no-art.XXXXXX")
trap 'rm -rf -- "$temporary"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
fixture="$temporary/source tree/GeneralsMD/Code"
sources="$fixture/Libraries/Source"
mkdir -p "$fixture/Tools" "$temporary/bin" "$temporary/tmp"
cp "$code/Tools/vendor.sh" "$fixture/Tools/"
cp "$code/Tools/archive-sources.txt" "$fixture/Tools/"
while read -r name sha url; do
  mkdir -p "$sources/Archive/$name"
  printf '%s\n' "$sha" > "$sources/Archive/$name/.source-sha256"
done < "$fixture/Tools/archive-sources.txt"

# An already populated dependency tree. Only the sentinels vendor.sh checks are needed;
# no fixture is compiled, installed or mistaken for a usable third-party library.
for entry in \
  Compression/ZLib/deflate.c \
  Compression/LZHCompress/CompLibSource/Lzhl.cpp \
  GameSpy/CMakeLists.txt SDL3/CMakeLists.txt miniaudio/miniaudio.c \
  glslang/glslang/HLSL/hlslParseHelper.cpp SPIRV-Cross/spirv_msl.cpp \
  SDL_shadercross/src/SDL_shadercross.c freetype/src/truetype/ttinterp.c \
  FFmpeg/ffmpeg-8.1.2.tar.xz; do
  mkdir -p "$(dirname "$sources/$entry")"
  printf 'synthetic dependency sentinel\n' > "$sources/$entry"
done
mkdir -p "$sources/Compression/LZHCompress/CompLibHeader" \
  "$sources/GameSpy/include/gamespy" "$sources/SDL3/src/gpu/metal" \
  "$sources/mbedtls/include/mbedtls"
printf '// Zero Hour Reforged: altered\n' > "$sources/Compression/LZHCompress/CompLibHeader/_lz.h"
printf '// Zero Hour Reforged: C only\n// Zero Hour Reforged: GSI_UNIX\n' \
  > "$sources/GameSpy/include/gamespy/gsplatform.h"
printf '// ZH_SDL_GPU_METAL_WINDOWLESS\n' > "$sources/SDL3/src/gpu/metal/SDL_gpu_metal.m"
# Build a tiny Win32 source fixture from the context and removed lines in the
# tracked patch. Both the initial apply and later already-patched checks run.
mkdir -p "$sources/SDL3/src/video/windows"
frame_patch=sdl3-win32-external-frame.patch
cp "$code/Libraries/Source/$frame_patch" "$sources/"
awk '/^@@ / { hunk=1; print ""; next }
     hunk && /^[- ]/ { print substr($0,2); next }
     hunk && /^$/ { print "" }' "$sources/$frame_patch" > "$sources/SDL3/src/video/windows/SDL_windowsevents.c"
# The private Vulkan hook verifies a known, already-patched source hash and copies
# its tracked sidecars on every run. Use the real sidecars with a synthetic SDL
# source file. The hash stub reports the expected patched source hash.
# No upstream source, compiler, patch application, or network access is required.
mkdir -p "$sources/SDL3/src/gpu/vulkan"
printf '// synthetic patched Vulkan dependency sentinel\n' \
  > "$sources/SDL3/src/gpu/vulkan/SDL_gpu_vulkan.c"
cp "$code"/Libraries/Source/SDL_gpu_vulkan_{rayquery,particles,water_ray_filter}.{h,inc} "$sources/"
cp "$code/Libraries/Source/SDL_gpu_vulkan_pipeline_cache.inc" "$sources/"
VENDOR_TEST_SDL_HASH=$(sed -nE "s/^  if \[ .* != '([0-9a-f]{64})' \]; then$/\1/p" "$fixture/Tools/vendor.sh")
[ "${#VENDOR_TEST_SDL_HASH}" -eq 64 ] || fail 'cannot find current private SDL Vulkan source hash'
export VENDOR_TEST_SDL_HASH
printf '#define MBEDTLS_VERSION_STRING         "3.6.7"\n' \
  > "$sources/mbedtls/include/mbedtls/build_info.h"

# Stub the external boundaries, not vendor.sh. curl always refuses network access;
# both default and compatibility modes must remain completely offline for art.
cat > "$temporary/bin/curl" <<'CURL'
#!/usr/bin/env bash
printf '%s\n' "$*" >> "$VENDOR_TEST_REQUESTS"
exit 7
CURL
cat > "$temporary/bin/sha256sum" <<'HASH'
#!/usr/bin/env bash
case "${*: -1}" in
  */FFmpeg/ffmpeg-8.1.2.tar.xz)
    printf '%s  %s\n' '464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c' "${*: -1}" ;;
  */SDL3/src/gpu/vulkan/SDL_gpu_vulkan.c)
    printf '%s  %s\n' "$VENDOR_TEST_SDL_HASH" "${*: -1}" ;;
  *) echo 'unexpected fixture hash request' >&2; exit 1 ;;
esac
HASH
cp "$temporary/bin/sha256sum" "$temporary/bin/shasum"
chmod +x "$temporary/bin/"*
export PATH="$temporary/bin:$PATH" TMPDIR="$temporary/tmp"
export ZHR_CHANNEL_URL='https://art.invalid/channel'
export VENDOR_TEST_REQUESTS="$temporary/requests"
: > "$VENDOR_TEST_REQUESTS"

bash "$fixture/Tools/vendor.sh" --no-art > "$temporary/no-art.log" 2>&1 \
  || { cat "$temporary/no-art.log"; fail '--no-art failed'; }
cmp "$sources/SDL_gpu_vulkan_pipeline_cache.inc" "$sources/SDL3/src/gpu/vulkan/SDL_gpu_vulkan_pipeline_cache.inc" \
  || fail '--no-art omitted the Vulkan pipeline cache'
[ ! -s "$VENDOR_TEST_REQUESTS" ] || fail '--no-art queried or downloaded an art resource'
[ ! -e "$fixture/../Run" ] || fail '--no-art created a game-art folder'
grep -q 'skipping upscaled art (--no-art)' "$temporary/no-art.log" \
  || fail '--no-art did not report that art was omitted'
echo 'ok: --no-art makes no art network requests and creates no art folder'

bash "$fixture/Tools/vendor.sh" > "$temporary/default.log" 2>&1 \
  || { cat "$temporary/default.log"; fail 'default vendor run failed'; }
[ ! -s "$VENDOR_TEST_REQUESTS" ] || fail 'default mode queried or downloaded an art resource'
[ ! -e "$fixture/../Run" ] || fail 'default mode created a game-art folder'
grep -q 'code dependencies only' "$temporary/default.log" || fail 'default mode did not report code-only fetching'
echo 'ok: default mode makes no art network requests and creates no art folder'

# Explicit developer preparation stays available, while default build routes remain code-only.
bash "$fixture/Tools/vendor.sh" --with-art > "$temporary/with-art.log" 2>&1 \
  || { cat "$temporary/with-art.log"; fail '--with-art failed'; }
grep -qF 'https://art.invalid/channel/_versions.json' "$VENDOR_TEST_REQUESTS" \
  || fail 'explicit art preparation did not consult the channel'
grep -qF 'https://github.com/olcayseygan/CnCGeneralsZH-Reforged/releases/download/art-latest/art.json' \
  "$VENDOR_TEST_REQUESTS" || fail 'explicit art preparation did not consult the fallback'
[ "$(wc -l < "$VENDOR_TEST_REQUESTS")" -eq 2 ] || fail 'unexpected explicit dependency/art requests'
echo 'ok: only explicit --with-art consults art manifests (network stubbed)'

# A stale Run tree must not put archive links into ordinary staging. Intentional development
# staging keeps just the official names and never adopts or removes the source archives.
mkdir -p "$temporary/Data/INI" "$temporary/Run"
printf 'unchanged source\n' > "$temporary/Run/rEfOrGeDTextures.BIG"
printf 'retired source\n' > "$temporary/Run/ReforgedTurkiye.big"
printf 'unrelated source\n' > "$temporary/Run/ReforgedNeutralZ.big"
printf 'other archive\n' > "$temporary/Run/Anything.big"
bash "$code/Tools/stage-overlay.sh" "$temporary/Data" "$temporary/Run" "$temporary/staged-default"
[ -z "$(find "$temporary/staged-default" -iname '*.big' -print -quit)" ] \
  || fail 'default staging inherited installed art'
bash "$code/Tools/stage-overlay.sh" "$temporary/Data" "$temporary/Run" "$temporary/staged-explicit" --with-art
[ -L "$temporary/staged-explicit/rEfOrGeDTextures.BIG" ] || fail 'explicit staging lost a supported case-mixed archive'
[ "$(find "$temporary/staged-explicit" -iname '*.big' | wc -l)" -eq 1 ] || fail 'explicit staging included unsupported art'
[ "$(cat "$temporary/Run/ReforgedTurkiye.big")" = 'retired source' ] || fail 'staging changed retired source art'
echo 'ok: default staging excludes existing archives; explicit staging accepts official names only'

bash "$fixture/Tools/vendor.sh" --help | grep -q -- '--no-art' \
  || fail '--help does not document --no-art'
echo 'ok: --help documents the CI option'

# Rehearse a fresh SDL3 ZIP extraction with the tools available in Windows CI.
if command -v cmake >/dev/null 2>&1; then
  zip_cache="$temporary/ZIP cache"
  without_unzip="$temporary/without-unzip"
  mkdir -p "$zip_cache/zhr-vendor" "$without_unzip" "$sources/SDL3/include/SDL3"
  printf 'synthetic SDL GPU header\n' > "$sources/SDL3/include/SDL3/SDL_gpu.h"
  (cd "$sources" && cmake -E tar cf "$zip_cache/zhr-vendor/SDL3-3.4.16.zip" --format=zip SDL3)
  mv "$sources/SDL3" "$temporary/SDL3-before"
  for tool in awk bash cmake cp dirname git grep mkdir mktemp mv rm; do
    ln -s "$(command -v "$tool")" "$without_unzip/$tool"
  done
  PATH="$without_unzip:$temporary/bin" TMPDIR="$zip_cache" \
    bash "$fixture/Tools/vendor.sh" --sdl-gpu-only > "$temporary/zip-fallback.log" 2>&1 \
    || { cat "$temporary/zip-fallback.log"; fail 'CMake could not unpack SDL3 without unzip'; }
  cmp "$sources/SDL3/include/SDL3/SDL_gpu.h" "$temporary/SDL3-before/include/SDL3/SDL_gpu.h"
  echo 'ok: CMake unpacks SDL3 without unzip'
fi
