# Command & Conquer Generals Modernized

Generals Modernized is a native 64-bit source port of **Command & Conquer: Generals** and **Zero Hour** for Windows and Linux. You can play the campaigns, Generals' Challenge, skirmish and multiplayer with Classic or Modern graphics.

It is a fork of [Zero Hour Reforged](https://github.com/olcayseygan/CnCGeneralsZH-Reforged). This repository was previously named `CnCGeneralsZH-Reforged-Linux`.

![Command & Conquer Generals Modernized logo from the Zero Hour menu](.github/media/readme/zero-hour-modernized-logo.png)

## Requirements

- The original game files for both [Generals](https://store.steampowered.com/app/2229870/) and [Zero Hour](https://store.steampowered.com/app/2732960/). Steam installations are detected automatically, even in separate libraries.
- A GPU and driver that support Vulkan.

## Download

[Latest release on GitHub](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/releases/latest) · [Official ModDB page](https://www.moddb.com/mods/command-conquer-generals-modernized) · [Changelog](CHANGELOG.md)

The filenames below are for 1.3.0. Choose **Original Portraits** for a smaller download that uses the artwork from your installed games.

### Windows (x64)

| File | Notes |
| --- | --- |
| `GeneralsModernized.exe` | HD portraits. Double-click to play. |
| `GeneralsModernized-OriginalPortraits.exe` | Original portraits. |
| `GeneralsModernized-windows-x64.zip` | Extract the ZIP and run `Play.cmd`. |

### Linux (x86_64)

| File | Notes |
| --- | --- |
| `generals-modernized-1.3.0-x86_64.AppImage` | HD portraits. |
| `generals-modernized-1.3.0-x86_64-original-portraits.AppImage` | Original portraits. |
| `generals-modernized-linux-x86_64.zip` or `.tar.zst` | Run `sh ./generals-modernized.sh` from the extracted folder. |

Open a terminal in your downloads folder and use your AppImage's filename in both commands.

```sh
chmod +x generals-modernized-1.3.0-x86_64.AppImage
./generals-modernized-1.3.0-x86_64.AppImage
```

Other [Linux packages](PORTING.md#linux-packages) include DEB, RPM, Arch and Flatpak. Native packages require glibc 2.31 or newer and fontconfig.

## Non-Steam copies

You can keep your EA app, Origin, disc or The First Decade installation where it is. If prompted, select the **Zero Hour** folder containing `INIZH.big` and the **Generals** folder containing `Textures.big`. The game remembers both folders.

For a single launch, use `-chooseInstall` to choose between installations or `-root "<path to Zero Hour>"` to specify a folder.

### Linux

The game checks `~/Games`. With `-chooseInstall`, it also searches common Wine prefixes. For a portable setup, put the Zero Hour files in `GameData/` beside the AppImage or launcher and the Generals archives in `GameData/ZH_Generals/`.

### Windows

The game checks registered installations, `Program Files` and `Program Files (x86)`. For the EA app, you can select the folder containing both games. Use `-chooseData` to change the saved folders or pair `-root` with `-generalsRoot "<path to Generals>"` for one launch.

## Mods

You can play one mod at a time, offline only. Each profile has its own settings, saves and replays.

### How to import a mod

1. Open **Options → Mods** from the main menu.
2. Choose **Import File** for a ZIP, RAR or 7-Zip archive, a supported installer or a BIG archive (`.big`, `.gib`, `.pak`, `.tdr`). For unpacked files, choose **Import Folder**.
3. Select the profile under **Installed mods**, press **Accept**, then choose **Restart Now**.

Select a profile, enter a new name and choose **Rename** or **Clone**. Cloning copies your settings and hotkeys. Existing saves and replays stay with the original.

To play without mods or update the active mod, select **Vanilla**, press **Accept** and restart. **Apply Patch** adds or replaces individual files. **Update this mod** replaces all the mod's files.

### Supported installers

The importer reads some Clickteam, Inno Setup and Smart Install Maker 5.04 installers without running them or loading the mod's executables or DLLs. We tested installers for **Reborn Omega**, **Rise of the Reds**, **Tiberian Dawn Redux** and **Red Alert Redux**.

If the installer isn't supported, import the unpacked game files from a folder or ZIP.

### Tested mods

**Generally compatible** mods load without a dedicated adapter. Generals Modernized automatically applies its built-in adapters. If a mod update changes the files an adapter relies on, the new version may not work until Generals Modernized is updated.

| Mod | Compatibility | Import and gameplay notes |
| --- | --- | --- |
| **Rise of the Reds 1.85** | Generally compatible | Import `ROTRBeta_185.zip`. Clone the profile if you want to keep 1.85. For 1.86, check **Apply Patch** and use **Patch from File** to open `ROTR_Patch_186.zip`. |
| **ShockWave 1.201** | Generally compatible | Use `ShockWaveV1201.zip` or the 1.201 folder from GenLauncher. |
| **Reborn Omega 1.08** | Adapter required for custom INI files | Up to 27 command slots work. Some commands and effects require Reborn's own executable. |
| **Zero Hour Enhanced 1.0.0** | Adapter required for archive selection | Import the full `Build` folder or a ZIP containing it. Keep the `.zhe` filenames unchanged. |
| **Generals Continue 3.02** | Generally compatible | Use the full ZIP or the folder containing `!Continue30Ini.big` and `Data`. Look for the ZIP or folder name under **Installed mods**. |
| **Contra X Beta 2** | Adapter required for archive selection | Use `ContraXBeta2.zip` or a folder with the base mod and supported add-ons. |
| **Contra 009 Final Patch 3** | Adapter required for archive selection | Import `Contra009Setup.exe`. |
| **Operation Firestorm** | Adapter required for missing models and animations | **Centered** and **Split** work without Control Bar Pro. |
| **Crash of War 0.73** | Adapter required to skip backup files | Select the ZIP. |
| **Zero Hour Escalated 7.1.2** | Adapter required for paths inside BIG archives | Select the ZIP. |
| **Project Raptor 9.1.28** | Adapter required to read `PatchZH.big` | Select the full folder or its `Command and Conquer Generals Zero Hour` subfolder. |
| **Generals 2: Revolution Project 3.00** | Adapter required for INI files | Choose **Options → Mods → Import File** and select `RevolutionSetup.exe`. |

### Tested total conversions

**Tiberian Dawn Redux** and **Red Alert Redux** require an adapter for campaign menus and models. Set **Options → Water → Surface → Water Style** to **Modern**. If you see streaks with **Original** water, select the mod under **Options → Mods** and set **Water rendering** to **Disable custom reflections**.

**Cold War Crisis** uses the Generals Modernized main menu. Select **Prefer the mod** and keep the bundled maps. The skirmish AI adapter reads the USA and Russia scripts from those maps. The campaign has known issues.

**Red Alert 3 v1.0 Full** requires an adapter to import `ra3_Installer_v10Full.exe`. Set **HUD Placement** to **Split** to keep the radar and commands together in the right sidebar.

### Make your own mod

Include only the files you add or change. Keep their original paths under `Data/`, `Art/`, `Audio/`, `Maps/` or `Window/`. With **Prefer the mod** selected, the game checks loose mod files first, then mod archives, Zero Hour and Generals.

To halve the cost of a USA Construction Dozer, create a `CheapDozers` folder outside the game folder.

1. Use a BIG archive editor to extract `AmericaVehicle.ini` from Zero Hour's `INIZH.big` to `CheapDozers/Data/INI/Object/AmericaVehicle.ini`.
2. Find `Object AmericaVehicleDozer` and change `BuildCost` from `1000` to `500`.
3. Import `CheapDozers` with **Import Folder**, press **Accept** and restart. In a USA skirmish, check that the Command Center offers a dozer for $500.

The importer copies your files. After editing `CheapDozers`, restart in **Vanilla**, select the profile, check **Update this mod** and import the folder again.

## Multiplayer

Use the same build on every computer. In our Linux test, two copies stayed in sync on one PC. We haven't verified remote play or matches across platforms or versions.

## Graphics and interface options

- At the main menu, turn off **Options → Graphics → Image → Original Graphics** to enable Modern graphics and quality presets. See [water](docs/gameplay/settings.md#modern-water-options), [weather](docs/gameplay/settings.md#weather) and [ray tracing](docs/gameplay/settings.md#hardware-ray-tracing-and-lighting).
- Uncheck **Options → Interface → Menus → Original Main Menu** to use the Zero Hour menu.
- Under **Options → Interface → HUD Placement**, **Centered** keeps the panels together. **Split** moves the minimap to the left in the base games. **Split (Unified)** gives supported factions a shared HUD and General Promotions layout. Adjust **HUD Scale** for size and **HUD Width** for spacing on wide screens.
- To use the original portraits in the HD build, open **Options → Graphics → More...**, uncheck **HD Portraits**, press **Accept** and restart. See [portrait options](docs/gameplay/settings.md#options-navigation).

## Screenshots

![An aircraft carrier and two battleships face Chinese artillery, Emperor tanks and infantry on a wooded coast](.github/media/readme/battle-replay.png)

| Generals main menu | Zero Hour main menu with Modern water |
| --- | --- |
| ![The gold Generals Modernized menu over a town with tanks and Humvees](.github/media/readme/generals-menu.png) | ![The blue Generals Modernized menu over a ship on modern water in the rain](.github/media/readme/zero-hour-menu.png) |

## Building

For a development build, download the `classic-x86_64-packages` artifact from a successful [workflow run on `main`](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/actions/workflows/linux-release.yml?query=branch%3Amain).

### Windows

Follow the [Windows build guide](PORTING.md#sdl-gpu-renderer-and-windows-x64-gcc-build) to configure a Release build with MinGW-w64 GCC 16, CMake and Ninja. From the repository root, run `.\windows-game.ps1 PublishAndPlay` in PowerShell to build and launch the game.

### Linux

Install the [build prerequisites](PORTING.md#linux) for your distribution, then run these commands.

```sh
git clone --branch main https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized.git
cd Command-and-Conquer-Generals-Modernized
./build-linux.sh Release
./build-linux/GeneralsModernized/bin/generals
```

[CLion run configurations](.run/) · [VS Code setup](docs/linux.md#vs-code-launch-setup) · [Linux test guide](docs/linux.md#checks-with-game-data)

The [feat/reforged-linux](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/tree/feat/reforged-linux) branch preserves the earlier Linux port of Zero Hour Reforged.

## Contributing

When reporting a bug, include your operating system, GPU, driver version and any relevant logs. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

Built on EA's released source code, Olcay Seygan's [Zero Hour Reforged](https://github.com/olcayseygan/CnCGeneralsZH-Reforged), İlyas Akın's native port and TheSuperHackers' [GeneralsGameCode](https://github.com/TheSuperHackers/GeneralsGameCode).

[Notices](NOTICE.md) · [License](LICENSE.md)
