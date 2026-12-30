# Generals Modernized on Linux

## How to play

Choose a [Linux x86_64 download](../README.md#linux-x86_64) or [build from source](#build-and-run-on-x64).
You need a Vulkan driver and the original files for both Generals and Zero Hour.

Make the AppImage executable and launch it. For the portable archive, extract the
whole folder and run `sh ./generals-modernized.sh` inside it. Native packages
provide the `generals-modernized` command.

## Finding game data

The game checks saved paths, Steam libraries and `~/Games`. If prompted, select
the Zero Hour folder containing `INIZH.big` and the Generals folder containing
`Textures.big`. The game remembers your selections in `Registry.ini`.

Use `-chooseInstall` to select an installation for one launch. This also checks
common Wine prefixes. An explicit `-root "/path/to/Zero Hour"` takes precedence.
For a portable setup or a Steam Deck, see [non-Steam copies](../README.md#non-steam-copies)
and the [folder chooser instructions](../PORTING.md#running).

## Saves and settings

Settings, saves, replays and logs live in `~/.local/share/Command and Conquer Generals Zero Hour Data`.
If `XDG_DATA_HOME` is set, it replaces `~/.local/share`. Set `ZH_USER_DATA_DIR` to
override the whole profile path. If the game closes before a window appears,
check `Logs/DebugLogFile.txt` in that profile.

See [game settings](gameplay/settings.md) for graphics, hotkeys, water and simulation speed.

## Build and run on x64

Check the [Linux prerequisites](../PORTING.md#linux), then run these commands from the
repository root.

```sh
./build-linux.sh Release
./build-linux/GeneralsModernized/bin/generals
```

The build stages the executable and overlay together under `build-linux/GeneralsModernized/`.
To build just the executable, run `./build-linux.sh Release generals`.
If you prepared `build-linux/play-root` during [VS Code setup](#vs-code-launch-setup),
you can also launch against that directory from a terminal.

```sh
./build-linux/GeneralsModernized/bin/generals -root "$PWD/build-linux/play-root"
```

## Development profiles

The [VS Code profiles](../.vscode/launch.json), [CLion configurations](../.run/) and
[Zed tasks](../.zed/tasks.json) include Release builds and launchers. The Linux build
profiles use `gcc-16` and `g++-16`. **Publish thin executable (only)** updates
`~/Games/GeneralsModernized/bin/generals` and its overlay. **Publish and Play (thin executable)**
also launches it. For a different destination, pass its executable path to
`bash GeneralsMD/Code/Tools/publish-linux-executable.sh --build`.

### VS Code launch setup

Open the repository root in VS Code. The launch profiles expect `build-linux/play-root`.
To prepare it on a fresh checkout, follow [Checks with game data](#checks-with-game-data)
through the replay run with `--keep`. Copy the retained directory and its symbolic links
using the path printed by the script. Run this only if the destination is new.

```sh
cp -a /tmp/replay-check.REPLACE/root build-linux/play-root
```

Alternatively, set `-root` in [launch.json](../.vscode/launch.json) and
[tasks.json](../.vscode/tasks.json) to your Zero Hour folder. Look in `command`
for terminal launches and `args` for debugger profiles and process tasks.

In **Run and Debug**, choose a profile and press **F5**.

| Generals Modernized profile | Result |
| --- | --- |
| **Play (no debugger)** | Skip the intro and background map while keeping menu animations. |
| **AI skirmish (no debugger)** | Watch a seeded match with Brutal AI and a 12,000-frame limit. |
| **Play (Linux)** or **AI skirmish (Linux)** | Run the corresponding profile under GDB with [Microsoft C/C++](https://code.visualstudio.com/docs/cpp/launch-json-reference). |

The first two profiles use the [built-in terminal launcher](https://github.com/microsoft/vscode-js-debug/blob/main/OPTIONS.md#node-terminal-launch).
They are also available under **Terminal → Run Task** with the **Linux:** prefix.
All four build Release before launching and keep settings, saves and replays under
`build-linux/vscode-user`. For a Debug build, change the build task’s `Release` argument to `Debug`.

## Standalone packages

For a ZIP built against the current machine’s libraries, use **Linux: Make portable
release zip (this machine)** in VS Code or Zed. To distribute across Linux systems,
follow the [Linux package instructions](../PORTING.md#linux-packages).
The [release workflow](../PORTING.md#github-actions-builds-and-releases) checks
the portable build, both AppImage editions, DEB, RPM, Arch and Flatpak packages.

## Renderer checks

Every rendered Linux run uses SDL3 GPU with **Vulkan**, for both Classic and Modern graphics.
Startup prints SDL's actual GPU driver (`SDL GPU driver: vulkan`), including `-offscreen` runs.
An optional ray-query or hardware RT request can fall back to ordinary Vulkan on unsupported
hardware. It cannot select another renderer. A failure to create Vulkan stops startup with an
explicit error. The GPU-driver environment hint cannot override this requirement.

`-headless` simulation starts no SDL video or GPU device and remains independent of Vulkan.

Build [Water Preview](water/water-preview.md) with
`cmake --build build-linux --target water_preview`. See the [cloud renderer tests](volumetric-hazards/hazard-clouds.md#tests)
for toxin and radiation checks.

### Compare the GPU self-checks

Build the self-check and run it with a separate directory for the NVIDIA captures.

```sh
cmake --build build-linux --target ffref_capture_selfcheck
mkdir -p build-linux/gpu-check/nvidia
SDL_VIDEODRIVER=offscreen \
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/nvidia_icd.json \
ZH_USER_DATA_DIR="$PWD/build-linux/gpu-check/nvidia" \
  ./build-linux/ffref_capture_selfcheck
```

On the tested machine, using `/usr/share/vulkan/icd.d/intel_icd.json` with a separate user-data
directory selects the Intel GPU for comparison. Record the result for each driver separately.

### NVIDIA capture comparison

The [October 2026 build](#verified-environment) reported two pixels outside tolerance on NVIDIA. The
[platform guide](../PORTING.md#known-issues-and-limitations) explains the BC1 palette
correction. With that correction, the Linux 1.3.0 development build passed all three
comparable draws on an RTX 4060 and an Intel UHD 770. The reference renderer skipped a fourth
draw because the river shader leaves color channels undefined.

### Profile Modern water

Modern water uses compute shaders for FFT waves by default on supported Linux Vulkan GPUs.
Each workgroup transforms a full row or column at the selected wave resolution. The renderer
automatically uses raster if compute setup fails and retries a failed compute update with raster
at the same wave phase. To force raster, set `ZH_WATER_COMPUTE_FFT=0` at launch. Leaving it
unset or setting it to `1` enables automatic selection. Set `ZH_WATER_PROFILE=1` to see
`producer=compute` or `producer=raster` in the FFT setup log.

On Linux Vulkan, combine `ZH_WATER_GPU_TIMING=1` with `ZH_GPU_TIMING_LOGIC` and
`ZH_GPU_TIMING_CSV` to record GPU times for the water material, planar capture,
FFT, and scene colour and depth snapshots. The capture uses fence-synchronized
submissions. The CSV reports GPU completion intervals, recorded scope counts, and
the number of missing scopes for each sampled frame. Use a separate unsynchronized
run for frame-rate comparisons.

## Checks with game data

Commands below run from the repository root. Keep proprietary game files outside Git. Create a
data directory with a `zerohour` link to your install. The test tools use it to prepare
an isolated copy of the directory layout.

```sh
mkdir -p build-linux/game-data
ln -s '/path/to/Command & Conquer Generals - Zero Hour' build-linux/game-data/zerohour
```

For a Steam install, `zerohour/ZH_Generals/` provides the base game. If your base game is installed
separately, arrange a test install with its `ZH_Generals/` pointing to those files. Do not move or
overwrite the original archives.

Point CTest at the directory and run the suite.

```sh
cmake -S GeneralsMD/Code -B build-linux -DZH_GAME_DATA="$PWD/build-linux/game-data"
cmake --build build-linux
ctest --test-dir build-linux --output-on-failure
```

The checks that use game data cover install loading, replays and networking. They can
take longer than the unit tests.

### Repeat a match and its replay

```sh
GeneralsMD/Code/Tools/replay-check.sh \
  --generals "$PWD/build-linux/generals" \
  --data "$PWD/build-linux/game-data" \
  --seeds 0 --maxframes 12000 --keep
```

The harness builds a temporary file-link farm of the install, records a two-player AI skirmish,
plays its replay and repeats the seed. It compares the world checksum at the stopping frame and
checks that the AI built something. It also hashes the real install before and after. `--keep`
retains its logs, isolated user data and temporary root for inspection.

A passing comparison demonstrates same-machine, same-build determinism. Agreement with Windows,
another CPU architecture or another version requires separate evidence.

### Render a frame on NVIDIA

Use the temporary `root` path printed by the preceding `--keep` run. Set `play_root` below to that
path, or another test directory with real folders and individually linked files. Keep the
actual game install separate. The staged executable discovers its own overlay.

```sh
play_root=/tmp/replay-check.REPLACE/root
mkdir -p build-linux/render-check/user
ZH_UNATTENDED=1 \
ZH_USER_DATA_DIR="$PWD/build-linux/render-check/user" \
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/nvidia_icd.json \
  ./build-linux/GeneralsModernized/bin/generals \
    -offscreen -root "$play_root" -quickstart -noshellmap -multiInstance \
    -noFPSLimit -randommap 0 2 -autoskirmish 2 -gamespeed 150 -aidiff brutal -seed 0 \
    -observer -autocamera 10 -screenshot 900 -maxframes 1000 -logPrefix rendercheck
```

This was the NVIDIA ICD path on the tested Ubuntu install. Other systems may use a different path.
The screenshot is written as `sshotNNN.bmp` in the isolated user-data directory. `-offscreen` renders
through the GPU without opening a window. `-headless` runs the simulation without rendering.

For menu screenshots, `-screenshot` counts shell passes. Pace an offscreen menu with
`ZH_OFFSCREEN_HZ=60` so its opening animation has time to finish before capture.

### Check hazard clouds

Follow the [runtime check guide](volumetric-hazards/runtime-check.md) to test
toxin and radiation clouds in a match. Pass the retained `root` from
`replay-check.sh --keep` as `--root` to [`hazard-cloud-check.py`](../GeneralsMD/Code/Tools/hazard-cloud-check.py).

### Check asset preloading

See [asset preloading](gameplay/settings.md#asset-preloading) for the graphics
and audio timing switches. For background runs, use an isolated profile and the retained
test root. `ZH_ALLOW_AUDIO=1 ZH_AUDIO_BACKEND=null` exercises audio processing silently.

### Verified environment

The [earlier Linux validation run](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/blob/02e7a76055fc8b3d292bc80132ff0afb37cfc878/docs/linux.md#verified-environment)
used Ubuntu 26.04.1, GCC 16, an NVIDIA RTX 4060 and an Intel UHD 770.
Its test counts and replay checksums describe the October 2026 build.
See the [research archive](archive/research/README.md) for past experiments and benchmarks.
