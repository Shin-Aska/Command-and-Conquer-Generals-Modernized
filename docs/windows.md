# Generals Modernized on Windows

## How to play

Choose a [Windows x64 download](../README.md#windows-x64) or [build from source](#build-and-run-on-x64).
You need a Vulkan driver and the original files for both Generals and Zero Hour.

Double-click either standalone EXE. For the portable ZIP, extract the whole folder
and run `Play.cmd` inside it.

## Finding game data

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

## Saves and settings

The packaged game keeps settings, saves, replays and logs in
`Documents\Command and Conquer Generals Zero Hour Data` by default.
Localized installations can use a different folder name. Set `ZH_USER_DATA_DIR`
to override the whole profile path. [Development profiles](#development-profiles)
keep their own saves.

See [game settings](gameplay/settings.md) for graphics, hotkeys, water and simulation speed.

## Build and run on x64

Use PowerShell from the repository root with CMake 3.20 or later, Ninja, Git for Windows, Python 3
and native MinGW-w64 GCC 16 on `PATH`. The [Windows build workflow](../.github/workflows/windows-standalone.yml)
uses GCC 16.1.0 for x86-64 with MCF threads, SEH and UCRT. Publishing copies
`libmcfgthread-2.dll` and `libgcc_s_seh-1.dll` from the compiler directory.

Configure a fresh Release build with the default SDL3 GPU renderer and Vulkan.
For tests that need game data, set `ZH_GAME_DATA` to a directory containing
`generals` and `zerohour` folders or junctions. You can leave the variable unset for a normal build.

```powershell
& .\GeneralsMD\Code\Tools\vendor.ps1 -SdlGpu -NoAddons
cmake -S GeneralsMD/Code -B build-win-gcc16 -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=gcc.exe -DCMAKE_CXX_COMPILER=g++.exe `
  "-DZH_GAME_DATA=$env:ZH_GAME_DATA"
.\windows-game.ps1 PublishAndPlay
```

[`windows-game.ps1`](../windows-game.ps1) builds `generals` with one Ninja job, strips a copy
of the executable, stages the runtime DLLs and release overlay, then launches the game.
For a build alone, run `cmake --build build-win-gcc16 --target generals --parallel 4`.
The [platform guide](../PORTING.md#windows) covers `build.bat` and Windows ARM64.

To reuse an older x64 Ninja cache that selected native Direct3D, reconfigure with
`-DZH_GAME_RENDERER=SDL_GPU -DZH_BUILD_SDL_GPU=ON`.

## Development profiles

The [VS Code launch profiles](../.vscode/launch.json), [CLion configurations](../.run/) and
[Zed tasks](../.zed/tasks.json) call the same PowerShell script. Use these actions after configuration.

| Action | Result |
| --- | --- |
| `Build` | Build the full executable in the configured tree. |
| `Publish` | Build and refresh the staged copy without launching. |
| `PublishAndPlay` | Refresh the staged copy and launch it. |
| `Play` | Launch the existing staged copy. |
| `Skirmish` | Start an AI skirmish with the staged copy. |
| `PublishStandalone` | Create [standalone packages](#standalone-packages). |

By default, the script stages the game in `$HOME/Games/GeneralsModernized` and keeps
development saves in `%LOCALAPPDATA%\GeneralsModernized\ide-profile`. It reuses the
old Zero Hour Reforged profile if the new one is absent.

To override those paths, create `windows-game.local.json` in the repository root.
Git ignores this file. Relative paths start at the repository root. Choose direct
paths outside Steam for staging and profiles. Keep `runDir` separate from `buildDir`
and `GeneralsMD\Run`.

```json
{
  "buildDir": "build-win-gcc16",
  "runDir": "D:/Games/GeneralsModernized",
  "profileDir": "D:/Games/GeneralsModernizedProfiles/development"
}
```

### VS Code launch setup

Open the repository root and choose **Windows: Publish and Play (thin executable)**
in **Run and Debug**. Press **F5** to build and launch. After publishing, use
**Windows: Play (no debugger)** or **Windows: AI skirmish (no debugger)** to run
the staged game again without rebuilding.

## Standalone packages

Use **Windows: Publish standalone executable** in the IDE or run the following command.

```powershell
.\windows-game.ps1 PublishStandalone -PortableZip
```

Publishing requires NSIS 3. The publisher looks for `makensis.exe` in its default
location or on `PATH`. To specify its full path, set `nsisCompiler` in
`windows-game.local.json`.

The `Standalone` folder under `runDir` contains `GeneralsModernized.exe` with HD
portraits and `GeneralsModernized-OriginalPortraits.exe` with the installed games'
portraits. Both include the Windows runtime DLLs and Modernized overlay.
`-PortableZip` also creates `GeneralsModernized-windows-x64.zip`.

The standalone EXE extracts the runtime to
`%LOCALAPPDATA%\GeneralsModernized\packages\<payload hash>` on first launch.
Later launches reuse it. With the game closed, you can delete an old payload
folder to recover space. Launching that version recreates it. The launcher forwards
game arguments and the game's exit code.

## Renderer checks

Both Classic and Modern graphics use SDL3 GPU with Vulkan on Windows x64.
Run the Vulkan device test from the configured build.

```powershell
cmake --build build-win-gcc16 --target sdlgpu_standalone_smoke
ctest --test-dir build-win-gcc16 -R '^sdlgpu_vulkan_device_smoke$' --output-on-failure
```

Build [Water Preview](water/water-preview.md) with
`cmake --build build-win-gcc16 --target water_preview`.
See the [cloud renderer tests](volumetric-hazards/hazard-clouds.md#tests)
for toxin and radiation checks.

## Checks with game data

[`windows-ci.ps1`](../windows-ci.ps1) runs the build, CTest, desktop GPU checks
and replay comparisons. It uses `build.bat` and the `build64` directory on x64.
Keep this directory separate from the `build-win-gcc16` development build.
Run from the repository root with a Windows desktop session available and
permission to create symbolic links.

### Repeat a match and its replay

Replace `D:\GameData` with a directory containing the `zerohour` and `generals`
installations. The replay check expects the base game archives to be available
through `zerohour\ZH_Generals`.

```powershell
.\windows-ci.ps1 -Platform x64 -DataDir 'D:\GameData' -Seeds 0 -MaxFrames 12000
```

The script creates a separate directory of file links and an isolated profile for
each run. It checks the original Zero Hour files before and after the runs.
[`replay-check.ps1`](../replay-check.ps1) compares the recorded match and replay
checksums at the requested frame. To compare builds, supply `-ExpectCrc` with
a known checksum for the same revision, game data, seed and frame count.
