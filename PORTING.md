# Command & Conquer Generals Modernized platform guide

Generals Modernized ships Windows x64 and Linux x86_64 builds using SDL3 GPU and Vulkan.
Start with the [README](README.md) for setup. See the [Linux validation guide](docs/linux.md),
[Windows build instructions](#sdl-gpu-renderer-and-windows-x64-gcc-build) and
[GitHub Actions release checks](#github-actions-builds-and-releases) for development.

The macOS and ARM64 sections preserve work from [Zero Hour Reforged](https://github.com/olcayseygan/CnCGeneralsZH-Reforged),
the upstream project. The [Windows impact log](docs/porting/windows-impact.md)
records the port's changes and verification history.

## What the port adds

| Platform | Toolchain | Renderer | Status |
|:--|:--|:--|:--|
| macOS arm64 (Apple silicon) | AppleClang, macOS 13 or later | the port's D3D9-shaped device on SDL3 GPU, Metal underneath | upstream bundle `Zero Hour Reforged.app` |
| macOS x86_64 | AppleClang (Intel Macs, or Rosetta) | the same, on Metal | builds and runs; a universal2 app can be made at release time |
| Linux x86_64, including the Steam Deck | GCC or Clang, glibc 2.31 or later for the portable package | SDL3 GPU on Vulkan | playable; engine-only AppImage, `.deb`, `.rpm`, Arch package and Flatpak, and a portable folder |
| Linux arm64 | GCC or Clang | Vulkan | builds and passes ctest; no packaging yet |
| Windows x64 | native MinGW-w64 GCC 16, Ninja | SDL3 GPU on Vulkan | menu and stock skirmish verified with Original Graphics enabled and disabled |
| Windows ARM64 | MSVC | native Direct3D 11 by default, or Direct3D 9 with `-d3d9` (Windows' Direct3D 9 on 12). The engine supplies the D3DX texture helpers and uses `d3dcompiler_47.dll` for shaders. | builds; the portable D3DX implementation was compared with the DLL on x64 using `ZH_D3DX_PORTABLE=1` |

Also added: sound through miniaudio, text through FreeType, video through FFmpeg on every platform, LAN
play between any of the platforms, a crash reporter off Windows, an optional smooth-motion mode that draws
units between logic ticks, and about 80 new ctest tests.

## Building

Every platform first fetches the third-party sources EA stripped and the repository does not carry:
`GeneralsMD/Code/Tools/vendor.sh` (POSIX) or `vendor.ps1` (Windows). They are pinned; each is fetched once
and a second run does nothing. The build scripts call them for you.

### macOS and Linux

`build-macos.sh` and `build-linux.sh` at the root take `build.bat`'s arguments. Both run
`GeneralsMD/Code/Tools/build-posix.sh`, which checks the toolchain and names what to install when something
is missing, runs `vendor.sh`, configures with Ninja, builds, runs ctest when asked and stages the game.

```sh
./build-macos.sh                    # Inherited macOS target with the upstream bundle name
./build-linux.sh                    # Release into build-linux/, then build-linux/GeneralsModernized/bin/generals
./build-linux.sh Release test       # the same, with ctest before the staging
./build-linux.sh Debug              # another configuration (Release, RelWithDebInfo, Debug)
./build-linux.sh Release generals   # one target and nothing else
./build-linux.sh clean              # delete the build tree and start again
```

A machine-specific override (another CMake, generator or build folder) goes in `build.local.sh` at the
repository root, which is git-ignored.

On macOS the script needs the Xcode command line tools (`xcode-select --install`) and Homebrew's `cmake` and
`ninja`. The app it makes is the `macos_app` target, ad-hoc signed and verified; `ninja -C build-mac
macos_app` makes it again on its own.

The app carries no upscaled art, and neither do the Linux packages (see [Linux packages](#linux-packages)).
`ZH_APP_BUNDLE_ID` sets the bundle identifier, and
`ZH_X86_64_GENERALS=<an x86_64 build's generals>` makes the app universal2. The deployment target defaults
to macOS 13.0, and an API newer than the target is a build error.

### Linux

On Linux the script checks for a compiler, CMake, Ninja and the headers SDL3 builds against, through
pkg-config, and prints the apt, dnf or pacman command for whatever is missing. On Ubuntu 24.04 that is:

```sh
sudo apt-get install cmake ninja-build g++ git curl unzip xz-utils make pkg-config python3 libx11-dev \
  libxext-dev libxcursor-dev libxi-dev libxfixes-dev libxrandr-dev libxss-dev libxtst-dev libwayland-dev \
  libxkbcommon-dev wayland-protocols libegl-dev libdrm-dev libgbm-dev libvulkan-dev libfontconfig-dev lld unifdef
```

`spirv-tools` is optional: `test_shader_sdl` validates every generated program with `spirv-val` and says
SKIPPED without it.

`build-linux/GeneralsModernized/` has the Linux package's layout: `bin/generals` and the staged overlay at
`share/generals-modernized/overlay`, a copy, so the whole folder can be moved; `bin/generals` moved alone is an
unpacked build, which takes its own folder for the install. It links against this machine's libraries, so it
is not a folder to hand to anyone: `linux-portable.sh` below makes that one.
`GeneralsMD/Code/Tools/linux-check.sh` builds and tests the tree in containers ({gcc,
clang} x {arm64, amd64}) from a Mac or a Linux host with Docker.

**The Steam Deck and other distributions.** `GeneralsMD/Code/Tools/linux-portable.sh --build <dir> --out
<dir> --cmake <Linux CMake 3.29+>` builds inside Valve's Steam Runtime 3 "sniper" SDK container and makes one
folder targeting glibc 2.31 or newer, with static libstdc++ and libgcc. Pass `--appimage` to build the HD and Original Portraits AppImages.
The host still needs fontconfig and a working Vulkan driver. It refuses a binary that needs glibc newer
than 2.31, any shared libstdc++ symbols, an unexpected shared dependency or an unlisted static-library
licence. The folder's `README.txt` tells players how to add it to Steam. This is a glibc compatibility
baseline, not proof that every distribution, driver or Steam Deck configuration has been tested.

#### Linux packages

`GeneralsMD/Code/Tools/linux-packages.sh` makes the Linux release files from one command, each step in docker:
two AppImage editions, a `.deb`, an `.rpm`, an Arch `.pkg.tar.zst` and a single-file `.flatpak`. It also makes the
portable folder as a `.tar.zst`, and `SHA256SUMS`. They are meant to be attached to a GitHub release; no
repository (Flathub, AUR, a PPA or COPR) is involved.

```sh
GeneralsMD/Code/Tools/vendor.sh --no-art
GeneralsMD/Code/Tools/linux-packages.sh --build <build folder> --out <out folder> \
  --cmake <Kitware's CMake 3.29+ for Linux>/bin/cmake --appimagetool <appimagetool> --runtime <type-2 runtime>
```

- **One game binary across formats.** Each wraps the folder `linux-portable.sh --no-art` builds in Valve's Steam
  Runtime "sniper" SDK and checks. The checks: glibc 2.31 at most; libstdc++, SDL3, FFmpeg's LGPL-only build
  and the rest static; the licences checked against the link line. The `.deb` and `.rpm` depend only on glibc
  and fontconfig. What SDL and miniaudio load at run time (Vulkan, X11 or Wayland, ALSA or PulseAudio, D-Bus)
  is recommended, not required.
- **Native packages.** Debian, RPM and Arch use the package name `generals-modernized`.
  The launcher at `/usr/bin/generals-modernized` runs the game from `/usr/lib/generals-modernized`.
  The desktop entry, icons and licence directory use the same name. Older builds shared a
  package name with upstream, so installing Modernized leaves that package in place.
- **Flatpak.** The Flatpak
  (`io.github.shin_aska.GeneralsModernized`, on org.freedesktop.Platform 25.08) has no filesystem permission.
- **No game files.** The first start finds the player's Zero Hour or asks for it. In the Flatpak it asks through
  the desktop portal's folder chooser, which shares only the folder chosen. A Zero Hour whose Generals is not
  inside or beside it is followed by a second question, for the Generals folder. That covers CD and First
  Decade installs, and the Flatpak's sandbox.
- **Portrait artwork.** The smaller AppImage ending in `-original-portraits.AppImage` reads the
  portraits from the installed games. The standard AppImage and distribution packages include the HD pack. **Options → Graphics → More... → HD Portraits** starts enabled; press **Accept**
  to save a change for the next launch. Missing pictures keep their original game artwork.
  Original Generals and Zero Hour game data must come from the player's own installation.

With locally supplied original game data, `Tools/linux-packages-check.sh --data <folder>` checks the
files on clean containers:

- **E1 at the three pins**, through the installed `/usr/bin/generals-modernized`, on an install with only the
  required dependencies and no network;
- **one software-rendered frame** (Xvfb and Mesa's lavapipe) on a default install.

The upstream port recorded these checks passing on Debian 12, Ubuntu 24.04, Fedora, openSUSE Tumbleweed
and Arch Linux, and for the AppImage. It also recorded Flatpak E1 passing on a Steam Deck through a user
installation. Those historical results are not a validation of this fork's current GitHub build.

##### GitHub Actions builds and releases

[`.github/workflows/linux-release.yml`](.github/workflows/linux-release.yml) builds in Sniper and runs
the software-rendering tests on a standard `ubuntu-22.04` x86_64 CPU runner. Packaging and distribution
checks use `ubuntu-24.04` runners with the target distributions in containers. It has these triggers:

| Trigger | Result |
|:--|:--|
| A push to `main` | Build and check Generals Modernized for Windows and Linux. Download packages from the run’s artifacts. |
| `pull_request` | Validate the proposed source, build packages and run the checks; no release publication. |
| `workflow_dispatch` | Build the selected ref on demand; download the packages from the run's artifacts. |
| A pushed Classic tag such as `v1.0.0-classic` | Validate the version, build and check packages, then publish them to the existing tag's GitHub Release. |

Generals Modernized release tags use `vMAJOR.MINOR.PATCH-classic`. The numeric version comes
from [`CLASSIC_VERSION`](CLASSIC_VERSION). The Linux portable package also records the
upstream engine version. The tag workflow marks the Modernized release as Latest on GitHub.
A manual run only builds artifacts.

The workflow has read-only repository permissions by default. Only the final release job receives
`contents: write`; it runs after the required build, packaging and distribution-check jobs have passed.
It uses GitHub's built-in token, with no game-data secret or personal access token. Enable Actions and
allow the workflow's pinned actions under the repository's action policy. Repository or organization
restrictions may additionally need to permit release publication. The existing commit-message workflow
is independent and remains in place.

The manual **Run workflow** control becomes available after this workflow exists on the default branch.
Tag publication creates a draft, uploads the checked package set, and then publishes it. An interrupted
draft can be resumed. An already published release is left unchanged: a rerun succeeds only if its
package checksums and downloaded assets match. Use a new version tag for changed packages; rebuilt
archives normally differ because `VERSION` records the build time.

**One engine build.** `vendor.sh --no-art` fetches code dependencies without querying art manifests.
`linux-portable.sh` builds in the sniper SDK, never with `--host`, and retains its glibc 2.31 ceiling,
static C++ runtime, shared-dependency allowlist and link-line licence checks. Tests are built in the same
CMake/Ninja tree, reusing those objects. Small filesystem checks run first on Ubuntu 22.04 so path and
directory-cache regressions fail before the full engine compilation. The resulting checked portable
tarball feeds separate native
packaging and Flatpak jobs through `linux-packages.sh --portable <tarball>`; neither recompiles the engine.
The scripts remain the source of package layout and metadata.

Ubuntu 22.04 is the minimum Ubuntu distribution targeted by CI. Synthetic renderer tests use its Mesa
software Vulkan driver, and both the DEB and AppImage run in clean `ubuntu:22.04` containers. The
stricter glibc 2.31 ABI ceiling remains in place;
the compiler runs inside Sniper, so a developer's newer host GCC/glibc cannot raise the release ABI.

Native packaging produces AppImage, DEB, RPM and Arch packages alongside the portable tarball. Flatpak
packaging uses the declared Freedesktop 25.08 runtime/SDK and runs its existing privileged Docker
container on a separate fresh hosted runner, because Flatpak's nested sandbox needs it. The final job
checks the expected file inventory, combines the package checksums into `SHA256SUMS`, and verifies them
before upload. The completed download artifact is **`classic-x86_64-packages`**, including the Linux portable ZIP, both Windows standalone executables and the Windows portable ZIP. Release files are the
same checked package set; the workflow does not submit them to Flathub, AUR, a PPA or COPR.

**Resource limits and caching.** Dependency-download archives and pinned external tools are cached;
Flatpak's runtime/SDK cache is bounded and separate. Build trees, `GeneralsMD/Run`, original data, art,
captures and player settings are not caches or release artifacts. Separate packaging and per-distribution
jobs prevent all SDK and distribution images accumulating on one runner. Build/test parallelism and job
timeouts are bounded; exact limits are in the workflow. `linux-check.sh` remains available for its
GCC/Clang and architecture matrix, but CI reuses the sniper tree instead of creating those additional
Ubuntu builds. The nested `linux_portable_check` rebuild is likewise omitted because the release path
already runs the portable builder and its ABI/licence checks.

**External tool pins.** Verified against the official repositories on 2026-10-21:

| Component | Selected release or source |
|:--|:--|
| Checkout | [`actions/checkout` v7.0.1](https://github.com/actions/checkout/releases/tag/v7.0.1) |
| Cache | [`actions/cache` v6.1.0](https://github.com/actions/cache/releases/tag/v6.1.0) |
| Artifact upload/download | [`actions/upload-artifact` v7.0.2](https://github.com/actions/upload-artifact/releases/tag/v7.0.2) / [`actions/download-artifact` v8.0.2](https://github.com/actions/download-artifact/releases/tag/v8.0.2) |
| CMake | [Kitware 3.31.12 Linux x86_64](https://github.com/Kitware/CMake/releases/tag/v3.31.12); retains compatibility with older vendored CMake policies |
| AppImage tools | [appimagetool 1.9.1](https://github.com/AppImage/appimagetool/releases/tag/1.9.1), [type-2 runtime 20251108](https://github.com/AppImage/type2-runtime/releases/tag/20251108) |

Actions use full commit hashes. `.github/scripts/linux-ci-tools.sh` records the exact official download
URLs and SHA-256 hashes, checks downloads again on cache hits, and extracts tools without installing
them system-wide. AppImage tooling uses numbered/dated releases instead of mutable `continuous` URLs.
The [official Sniper SDK](https://gitlab.steamos.cloud/steamrt/sniper/sdk) is pulled once per build and
resolved to a digest reused for every compiler invocation; the portable `VERSION` records that digest.
The existing Fedora/Arch packaging and distro-check images track their distribution tags. Dependency
package updates and Sniper updates therefore remain first-run compatibility risks, with explicit gates.

Runner budgets follow GitHub's [hosted runner specifications](https://docs.github.com/en/actions/reference/workflows-and-actions/workflow-syntax#standard-github-hosted-runners-for-public-repositories)
and [execution limits](https://docs.github.com/en/actions/reference/limits). The isolated Flatpak
container uses the privilege arrangement documented by the [official Flatpak actions](https://github.com/flatpak/flatpak-github-actions).
Release creation uses the GitHub CLI's [`--verify-tag` and draft support](https://cli.github.com/manual/gh_release_create).

**What public CI checks.** CTest runs the asset-independent engine/library checks and synthetic renderer
checks with Mesa Lavapipe and Xvfb. GPU selfchecks must actually execute in that environment; a missing
software-rendering device is not successful rendering validation. Test output and the job summary report
skips. `ffref_capture_selfcheck` uses its synthetic round-trip mode when no external captures are supplied.
Tests that have both synthetic and original-data portions can pass their synthetic portion while reporting
the unavailable portion separately.

Distribution checks use the existing package-check script's explicit data-free mode:

```sh
GeneralsMD/Code/Tools/linux-packages-check.sh --packages <release-files> --no-data \
  --distros "ubuntu-22.04 appimage-ubuntu-22.04 debian-12 ubuntu-24.04 fedora opensuse-tumbleweed archlinux appimage" --remove-images
```

CI runs each distribution on a fresh runner. These checks install the actual package with its required
dependencies, verify layout and dynamic linking, and exercise the installed launcher against an empty
game-data directory. They cover Debian 12, Ubuntu 22.04 and 24.04, Fedora, openSUSE Tumbleweed, Arch Linux
and the AppImage on Ubuntu 22.04 and Debian 12. They verify the expected missing-data error; a playable
match requires the separate data-backed checks.
Flatpak construction is checked separately; its desktop portal and a full `flatpak run` game session
still require local validation.

**What remains local.** Original Generals and Zero Hour data are never fetched, committed, bundled or
uploaded by CI. Replay CRC pins, data-backed rendering/screenshots, maps, movies, original audio and
textures, and full multiplayer behavior require a legal local installation and the existing full-data
checks. Windows/Rosetta oracles require their own platforms and tooling. Software rendering also leaves
physical GPU drivers, Steam Deck hardware/Game Mode, audio devices and the interactive folder chooser
untested. A successful workflow establishes the checks named in that run, not those unavailable checks.

Download tagged packages from [GitHub Releases](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/releases),
or PR/manual artifacts from the [workflow's runs](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/actions/workflows/linux-release.yml).
After downloading the files listed in the checksum manifest, run `sha256sum --check SHA256SUMS`.

### Windows

On x64, put MinGW-w64 GCC 16, CMake and Ninja on PATH and run `build.bat`. Use a fresh directory
if your existing `build64` was generated by Visual Studio (set `BUILD` in `build.local.bat`).
On ARM64, `build.bat` uses Visual Studio and builds into `build-arm64`.
`windows-ci.ps1` runs the build, ctest, the GPU
tests in the desktop session, and E1's replay CRCs (`-DataDir`, `-ExpectCrc`), its runs side by side, each on its
own farm with its own user data folder.

### SDL GPU renderer and Windows x64 GCC build

`ZH_GAME_RENDERER` is `SDL_GPU` on Windows x64 and POSIX. Windows ARM64 defaults to
`NATIVE_D3D`. The `game_renderer_config` interface target passes the selection to the engine
and its renderer callers. Original and Modern both use the selected backend.
`ZH_BUILD_SDL_GPU` builds the reusable library and can also be enabled alongside the Windows game.
`ZH_SDL_GPU_DRIVER` selects Vulkan by default on Linux and Windows, and Metal on macOS.

The `sdlgpu` static library (`ZH::SdlGpu`) owns GPU frames, pipeline and shader caches,
post-processing and hardware ray passes in `GameEngineDevice/Source/Renderer/SDL3`. Its public
headers in `GameEngineDevice/Include/Renderer/SDL3` accept `SDL_Window*`, SDL GPU resources and
explicit draw and vertex-layout descriptions. It shares the game's vendored shader generators,
glslang, SPIRV-Cross and SDL_shadercross. CMake enables the optional ray-query extensions when
the selected Vulkan driver has the corresponding SDL patches. An ordinary SDL Vulkan build also works.

The standalone configuration builds the renderer and its shader dependencies. From the repository root, run

```sh
cmake -S GeneralsMD/Code -B build-sdlgpu -G Ninja \
  -DZH_SDL_GPU_ONLY=ON -DZH_BUILD_SDL_GPU=ON -DZH_SDL_GPU_DRIVER=vulkan \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-sdlgpu --target sdlgpu_standalone_smoke -j3
ctest --test-dir build-sdlgpu -R '^sdlgpu_standalone_smoke$' --output-on-failure
```

A 64-bit native Windows GCC toolchain can use the same configuration with Ninja and the
platform SDK dependencies for SDL. On macOS use `-DZH_SDL_GPU_DRIVER=metal`. The smoke program
links the frame implementation directly. To check GPU output on Linux, run
`SDL_VIDEO_DRIVER=offscreen build-sdlgpu/sdlgpu_standalone_smoke --gpu` for an offscreen clear and readback.

The Linux game still uses `posixd3d9`, a separate legacy adapter in
`GameEngineDevice/Source/Renderer/LegacyAdapter`, above `sdlgpu`. Startup runs from `PosixMain.cpp`
through `SdlGameEngine` and `W3DDisplay::init`, then `WW3D::Init` / `WW3D::Set_Render_Device` and
`DX8Wrapper` into the adapter's `Direct3DCreate9` / `PosixDirect3D9::CreateDevice`.
`PosixDevice9::Create_Gpu_Frame` passes the window to the shared frame. The following code still uses
the compatibility adapter.

- WW3D draw and state submission, vertex and index buffers, texture mirrors, D3DX image helpers
  and fixed-function vertex format (FVF) translation.
- Mapped and hardware sun shadows (`SunShadow`, `HardwareRaySun`), ordered mesh draws
  (`RigidOrdered`) and the FFT, shoreline, coastal, clean-water and ray-capture paths in
  `W3DWater` and `W3DWaterTracks`.
- The engine providers for clouds, reach overlays and particles.

The lighting, effects, particle, post-processing, team-glow, water-foam, renderer-name and warmup
interfaces accept renderer-neutral requests. Their legacy device and resource overloads live in
`LegacyRenderDispatch.h`. The SDL game dispatches straight to its providers. The POSIX Direct3D 11
stub (`dx11runtime_posix.cpp`) and its placeholder calls were removed.

The native Windows ARM64 renderer loads D3D9 through `DX8Wrapper`. Its D3D11 path uses
`dx11runtime.cpp`, `dx11device` and `dx11backend`. The Windows SDL game attaches an SDL
window to the HWND created by WinMain. Win32GameEngine dispatches the native messages and
the shared legacy adapter presents to that window. Windows install discovery, DirectInput,
XAudio2 and FFmpeg remain in the Windows device layer.

To build the default Vulkan game with native MinGW-w64 GCC 16.1.0, run these commands in
PowerShell from the repository root. Put the compiler bin directory on PATH for the runtime
DLLs and use a fresh build directory. `ZH_GAME_DATA` is a local path containing the
`generals` and `zerohour` installation directories or junctions to them.

```powershell
$gccBin = 'C:/gcc/mingw64-gcc-16-1-0/bin'
$ninja = "$env:LOCALAPPDATA/Programs/CLion/bin/ninja/win/x64/ninja.exe"
$env:PATH = "$gccBin;$env:PATH"
& GeneralsMD/Code/Tools/vendor.ps1 -SdlGpu -NoAddons
cmake -S GeneralsMD/Code -B build-win-gcc16 -G Ninja -DCMAKE_BUILD_TYPE=Release `
  "-DCMAKE_C_COMPILER=$gccBin/gcc.exe" "-DCMAKE_CXX_COMPILER=$gccBin/g++.exe" `
  "-DCMAKE_MAKE_PROGRAM=$ninja" "-DZH_GAME_DATA=$env:ZH_GAME_DATA"
cmake --build build-win-gcc16 --target generals --parallel 4
```

The Windows IDE commands stage builds in `$HOME/Games/GeneralsModernized`. They use
`%LOCALAPPDATA%/GeneralsModernized/ide-profile` for new profiles and reuse an existing
profile under the former project name if the new profile is absent. To override these
paths or the build directory, create `windows-game.local.json` in the repository root.
Publishing can create the package folder on first use.

Windows checks for game data beside the executable, a saved folder choice, Steam libraries,
registered installs and the standard locations under both Program Files directories, in that
order. It chooses Generals and Zero Hour together. Steam can have the games in different
libraries. The EA app can register one parent folder containing both games.

Use `-chooseInstall` to choose between multiple detected installations for one launch.
The list includes matching Windows Installed Apps entries. With only one usable installation
the game starts directly. This choice leaves the saved folders unchanged.

If detection fails, choose the Zero Hour folder containing `INIZH.big` or the EA collection
folder. If prompted, choose the Generals folder containing `Textures.big`. Run with
`-chooseData` to change the saved selection. For a single launch, use `-root "D:\Games\Zero Hour"`
and optionally `-generalsRoot "E:\Games\Generals"`. Unattended runs never open a picker.
Package overlays take precedence, and writes stay in the package or profile.
The Windows engine uses ANSI filenames. When a library path contains characters outside the
active code page, discovery uses its Windows short path if one exists.

The local configuration file is gitignored. Relative paths resolve from
the repository root. For example:

```json
{
  "buildDir": "build-win-gcc16",
  "runDir": "D:/Games/GeneralsModernized",
  "profileDir": "D:/Games/GeneralsModernizedProfiles/development"
}
```

The six Windows profiles are available in VS Code's **Run and Debug** menu, CLion's
run configurations and Zed's **task: spawn** picker.
Select **Windows: Publish and Play (thin executable)** to run
`powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File .\windows-game.ps1 PublishAndPlay`.
This incrementally builds the game with one Ninja job, refreshes the staged Windows overlays,
strips a copy of the executable, and launches it. Windows and Linux share the same release
overlay filter. Stock menus, gameplay rooms, and cursors come from the installed games. **Publish thin executable (only)** stops after
publishing. **Play (no debugger)** and **AI skirmish (no debugger)** launch the staged executable
with the same profile. **Build Release** builds the full executable in the configured tree.

For a single file to share, run **Windows: Publish standalone executable**.
VS Code also lists this profile under **Run Task**.
The PowerShell equivalent is
`powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File .\windows-game.ps1 PublishStandalone`.
Publishing requires NSIS 3. Install it in its default location, add it to PATH, or set
`nsisCompiler` in `windows-game.local.json` to the full path to `makensis.exe`. The publisher writes `GeneralsModernized.exe` with HD portraits and
`GeneralsModernized-OriginalPortraits.exe` with the installed games' portraits in the `Standalone` folder under
your configured `runDir`. Copy either file anywhere and double-click it on a Windows x64 machine with both games installed
and a Vulkan-capable driver. It carries the Windows runtime DLLs and the Modernized overlay.

Add `-PortableZip` to the publishing command to also create `GeneralsModernized-windows-x64.zip`.
Extract the complete ZIP and open `Play.cmd` to start from that folder.

The first launch of the standalone EXE extracts the runtime to `%LOCALAPPDATA%\GeneralsModernized\packages\<payload hash>`.
Later launches reuse it. The game uses its normal Windows player
profile. An explicit `ZH_USER_DATA_DIR` still overrides the profile. The launcher forwards game arguments and the game�s exit code. Players need only the EXE,
the installed games and the graphics driver. With the game closed, you can delete an old
payload hash directory to recover space. Launching that version again recreates its cache.

The Windows Vulkan build uses the Linux Modernized hotkey defaults. In the Classic scheme,
stock command buttons take their letters from the game labels. The in-game hotkey editor
saves overrides in the player profile. Ctrl+Shift+W cycles water reflections during play
and can be rebound there. These controls work with the stock Steam data alone.

**Options → Graphics → More... → HD Portraits** controls the bundled portrait pack independently
of graphics quality. It starts enabled, and accepted changes apply on the next launch. The smaller Original Portraits executable
always uses the artwork from the installed games. To build the standalone water preview, run
`cmake --build <build-dir> --target water_preview` in a Vulkan build.

To migrate an existing x64 Ninja cache that selected native Direct3D, reconfigure with
`-DZH_GAME_RENDERER=SDL_GPU -DZH_BUILD_SDL_GPU=ON`. To exercise the Vulkan device after building
`sdlgpu_standalone_smoke`, run `ctest --test-dir build-win-gcc16 -R sdlgpu_vulkan_device_smoke --output-on-failure`.

### Build options

| Option | Default | What it does |
|:--|:--|:--|
| `ZH_GAME_RENDERER` | SDL_GPU on POSIX and Windows x64, NATIVE_D3D on Windows ARM64 | select the full-game backend on ARM64 |
| `ZH_BUILD_SDL_GPU` | ON for an SDL game or standalone SDL build | build the reusable renderer |
| `ZH_SDL_GPU_DRIVER` | Vulkan, or Metal on macOS | select the SDL GPU implementation independently of the host platform |
| `ZH_SDL_GPU_ONLY` | OFF | configure renderer targets without the game and its platform dependencies |
| `ZH_GAME_DATA` | empty | a folder holding a Zero Hour install's `zerohour/` (and `generals/`), for the tests that read game data; without it they skip |
| `ZH_SANITIZE` | empty | Clang/GCC only: an `-fsanitize=` list; see [docs/porting/sanitizers.md](docs/porting/sanitizers.md) |
| `ZH_APP_BUNDLE_ID`, `ZH_X86_64_GENERALS` | see above | the macOS app |
| `ZH_PORTABLE_CMAKE` | empty | Linux: the CMake `linux_portable_check` runs inside the container |

## Running

The port does not include any game data. It needs an installed Zero Hour (Steam, EA App, CD or The First
Decade) with the original Generals it builds on. The engine finds the install in this order:

1. `-root <dir>` on the command line, used as given;
2. `InstallPath` in `Registry.ini` (the port's stand-in for the Windows registry, in the user data folder),
   if it still holds the game;
3. Packaged builds look for a complete installation in `~/Games`, `/Applications`, Steam libraries,
   CrossOver and Whisky bottles. If none is available, the game can pair Zero Hour with Generals
   in a different Steam library for this launch without writing either path to `Registry.ini`.
4. If the search fails, packaged builds ask for the Zero Hour folder containing `INIZH.big`.
   If the game still cannot find Generals, choose the folder containing `Textures.big` when prompted.
   The picker explains invalid choices and saves valid paths in `Registry.ini`. Flatpak's desktop
   portal shares only the selected folder. Steam Deck Game Mode has no picker, so use `-root` in
   Steam's launch options or select the folders once in Desktop Mode.
5. unpackaged builds: the executable's directory, as on Windows.

On Linux, `-chooseInstall` lists distinct installations for the current launch, including
portable `GameData`, saved folders, Steam libraries, manual copies and common Wine prefixes.
One match starts directly. With no matches, the usual folder chooser applies. An explicit
`-root` takes precedence. Unattended runs skip the list. Selecting from the list leaves
`Registry.ini` unchanged.

The fork's own data (its INIs, strings, windows and the upscaled art) is an **overlay** searched before the
install: inside the app bundle, beside the executable in the Linux package, or `-overlay <dir>` for a
development build (the `zh_overlay` target stages it into `<build>/overlay`). The install itself is never
written to: every root is read-only to the engine, and a write into it is refused and logged.

Settings, saves, replays and logs go to the user data folder: `~/Library/Application Support/Command and
Conquer Generals Zero Hour Data` on macOS, `$XDG_DATA_HOME` or `~/.local/share/Command and Conquer Generals
Zero Hour Data` on Linux. `ZH_USER_DATA_DIR` overrides it.

If a Linux package closes before the game window appears, check `Logs/DebugLogFile.txt` in the
user data folder. Logging starts before folder selection. Look for `Startup failed` if the
desktop could not display the error.

New switches, all platforms unless noted: `-hiddenwindow` (POSIX: windowed, never shown), `-offscreen` (POSIX: no
window at all), `-writableRoot` (POSIX, a test
harness's control, never a player's switch), and `-noDynamicLOD`, `-noaudio`, `-nologo` and `-novideo`,
which are now accepted in Release. A hidden or offscreen run is silent unless `ZH_ALLOW_AUDIO=1`.
`ZH_UNATTENDED=1` (or `-headless`) makes the message boxes that could wait for a person print to stderr and exit
instead.

The top right info strip (the clock, the frame rates and the connection) is the player's own `ShowNetBox` option,
on by default in every build. Upstream's `ShowHudOverlay` decides nothing here: the GameData.ini key is read and
ignored so an old file still loads, and `-showHudOverlay` is gone.

**Menu Layout** (Options, Display) chooses how the 800x600 menu layouts meet a wider screen. **Fit**, the default
on macOS and Linux, draws them at one scale, centred, so panels, logos and the map preview keep their shape;
the backdrop still fills the screen. **Stretch**, the default on Windows, widens them as before (1.2x at 16:10,
1.33x at 16:9). The command bar scales itself either way. `MenuLayout` in Options.ini (0 Stretch, 1 Fit).

### Nested mods and Empire of the Pacific Alliance

Generals Modernized 1.2.1 loads one mod entry at a time. Empire of the Pacific Alliance (EPA) 1.0
requires Rise of the Reds (ROTR) 1.87 PB 2.0. The tested chain was Zero Hour → ROTR 1.85 →
1.86 patch → 1.87 PB 2.0 → EPA 1.0. Installing each separately leaves EPA without its parents.

The first error depends on which archives the engine can see.

| Files loaded | First failure | Why it happens |
| --- | --- | --- |
| EPA alone | `AirforceGeneral.ini:8664` requires `SCIENCE_SpectreGunship3` | EPA supplies `Science.ini`. Without ROTR's `!Rotr_Blckr.gib`, the engine still reads the stock Air Force objects. |
| ROTR 1.86, PB 2.0 and EPA merged without exclusions | `Chaparral.ini:132` requires `ChaparralLocomotor` | When the engine scans the object directory, it still finds `Chaparral.ini` in `!Rotr_INI.gib`. EPA's `Locomotor.ini` has no definition for that unit. |

**Apply Patch** keeps files with different names. The 1.87 launcher selects a subset of the older
archives in `ROTRInternl187.dat`. To reproduce its selection without running the installer, use a
separate working folder outside the managed library. On Linux the library normally lives in
`~/.local/share/generals-modernized/`. Find each entry's ID in `Mods.ini` and copy its files
from `mods/<id>/`. Editing a managed copy directly invalidates its recorded digest.

1. Copy the [patched ROTR 1.86 files](docs/releases/v1.2.1-classic.md#patching-an-installed-mod)
   into the folder. Omit only `!Rotr_AI.gib` and `!Rotr_INI.gib` from this copy. Keep
   `!Rotr_Blckr.gib`, `!!Rotr_Patch.gib` and the remaining assets.
2. Use **Options → Mods → Import File** on `ROTR_187_PB_2_0.exe` as a separate entry.
   Copy only its four `!!Rotr_Intrnl_*.gib` archives (AI, Eng, INI and Main) into the working
   folder. This entry needs the older ROTR assets to run.
3. Add EPA's three `ROTRJapan3BPack` archives and `ROTRJapanScripts` at the same level.
   Preserve all leading exclamation marks and the original `.big` and `.gib` extensions.
4. To reuse an existing EPA profile, switch to Vanilla and restart, then select EPA in
   **Options → Mods** and check **Update this mod**. Use **Import Folder** on the complete
   working folder. Select the combined entry, choose **Prefer the mod**, press **Accept** and restart.

On Linux, Japan versus Russia on Tournament Desert (Brutal AI, seed 7) produced the same checksum
(`0xE0EA7AA3`) at frame 3,000 in live play, replay and a reload from frame 750.

#### When the EPA AI starts but never builds

For a new skirmish, leave **Advanced → Players → Strategic AI** unchecked. If the AI still idles,
check **Options → Mods → Prefer the mod** and the script provider. EPA's `!!!!!!!!!!ROTRJapanScripts.big` must win
`Data/Scripts/SkirmishScripts.scb` over `!!Rotr_Intrnl_AI.gib`. The log line beginning
`Skirmish map using standard scripts` identifies the selected path. A map with its own scripts
takes precedence. [SidesList.cpp](GeneralsMD/Code/GameEngine/Source/GameLogic/Map/SidesList.cpp)
chooses the script after the mod files have been mounted. For a report, collect the match log,
map, faction and `EnhancedRules` from the mod profile's `Skirmish.ini`. Bit `0x04` enables Strategic AI.

To reproduce on Linux 1.2.1, use Twilight Flame, seed 7 and $10,000. Leave human Japan idle in
slot 0 and put Easy AI Japan, USA, China, GLA, Russia and ECA in slots 1–6. Trace `Player::onUpgradeCompleted`
for `Upgrade_GeneralSelectionA/B/C` and count `AI BUILT` entries after frame 0 through frame 4,050.
The starting command center does not count.

| Test | AI players receiving a general | AI players building | World checksum |
| --- | --- | --- | --- |
| Complete EPA, Strategic AI off | 6/6 at frames 1–3 | 6/6 | `0xA9FA3233` |
| Same files, Strategic AI on (`-enhancedrules 04`) selects `SkirmishScriptsEnhanced.scb` | 0/6 | 0/6 | `0x4C0C31D1` |
| Strategic AI off, replace only the skirmish script with ROTR 1.87 PB 2.0's copy | 0/6 | 0/6 | `0x163845D5` |

All three runs logged `MOD SOURCES checked 22085, mismatches 0`. This checks the mounted archive
index against the manager's selection. It cannot tell whether the selected script fits the factions.
With the complete EPA files, all six factions also built on Medium and Hard with Strategic AI off.
The skirmish menu reproduced the same difference on Airport Assault [ROTR] against an Easy USA AI.

A separate Tournament Desert test isolated general selection. With Strategic AI on, seed 7, fixed
starts and idle human Japan, the Hard USA AI built nothing new by frame 5,400.
Adding just `8 shiftupgrade 1 AmericaCommandCenter_Real Upgrade_GeneralSelectionC` to the test
scenario produced a power plant at frame 545 and 11 new buildings by frame 5,400.
This is a diagnostic test. The workaround keeps EPA's own script in charge of general selection.

## How it works

**Platform layer.** Windows keeps `Win32Device`, DirectInput and Miles. Off Windows the window, events,
timers and entry point are SDL3 (`GameEngineDevice/*/SdlDevice`, `Main/PosixMain.cpp`); the file systems,
install discovery and crash handler are in `PosixDevice`; sound is the Miles API reimplemented on miniaudio
(`WWVegas/Miles6/miniaudio`), so `MilesAudioManager` compiles unchanged; text is rasterised by FreeType
behind the same seam GDI uses on Windows, with GDI's line metrics for the substitute fonts. CMake knows
`ZH_PLATFORM_WINDOWS` and `ZH_PLATFORM_POSIX`, with macOS and Linux only as refinements of POSIX.

**Renderer.** WW3D2 and W3DDevice are written in Direct3D 9: hundreds of its names and thousands of uses
outside `DX8Wrapper`. Rather than rewrite them, the port gives them a D3D9-shaped device of its own
(`GameEngineDevice/Source/Renderer/LegacyAdapter`, declared by `Libraries/Include/Platform/D3D9Posix.h`),
which links the separate native `sdlgpu` backend described above.
Resources live in CPU memory; draws resolve at draw time into cached SDL3 GPU pipelines, which are Metal on
macOS and strictly Vulkan on Linux, for Classic and Modern graphics alike. Linux startup reports
SDL's actual driver; optional RT failure retries ordinary Vulkan, and unavailable Vulkan is a startup
error (including `-offscreen`). `-headless` makes the same device with no window and
no GPU, as Windows' `-headless` keeps a real device and skips only the frame. D3DX's arithmetic is the port's
own (`d3dx9portable.cpp`), checked bit for bit against Microsoft's `d3dx9_43.dll` by an oracle test.

**Scaled displays.** The game's sizes are pixels, as on Windows, where it is DPI-aware. The window asks SDL for
a high-density drawable, and a windowed resolution is divided by the monitor's scale to get SDL's points. So on
Wayland at 150 % or 200 %, or on a Retina Mac, a 1280x720 window is 1280x720 pixels, drawn one to one rather
than stretched. Checked on headless sway (x1.5) and weston (x2), with Xvfb as the control; clicks land on the
same game pixels.

**Shaders.** The fixed-function and engine shader generators (`ffvertex.cpp`, `ffshader.cpp`,
`engineshader.cpp`) still emit HLSL, one language for every target. Off Windows that text goes through
glslang's HLSL front end to SPIR-V for Vulkan, then SPIRV-Cross (through SDL_shadercross) to MSL for Metal.
Programs are compiled ahead of need and cached. On Windows the generated
HLSL for Direct3D 9 and 11 is byte-identical to what it was, apart from the generator fixes listed below.

**Wide characters.** `WideChar` was `wchar_t`: 2 bytes on MSVC, 4 on Clang and GCC, which would change string
CRCs, network messages and replays. It is now `char16_t` on every platform (`Lib/WideChar.h`), with the
engine's own string functions in `Lib/WideCharFns.h` instead of the `wcs*` family. Non-ASCII in a literal is
written as a `\u` escape (`widechar_check` enforces it).

**LP64.** Windows is LLP64 and macOS and Linux are LP64, so `long` is 8 bytes off Windows. Wire and file
structures use fixed-width types, and `static_assert`s pin the layout of every packed network and W3D
structure, so a disagreement stops the build instead of desynchronising a game.

**Determinism.** The simulation must compute the same bits everywhere:
- `-ffp-contract=off`, `-fsigned-char` and `-fno-strict-aliasing` on every Clang and GCC build, keyed on the
  compiler (no FMA contraction, which MSVC never does).
- `Platform/MsvcFloatCasts.h`: a float converted to an integer out of its range is undefined in C++. MSVC x64
  lowers it to `cvttss2si`, and the engine relies on that answer; these helpers compute MSVC's result on every
  platform. `Lib/DetRound.h` does the same for the rounding conversions.
- D3DX's vector maths on the simulation path goes through the portable implementation on Windows too, because
  `d3dx9_43.dll` picks a different summation order on Intel and AMD CPUs (port defect 7).
- The multiplayer compatibility CRC uses a **build fingerprint** over tracked files under `GeneralsMD/Code`.
  CMake writes `generated/fingerprint/BuildFingerprint.manifest` in the build directory and refreshes it when
  the Git index changes. Source archives use the shipped files and exclude downloaded dependencies.

**E1**, the replay check (`Tools/replay-check.sh`, `replay-check.ps1` on Windows), plays a headless skirmish,
plays its replay back and plays the seed again, and compares the three runs' world CRCs. The pinned results
are seed 0 at 1200 frames `0x81C18E15`, seed 0 at 12000 `0x4452FB85` and seed 1 at 12000 `0x7F5B73D4` (logic at 30 Hz,
game speed 150, 40 s and 400 s of game time, measured on Windows x64 on 2026-11-12; no other platform has run these
yet). At game speed 100 the same runs end on `0x87792035`, `0xAF2D1FDD` and `0x084F009C`, the pins of the game before
the speed constant.
The pins before them, from upstream 1e94f8c7 on, were identical on macOS arm64, macOS x86_64 under Rosetta,
Linux x86_64 (GCC), Windows x64 and Windows ARM64 (MSVC; ARM64 from a Windows ARM64 CI run on the integrated
tree). Replays recorded on one platform play back on the others, and a two-host LAN match between macOS and
Linux keeps one world. Upstream gameplay data changes move the pins.

### Design decisions

1. Windows routes the simulation's D3DX maths through the portable implementation (port defect 7).
2. A CPU or GPU the engine cannot measure (Apple silicon, any Vulkan device) counts as meeting the top
   preset's requirement when the default detail level is chosen. POSIX only.
3. Linux is a target alongside macOS: SDL3 for the platform layer, miniaudio for sound, SDL3's GPU API for the
   renderer. Windows keeps its own.
4. Shaders stay HLSL; SPIR-V and MSL are derived (glslang, SPIRV-Cross). Measured on all 49 generated
   programs. glslang has deprecated its HLSL front end (removal not before about 2027); the fallback is DXC
   through the same call.
5. The compatibility CRC hashes the build fingerprint instead of the executable.
6. Text is rasterised with FreeType off Windows, with metric-compatible fonts on Linux.
7. POSIX and Windows x64 submit WW3D draws through the shared SDL adapter. Windows ARM64 keeps native Direct3D 9 and 11.
8. The POSIX engine uses the W3D factories, as Windows' own headless mode does.
9. The fork's data is an overlay the game mounts, never written into the player's install.
10. One vendored library is patched: SDL3 may make a Metal device with no window
    (`Libraries/Source/sdl3-metal-windowless.patch`, behind a hint), for machines with no window server.
11. Smooth motion: units are drawn between logic ticks, one tick behind. It changes the picture, never the
    game, and is on by default everywhere except Windows.

### Port rules

The comments cite these by number. Rule 2: platform differences go behind a named header with the reason in
its comment, not `#ifdef _WIN32` scattered through game code. Rule 3: nothing the simulation touches changes
behaviour; a change that moves a replay checksum is a bug. Rule 8: non-ASCII in a literal is a `\u` escape.
Rule 9: never start the engine with a real install as its root, because `GameEngine::init` deletes
`Data\INI\INIZH.big` from its root; tests run on a read-only farm of symbolic links (`Tools/install-guard.sh`
checks the install did not change). **Never define `_UNIX`**: it switches on Westwood's abandoned UNIX port
(`MSVCCompat.h` stops the build, `unix_define_check` checks the command lines). The only locale category the
game sets is `LC_TIME`.

Work items are named in comments by short labels: A (the POSIX device: A1 compiles it, A2 resources, A3
draws), B1 to B19 (portability: B1 wide characters, B2 clocks, B5 Win32 types, B7 W3D layout), C1 to C5
(POSIX engine, entry point, input, audio, crash reporting), D1 to D6 (renderer funnel, shaders, text), E1
(replay check), E3 (the x86_64/arm64 differential harness), L1/L2 (LAN, Vulkan), N1 (build fingerprint), P1 to
P3 (macOS app, macOS reach, Linux package), R1 (smooth motion), T1 (simulation terrain), V1 (video), W1/W2
(Linux, the first MSVC build), W-ARM64, X1 (a Windows Direct3D 12 renderer, since removed), X2 (Direct3D 11 measurements). M1 to M5 are the milestones: a headless build, a
headless game, the renderer funnel, a game that draws, and a game that ships.

## Testing

`ctest` in the build folder runs every suite: the engine's own (`test_gameengine`), the libraries', and the
port's (the POSIX device, the shader generators, the file systems, input, audio, LAN, packaging). With
`-DZH_GAME_DATA=<folder>` the data tests run too: `replay_check` (E1, including two 24000-frame matches),
`locomotor_check`, `net_check` (two copies of the game in one LAN match), the install and
overlay checks and more. Automated runs never make a sound or show a window.

The renderer is checked against **FFReference** (`Tests/ffreference`), Direct3D 9's fixed-function pipeline
computed in double precision from Microsoft's documentation, written independently of the device. It judges
the game's own captured draws (`ffref_capture_selfcheck`, `ZH_GPU_CAPTURE`) and the device's draws on the
machine's GPU (`ffref_gpu_selfcheck`). Where the documentation was ambiguous, Windows' own Direct3D 9 (WARP
and the reference rasteriser) settled it (`knownprobe_windows.cpp`, `f7probe_windows.cpp`).

Other checks: `arch_differential` (one source built for arm64 and x86_64 and run under Rosetta, the
architecture half of determinism), `d3dx_oracle` (against Microsoft's DLL), `test_msvc_float_casts` (against
MSVC's own casts on Windows), `license-headers.py --check`, `fingerprint-manifest.sh --check`,
`include_case_check` and `widechar_check`.

## Known issues and limitations

- **NVIDIA RTX 4060 capture comparison.** The two pixels previously reported outside tolerance
  on Ubuntu also reproduced on Windows. Point-sampling the captured BC1 texture isolated the
  difference to NVIDIA's four-colour palette interpolation. The reference now models that palette
  when a native BC1 texture is bound on NVIDIA. The affected draw matched at all 4,096 pixels on
  Windows. The earlier Linux run is recorded in [docs/linux.md](docs/linux.md#remaining-nvidia-comparison-failure).
- **Metal's 27 pixel differences.** Metal on Apple silicon forms its 2x2 derivative quads across an edge that
  two triangles of one indexed draw share, so a pixel beside that edge can take its neighbour's mip level.
  All 27 of Metal's disagreements with FFReference on the captured draw sets (243 pixels, worst 51/255) are
  this, and every one agrees when drawn a triangle per call. Measured on an M3 Pro only. Not fixed: the fix
  would draw every mesh unindexed.
- **Windows ARM64's D3DX has not yet run on an ARM64 machine.** The build has no `d3dx9_43.dll` and binds the
  port's own D3DX in its place (`d3dx9runtime.cpp`). That code was proved on x64, where `ZH_D3DX_PORTABLE=1`
  binds it instead of the DLL: `test_d3dx9portable_oracle` holds it against the DLL on a real device, and
  `tree-check.ps1 -NewEnv ZH_D3DX_PORTABLE=1` against the same exe on the DLL. Where it parts from the DLL, no
  game path goes: a luminance destination, `D3DX_FILTER_TRIANGLE`, a box filter over more than 2:1, a DXT3 or
  DXT5 block whose colour end points are out of order decoded on the CPU, and loading an image file.
- **Nothing installs the upscaled art on macOS or Linux yet.** The packages and the app play at the original
  textures unless the `Reforged*.big` are copied into `ReforgedArt/` in the user data folder by hand.
- **The Flatpak in the Steam Deck's Game Mode**: there is no folder dialog there, and `-root` names a folder the
  sandbox cannot see. Start it once in Desktop Mode to choose the folder, or grant it:
  `flatpak override --user --filesystem=<folder> io.github.shin_aska.GeneralsModernized`.
- **The portal's folder dialog itself is untested**: it needs a person to click it. The chooser logic behind it
  is tested headless, the Generals question included.
- **An `_INTERNAL` build has not been built.** A Windows x64 Debug build compiles and passes ctest and E1 (seed 0
  at 2400 frames, Release's pin) since 2026-09-29; before that it did not compile, and did not before the port
  either, for a different reason.
- **Texture stage 2 is invisible to the Direct3D 11 backend** (suspected, by reading: `shader.cpp` sets it
  through raw `DX8CALL`). Upstream's code, not the port's; not fixed.
- **`TheGameResultsQueue` is published to its thread without synchronisation** (ThreadSanitizer; benign on
  x86, not on ARM in principle). Not fixed.
- **Windows verification is partial.** Of the rows in docs/porting/windows-impact.md, 162 are verified on
  Windows, 63 partly and 101 open (as of 2026-10-02). What is left needs checks run in a Debug build, someone at
  a Windows screen (menus, text, input), a network game between two Windows machines, GameSpy, an AMD machine,
  or old replays and saves.
- Retail replays (32-bit `time_t` in the header) are probably misread by both 64-bit builds; unverified.
- On a case-sensitive file system, a user data folder with a capital letter in its path may break the random
  map's path, which the engine lowercases whole.
- The macOS app is ad-hoc signed, not notarised.

## Defects found while porting

Found by compiling with a second compiler, sanitizers and tests. "Fork" means introduced by this repository's
own changes, "upstream" by a specific upstream commit; the rest are in EA's release.

| # | Defect | Status |
|--:|:--|:--|
| 1 | Debug and `_INTERNAL` builds did not compile on x64 (live `__asm` in `PerfTimer.h`) | the `__asm` replaced; Debug still stops elsewhere |
| 2 | Double free in `AsciiString`'s reference count | fixed |
| 3 | `WWSaveLoad`'s pointer remapping never worked on x64 | fixed |
| 4 | An animation picks the wrong frame from frame 33 up | recorded |
| 5 | A non-ASCII player name could make an auto-saved replay's file name invalid | fixed by the wide-character work |
| 6 | Translated strings used as printf formats | recorded |
| 7 | Intel and AMD Windows machines compute a shell's flight path differently (`d3dx9_43.dll`) | fixed (decision 1) |
| 8 | A malformed font string in a map script reads past a stack buffer | kept, as Windows compiles it |
| 9 | Replay error boxes overstated their buffer to `FormatMessageW` | fixed |
| 10 | The score screen's "add buddy" always asks for profile 0 | recorded (GameSpy is gone) |
| 11 | A find handle opened and never closed | fixed |
| 12 | Writing a file whose last name has no `.` spins until `AsciiString` throws | fixed off Windows |
| 13 | A staging-room stats message sent a string's address | fixed |
| 14 | A 3D turn toward a goal exactly behind does not turn | recorded |
| 15 | A truncated replay header reads as 1023 U+FFFF characters | kept |
| 16 | With the save folder missing, the save list read the game folder and cleanup deleted its `.map` files | fixed |
| 17 | Fork: the logic catch-up let the water grid the simulation reads fall behind | fixed |
| 18 | A screenshot reads past its image when the width is not a multiple of 8 | fixed |
| 19 | Fork: a random map smaller than the generator's sizes can put two starts together | recorded |
| 20 | Fork: saving nudged every object's heading, so checkpointed replays diverged | fixed upstream too (d4c1f156) |
| 21 | Fork: under Direct3D 11 a scrolling texture does not scroll | fixed |
| 22 | Fork: generated vertex programs ignored `D3DRS_LOCALVIEWER` | fixed |
| 23 | Fork: under Direct3D 11 a light's own ambient colour is dropped | fixed |
| 24 | Fork: a generated `DOTPRODUCT3` stage did not write alpha | fixed |
| 25 | Fork: generated pixel programs never added the specular colour (Direct3D 9 and 11) | fixed |
| 26 | Fork: under Direct3D 11 a mesh's second vertex colour is ignored | fixed |
| 27 | Fork: a stage that generates coordinates or reads another stage's set sampled the wrong ones | fixed |
| 28 | A player's rank walks off its table on remote stats data | fixed |
| 29 | Fork: a POSIX LAN lobby hears no broadcasts | fixed |
| 30 | A map's water-track file, which a host can send, indexes past the wave table | fixed |
| 31 | The port: a cloned particle emitter `strdup`s NULL and the fog of war crashes off Windows | fixed |
| 32 | A dangling iterator in `LocomotorStore::reset` crashes or hangs a map with its own locomotor | fixed |
| 33 | Upstream (fbe8dc6f, 179e1f65): a `ReplaceModule` of an AI module dropped units' locomotors | fixed upstream too |
| 34 | Upstream (fbe8dc6f): a module added to a reskin erased its copied modules | fixed |
| 35 | The port: POSIX checkouts had LF INI files where Windows has CRLF, so the INI CRC differed and a Mac or Linux game could not join a Windows one | fixed (`.gitattributes`, the staged INIs) |
| 36 | The port: on Linux, text with a set character width (the shell's fonts) came out 24% narrower than on Windows, because Liberation Sans's average width stood in for Arial's | fixed |

Unnumbered, all fixed: a failed `UDP::Bind` leaked its socket; a challenge with no load movie read through
NULL; the game crashed when the drive holding its data went away (now it says so and exits); `Player::init`
wrote into a freed list node after every match; the debug library's crash box waited forever under
`-headless`; `d3d9.dll` was unloaded while textures still used it, which crashes on exit under Proton.

## Licence

See [NOTICE.md](NOTICE.md) and [LICENSE.md](LICENSE.md). Files the port added carry `Copyright 2026 İlyas
Akın` and GPL-3.0-or-later. Files EA released that the port changed keep EA's header exactly, with a
`Modified 2026 by İlyas Akın for the macOS/Linux port` line under it. `GeneralsMD/Code/Tools/license-headers.py
--check` verifies every file against these rules. Third-party libraries are fetched at pinned versions and keep
their own licences; the port's patches to them are the `Libraries/Source/*.patch` files.
