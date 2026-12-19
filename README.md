# Command & Conquer Generals Modernized

Generals Modernized is a native 64-bit source port of **Command & Conquer: Generals** and **Zero Hour** for Windows and Linux. It keeps the original factions, balance and interface. Modern water, shadows, weather, HD portraits and widescreen HUD layouts are available as options. You can play both campaigns, Generals' Challenge, skirmish and multiplayer.

It is a fork of [Zero Hour Reforged](https://github.com/olcayseygan/CnCGeneralsZH-Reforged). This repository was previously named `CnCGeneralsZH-Reforged-Linux`.

![Command & Conquer Generals Modernized logo from the Zero Hour menu](.github/media/readme/zero-hour-modernized-logo.png)

## Requirements

- The original game files for both **Generals** and **Zero Hour**. [Generals on Steam](https://store.steampowered.com/app/2229870/) · [Zero Hour on Steam](https://store.steampowered.com/app/2732960/)
- A graphics driver that supports Vulkan.

## Download

Get the [latest release](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/releases/latest) from GitHub or our [official ModDB page](https://www.moddb.com/mods/command-conquer-generals-modernized).

Each platform has a full download with HD portraits and a smaller download that uses the portraits from your installed games.

[Release notes for 1.2.1](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/releases/tag/v1.2.1-classic)

### Windows (x64)

| File | Notes |
| --- | --- |
| `GeneralsModernized.exe` | HD portraits. Double-click to play. |
| `GeneralsModernized-OriginalPortraits.exe` | Original portraits, smaller download. |
| `GeneralsModernized-windows-x64.zip` | Portable build. Extract it and run `Play.cmd`. |

Steam installs are detected automatically, even when the two games are in different Steam libraries.

### Linux (x86_64)

| File | Notes |
| --- | --- |
| `generals-modernized-1.2.0-x86_64.AppImage` | HD portraits. |
| `generals-modernized-1.2.0-x86_64-original-portraits.AppImage` | Original portraits, smaller download. |
| Portable ZIP or tarball | Extract it and run `sh ./generals-modernized.sh`. |

```sh
chmod +x generals-modernized-1.2.0-x86_64.AppImage
./generals-modernized-1.2.0-x86_64.AppImage
```

DEB, RPM, Arch and Flatpak packages are also available. Native packages require glibc 2.31 or newer and fontconfig. See [Linux packages](PORTING.md#linux-packages).

## Non-Steam copies

Generals Modernized can use existing EA app, Origin, disc and The First Decade installations. You can leave both games where they are.

If the game can't find your files, select the Zero Hour folder containing `INIZH.big`. If asked for Generals, select the folder containing `Textures.big`. The game remembers these folders.

On either platform, add `-chooseInstall` to your launch options. If the game finds multiple installations, it asks which one to use for that launch only. With one installation, it starts directly. To specify the folder yourself, use `-root "<path to Zero Hour>"`.

### Linux

The game checks `~/Games` and Steam libraries. With `-chooseInstall`, it also searches common Wine prefixes. For a portable setup, put the Zero Hour files in `GameData/` beside the AppImage or launcher and the Generals archives in `GameData/ZH_Generals/`.

### Windows

The game checks registered installations and both `Program Files` and `Program Files (x86)`. For the EA app, you can select the parent folder containing both games. Use `-chooseData` to change the saved folders, or pair `-root` with `-generalsRoot "<path to Generals>"` for a single launch.

## Mods

You can play one mod at a time, offline only. Each mod has its own saves, replays and settings.

### How to import a mod

**We recommend a ZIP containing the mod's game files.** You can import it directly, even if the mod's installer is unsupported.

1. From the main menu, open **Options → Mods**.
2. Choose **Import File** for a ZIP, a supported installer or a BIG archive (`.big`, `.gib`, `.pak`, `.tdr`). For unpacked game files, choose **Import Folder**.
3. Select the mod under **Installed mods**, press **Accept** and confirm the restart.

To play without mods, select **Vanilla**, press **Accept** and restart.

### Supported installers

On Windows and Linux, Generals Modernized can open some `.exe` installers as archives. These include the Clickteam and Inno Setup installers we tested for **Reborn Omega**, **Rise of the Reds**, **Tiberian Dawn Redux** and **Red Alert Redux**.

The importer extracts game data without running the installer or loading the mod's executable or DLLs. If a ZIP contains only an `.exe`, the importer still needs to support that installer.

### Tested mods

| Mod | Import and compatibility notes |
| --- | --- |
| **Rise of the Reds 1.85** | Import `ROTRBeta_185.zip` with the default settings. To update to 1.86, use **Apply Patch** with `ROTR_Patch_186.zip`. |
| **ShockWave 1.201** | Import `ShockWaveV1201.zip` with the default settings. |
| **Reborn Omega 1.08** | Custom INI files and up to 27 command slots work. Some commands and effects still require Reborn's own executable. |
| **Zero Hour Enhanced 1.0.0** | Import the complete `Build` folder or a ZIP containing it. Leave the `.zhe` filenames unchanged. |
| **Generals Continue 3.02** | Import the full ZIP or the folder containing `!Continue30Ini.big` and `Data`. Look for the ZIP or folder name under **Installed mods**. |
| **Contra X Beta 2** | Import `ContraXBeta2.zip` directly. |
| **Contra 009 Final Patch 3** | Import `Contra009Setup.exe` directly. |
| **Operation Firestorm** | Both **Centered** and **Split** HUD layouts work without Control Bar Pro. |

### Tested total conversions

**Tiberian Dawn Redux** and **Red Alert Redux** have custom water support. For either mod, use one of these settings to avoid reflection issues.

- Under **Options → Water**, set **Water Style** to **Modern**.
- If Modern water slows the game down, use **Original** water. Under **Options → Mods**, select the mod and set **Water rendering** to **Disable custom reflections**.

**Cold War Crisis** worked in skirmish on a map with AI support. It uses the Generals Modernized main menu, and the campaign doesn't work as intended.

For **Red Alert 3 v1.0 Full**, import `ra3_Installer_v10Full.exe` directly. Set **HUD Placement** to **Split** to keep the radar and command buttons together in the right sidebar.

### Make your own mod

Include only the files you add or change. Keep their original paths under `Data/`, `Art/`, `Audio/`, `Maps/` or `Window/`. With **Prefer the mod** selected, the game checks loose mod files first, then mod archives, Zero Hour and Generals.

To halve the cost of a USA Construction Dozer, create a `CheapDozers` folder outside the game folder.

1. Use a BIG archive editor to extract `AmericaVehicle.ini` from Zero Hour's `INIZH.big` to `CheapDozers/Data/INI/Object/AmericaVehicle.ini`.
2. Find `Object AmericaVehicleDozer` in the file and change its `BuildCost` from `1000` to `500`.
3. Import `CheapDozers` with **Import Folder**, press **Accept** and restart. In a USA skirmish, a dozer should now cost $500 at the Command Center.

Generals Modernized imports a copy. To test changes, restart in **Vanilla**, select your mod, check **Update this mod** and import the folder again.

## Multiplayer

Use the same Modernized build on every machine. Determinism has only been checked with the same build on a single machine. Remote play and compatibility across platforms or releases are untested. See the [test notes](docs/linux.md#upstream-integration-validation-2026-11-16).

## Graphics and interface options

- **Modern graphics:** turn off **Options → Graphics → Original Graphics** and restart. See [water](docs/linux.md#modern-water-options), [weather](docs/linux.md#weather) and [ray tracing](docs/linux.md#hardware-ray-tracing-and-lighting).
- **Zero Hour main menu:** clear **Options → Interface → Menus → Original Main Menu**.
- **HUD placement:** **Options → Interface → HUD Placement** offers **Centered** and **Split**. Split puts the minimap on the left, commands in the center and the selection portrait on the right. Set **HUD Width** to **Full** to dock the outer panels to the screen edges. Both layouts keep the HUD in proportion on widescreen displays.
- **HD portraits:** **Options → Graphics → More... → HD Portraits** turns the 525 bundled portraits and command cards on or off. It is on by default in the full downloads. Press **Accept** and restart to apply. The smaller downloads always use the portraits from your installed games. See [portrait options](docs/linux.md#options-navigation).

## Screenshots

![An aircraft carrier and two battleships face Chinese artillery, Emperor tanks and infantry on a wooded coast](.github/media/readme/battle-replay.png)

| Generals main menu | Zero Hour main menu with Modern water |
| --- | --- |
| ![The gold Generals Modernized menu over a town with tanks and Humvees](.github/media/readme/generals-menu.png) | ![The blue Generals Modernized menu over a ship on modern water in the rain](.github/media/readme/zero-hour-menu.png) |

## Building

Packaged development builds are published as the `classic-x86_64-packages` artifact on successful `main` runs of the [build workflow](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/actions/workflows/linux-release.yml?query=branch%3Amain).

### Windows

The Windows x64 build uses MinGW-w64 GCC 16 and Ninja. After configuring, run `.\windows-game.ps1 PublishAndPlay` to build and launch the game. See the [Windows build guide](PORTING.md#sdl-gpu-renderer-and-windows-x64-gcc-build).

### Linux

Install the [build prerequisites](PORTING.md#linux) for your distribution, then:

```sh
git clone --branch main https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized.git
cd Command-and-Conquer-Generals-Modernized
./build-linux.sh Release
./build-linux/GeneralsModernized/bin/generals
```

More: [CLion run configurations](.run/) · [VS Code setup](docs/linux.md#vs-code-launch-setup) · [Linux test guide](docs/linux.md#checks-with-game-data)

Earlier Reforged Linux development is preserved on the [feat/reforged-linux](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/tree/feat/reforged-linux) branch.

## Contributing

When reporting a bug, include your operating system, GPU, driver version and any relevant logs. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

Built on EA's released source code, Olcay Seygan's [Zero Hour Reforged](https://github.com/olcayseygan/CnCGeneralsZH-Reforged), İlyas Akın's native port and TheSuperHackers' [GeneralsGameCode](https://github.com/TheSuperHackers/GeneralsGameCode).

[Notices](NOTICE.md) · [License](LICENSE.md)
