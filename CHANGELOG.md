# Command & Conquer Generals Modernized changelog

[Windows and Linux releases](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/releases) · [Earlier Zero Hour Reforged Linux releases and development history](docs/archive/upstream-status.md)

---

## Unreleased

[1.3.0 release notes](docs/releases/v1.3.0-classic.md)

### Shared

- **Limit Superweapons** now gives General Alexander one superweapon
  at a time, down from four. **No Superweapons** now blocks her too.
  With **Pro Rules** enabled, she can still build one Particle Cannon
  when the host selects **Allow** or **Limit**.

- Changes to infantry turning and braking target a bug that could make
  soldiers appear to walk backward or sidestep in wide arcs when changing
  direction. As a side effect, some Zero Hour campaign missions can be
  tougher on **Hard**. In USA Mission 5, for example, the GLA can destroy
  your Command Center sooner. The difficulty modifiers are unchanged.

- The Toxin Tractor's **Contaminate** spray covers the same ground at every
  game speed and simulation rate. All four toxin clouds stay visible
  between sweeps in Modern graphics.

- Ground cover no longer pokes through clouds, aerial backdrops, satellite
  images or the avalanche slope in campaign cinematics. It reappears when
  the scenery moves away.

- **Ground Foliage** replaces decorative dead trees, firs and saplings
  with low plants suited to each landscape. Thorn acacias grow bushier.
  Trees placed by map designers keep their appearance and behavior.

- **Model Detail** replaces **Distant Detail**. Four presets control how
  much detail distant units and buildings keep. Choose **Full Geometry**
  for maximum detail at any distance. Players who had Distant Detail on
  keep that setting automatically.

- **Enhanced Trees** gives compatible trees fuller crowns using each
  map's models and textures. It also recognizes trees built into some
  campaign scenery. High and Ultra enable it in Modern graphics.

- **3D Grass** follows the planted rows on crop fields. Grass, flowers
  and ferns have new textures. On High and Ultra, fields look fuller at
  a distance. Even when fully zoomed out, taller clumps and flowers stay
  visible as gusts shade the tips. Grass detail fades in and out over 100 ms
  as you zoom, preserving the close-up view. With **Interactive Vegetation**
  on, active fires burn nearby ground cover and enhanced trees.

- Switching windows no longer skips campaign movies. Briefings and
  mission loading continue in the background. Hold Escape for one second
  to skip a movie. A bar below the prompt shows how long to hold.

- **Background FPS** under **Options > Display** limits drawing while
  another window has focus. It defaults to 30 FPS and leaves the match
  speed unchanged. Choose **Off** to keep the usual frame limit.

- Use **Options > Display > Shader Cache > Compile Missing** to prepare
  shaders and shared Vulkan pipelines for installed maps and campaign
  missions before playing them for the first time.

- The game now saves the Vulkan driver's pipeline cache between launches.
  Changing graphics cards or drivers can require a fresh cache.

- With asset preloading on, the animated main menu prepares its effects
  during the three-second title screen to prevent a hitch when it first opens.

- In Modern graphics, missile exhaust follows the tail through turns and
  between game updates. The glow stays attached at higher frame rates,
  and fast rockets leave fewer gaps between smoke puffs.

- In Modern graphics, buildings, vehicles and defenses dim smoothly when
  disabled or low on power and brighten gradually when they recover. EMP
  arcs are thinner and no longer strobe. In both graphics modes, the
  lightning icon plays its full animation without covering superweapon
  countdowns.

- In new offline skirmishes with **Unit Limit** enabled, Sentry Drones use
  one unit slot from the moment they are queued. A Stinger Site's three
  built-in defenders and vehicle add-on drones use no unit slots.

- Bomb Trucks now fade smoothly without a brief flash when they change
  disguise or a detector reveals them.

- With **Day/Night** enabled, Classic lighting no longer leaves a bright
  stripe across the ground as night falls.

- In Modern graphics, shadows no longer leave dark stripes across runways,
  Supply Drop Zones, rooftops and ship decks when the sun is low.

- Fixed a crash in Classic graphics when drawing 3D shadows for detailed
  unit models. It could happen in the animated main menu with Zero Hour HD.

- Switching to Classic graphics preserves your Modern settings. Ultra
  is unavailable until you turn off **Original Graphics**.

- **Modern water** ripples under explosions, steams under fire and shows
  active toxin and radiation fields. **Water Splashes** adds spray. Blasts
  just offshore can topple trees and scorch the bank. Individual waves
  remain visible during artillery barrages. Impacts stir sediment in the
  shallows, and active hazards tint the seabed. With Interactive Vegetation
  on, temporary blast marks extend across the waterline and fade with the
  marks on land. Heavy bombs, SCUD Storms, nuclear strikes and the Particle
  Cannon leave permanent marks on the shallow bottom. Saves keep waves in
  motion and restore the map's shoreline surf.

- With **Flood Physics** on, dam floods bend grass and sweep away shrubs.
  Buildings destroyed by the wave collapse in a burst of foam. The current
  carries debris downstream, with timber and crates floating longer than
  heavy rubble. Debris keeps drifting when you reload a save. Older builds
  may not load saves made while debris is afloat.

- **Interactive Vegetation** reads mod weapons and timed hazards automatically.
  Blast waves flatten grass and topple trees. Saves preserve falling trees,
  stumps, tracks and scorch marks without growing new shrubs around the damage.
  The effects follow game speed at every tick rate.
  Heavy impacts leave permanent scars. Poisoned plants recover when the field
  clears. Mod authors can override individual weapons and fields in
  [VegetationEffects.ini](GeneralsMD/Code/Data/INI/VegetationEffects.ini).

- **Heat Haze** now includes the old Heat Effects setting. It stays on if
  either setting was enabled. In Modern graphics it also controls the
  shimmer over fires, along lasers and behind missile exhaust.

- **Options → Display → Render scale** adjusts the 3D resolution from 50%
  to 100% in steps of five percentage points. Menus, text and the HUD stay
  at the display resolution.

- **Options → Display → Preferred GPU** shows the active GPU and lets
  you choose a different one for the next launch. Automatic prefers a
  compatible dedicated GPU. If your chosen GPU is unavailable, the game
  falls back to Automatic.

- **Options → Water → Water shading** lets you choose Full, Half or Quarter
  resolution for Modern water independently of the rest of the scene.
  Adjoining water surfaces meet without visible seams at lower settings.

- With **Original Graphics** off, all four presets use Modern water.
  Low and Medium use 65% and 75% render scale respectively, with Quarter
  water shading and reflections off. High and Ultra keep 100% render scale
  and Hybrid reflections, adjusting MSAA and water shading to the display
  resolution. At 4K both turn off MSAA. High uses Quarter water shading and
  Ultra uses Half. Existing High and Ultra profiles pick up the new presets
  on first launch after updating. Custom settings survive updates and
  resolution changes. Editing a preset setting during a match switches
  to Custom. The preset list, Original Graphics, map lighting, team glow,
  object shadow switches, smoke thickness and particle bounce stay locked
  until you return to the main menu.
  Path Tracing remains available under **Options → Water**.

- Modern water now limits extreme wave heights before they can cause
  rendering errors. Wake foam loses its directional streaks as it fades.

- In Options → Mods, rename a profile or clone it to keep different versions
  of a mod side by side. Each clone has its own settings, saves and replays.
  In Packages, preview which add-on supplies each file before changing the
  load order or excluding archives. If a save or replay needs a different
  setup, look for its 12-character ID in Versions.

- **Options → Mods** lets you move an inactive mod and its profile to
  another drive, undo a pending removal or restore a removed mod from
  retained files. **Reclaim Space** shows how much disk space you can
  free by deleting unused versions of removed mods.

- Options → Mods can import RAR, RAR5, 7-Zip and Deflate64 ZIP archives.
  It also reads self-extracting RAR, 7-Zip and ZIP packages and single-volume
  Inno Setup 5.1.2 installers using LZMA. It reads BIG archives and loose
  files from Smart Install Maker 5.04 packages such as Revolution Project 3.00.
  The importer extracts game data without running the installer. Use
  unencrypted, single-volume archives.

- Import Crash of War 0.73 and Zero Hour Escalated 7.1.2 from their ZIPs.
  For Project Raptor 9.1.28, select the full folder or its Zero Hour
  subfolder. Both choices use the Zero Hour files. Crash of War and Project
  Raptor can now start with their own `GenSecZH.big` inside a mod profile.

- Mods can play custom maps from the Vanilla Maps folder and Steam Workshop.
  A map in the active profile takes priority, including its preview and rules.
  Contra X Beta 2 can also be imported from a folder with supported add-ons.

- To keep separate Rise of the Reds setups, apply 1.86 to 1.85, then apply
  1.87 PB 2.0. Clone the PB2 profile twice. Use Apply Patch for Hanpatch 33.1
  on one copy and EPA 1.0 on the other. The original stays playable.

- ShockWave 1.201 and its Beta 8 patch can be imported from GenLauncher
  folders. Apply the beta to a copy of the base profile. Map previews now
  accept paths with either slash direction.

- The Skirmish lobby slider sets game speed from 0.5× to 2.0×. The simulation
  rate defaults to the original 30 ticks per second. You can adjust it from
  15 to 60 under **Advanced → Match rules**. At 1.0×, every tick rate plays
  at normal speed. Mods can no longer change the pace through
  FramesPerSecondLimit. The rendering frame cap is separate.

- **Auto-building** and **Repeat production** have separate switches in
  Advanced. Idle workers and dozers can pick up nearby unfinished buildings.
  Busy builders finish their current job first. With Repeat production on,
  hold Ctrl+Alt while clicking a unit or pressing its hotkey to keep
  producing it.

- When **Cash transfer** is enabled and a mod's diplomacy screen omits
  the money controls, the game supplies them on the Tab screen.

- Skirmish warns when Strategic AI would replace a mod's required scripts.
  You can turn it off for that match and keep your usual setting.

- HUD Scale starts at Auto and offers 20% to 200% in 5% steps. If the bar
  would be too wide, the label shows the size that fits. The game remembers
  your selection when you change displays or layouts.

- Split (Unified) gives supported factions a common steel frame with Player,
  Faction or Neutral accents. The original Split layout keeps Russia's cables
  and ECA's stars clear of the command buttons.

- In Split (Unified), construction progress, drop timers and beacon controls
  replace the command grid while selected. Small panels show the countdown
  even when the full label would not fit.

- Click a beacon's smoke to select it, even with a unit selected. Selling a
  USA Supply Drop Zone refunds half its cost. Timed construction in Tiberian
  Dawn Redux and Red Alert Redux uses the mod's Cancel command.

- In the unmodded game, Centered and Split use USA, China and GLA command
  bars redrawn at four times the original resolution in each dimension.
  Button positions and sizes stay the same at a given scale.

- In Split (Unified), the General Promotions screen follows HUD Scale and
  your accent color. It shows rank progress, unspent points and a check
  mark on purchased promotions. Choices that cost more than one point
  show their price.

- Split (Unified) fits all nine command columns in Contra 009 and Contra X.
  Their General Powers menus can show powers supplied by other units and
  buildings.

- The End of Days shows the General Powers menu when the first slot is a
  placeholder. In Tiberian Dawn Redux, the MCV can finish deploying its
  Construction Yard in the first GDI mission and after packing up a base.
  Fixed a crash while drawing shadows for objects hidden by fog.

- The single-player menu disables Generals Challenge when a mod has no
  playable Challenge generals. In the Challenge menu, Play stays disabled
  until you select an available general.

- Power Play campaigns can load large interface textures. Missing portrait
  backgrounds and experience bar decorations no longer leave purple blocks
  on the control bar.

- Timed salvage pickups from factories now expire, including those in
  older saves. This prevents long Contra matches from slowing down as
  pickups accumulate. Selectable wrecks still wait for collection.

- Brief combat flashes in The End of Days now disappear after one
  simulation tick when the mod sets a shorter duration.

- On a fatal Vulkan error, the game records the first failure and exits.
  Failed texture allocations no longer risk a second crash during cleanup.

- Fixed a crash when objects leave collision processing during a nested
  update. If you restart several times after a crash, the game now keeps
  the last crash session in `DebugLogFileCrash.txt` when it replaces
  `DebugLogFilePrev.txt`.

- New local skirmish replays remember the match's peace time, including
  a value set on the command line.

### Linux

- The AppImage and other Linux packages now find Generals and Zero Hour
  automatically when the two games are in separate Steam libraries.

- The game now logs folder selection errors before the main window opens.
  If the folder picker fails to open, a desktop message explains how to
  find the game files with `-root` or `-chooseInstall`.

## [Generals Modernized 1.2.1](docs/releases/v1.2.1-classic.md)

- Rapid mouse movement could cause the command bar and Promotions to miss a
  click. The game now keeps both the press and release when input arrives
  faster than it can be processed in one frame.

- Play Game and Main Menu now stay visible in mods that leave out part of
  the button artwork, including when you press a button.

- Menu and Promotions text continues to grow on high-resolution screens.
  It used to stop at twice its original size even as the menus grew.

- Skirmish and Select Map stay centered on ultrawide displays while the
  animated background fills the screen. On smaller screens, modded menus
  keep both rows of medals and the bottom buttons in view.

- The Zero Hour menu is the default for new profiles. Updating keeps your
  saved choice of main menu.

## [Generals Modernized 1.2.0](docs/releases/v1.2.0-classic.md)

### Shared

- Players with multiple installations can choose one for a single launch
  without changing their saved folders.

- With Heat Effects on, the ground around an idle Microwave Tank shimmers again
  in both Classic and Modern graphics. The orange glow behind the dish also
  stays visible in Modern graphics while the tank is idle or moving.

- Classic water no longer draws dark copies of units on the surface, including
  aircraft parked on the carrier in the second USA mission. Modern water keeps
  all four reflection modes.

- In Zero Hour's second USA mission, parked Raptors now rest on their wheels
  instead of hovering above the carrier deck.

- Options, Credits, the console and the startup log show the same release number.

### Windows

- Windows now finds EA app and disc installations that used to prompt players
  to install both games through Steam.

### Linux

- Debian, RPM and Arch packages now register as `generals-modernized`. The launcher,
  desktop entry and icons use the same name. The game still reads the data folder
  in older portable installations.

## [Generals Modernized 1.1.1](docs/releases/v1.1.1-classic.md)

- This patch fixed the automated build and release process. Gameplay was unchanged.

## [Generals Modernized 1.1.0](docs/releases/v1.1.0-classic.md)

- The lobby's Advanced button sits beside Limit Superweapons. Match rules,
  gameplay options and per-player settings have separate tabs with visible
  checkmarks and named player seats.

- The Particle Cannon's burning trail now makes infantry ragdolls tip over with a small push.
  Pathfinder shots give ragdolls a smaller jolt.

- On Hard, China and its three generals keep requesting reactors at the front and flanks of
  their base while power runs low. Their late-game reactor orders used to stall.

- Armed Sentry Drones can acquire targets while parked and stealthed. The King Raptor
  gains its upgraded armor when Countermeasures finishes.

- Nuke Cannons unlock neutron shells after research. Inferno Cannon shells detonate
  on impact, including shells with the Black Napalm upgrade.

- Scud Storms fire through their timed special power.

- The Stealth General's Saboteur can disable Chinese Internet Centers and destroy GLA
  fake buildings.

- On Medium, the Superweapon AI can build its first Barracks, the Air Force AI can
  build its first Strategy Center, and the Infantry AI can use its Minigunner Paradrop.

## [Generals Modernized 1.0.0](docs/releases/v1.0.0-classic.md)

### Shared

- The desktop and taskbar now show the gold Modernized eagle with a battle from Tournament Desert.
  The Original menu uses a gold **Generals Modernized** title, and the Zero Hour menu uses steel blue.
  The new title also appears at startup and on loading screens.

- **Options → Interface → Menus → Original Main Menu** switches between
  the original C&C Generals menu with warm colors and the Zero Hour menu.
  Press **Accept** to apply the change immediately in menus or when you
  return to the main menu after a match. Settings labeled **Original** and
  **Modern** retain their saved values.

- Restored the classic Options screen with nine tabs, native controls and
  the familiar Defaults, Cancel and Accept buttons. **Manage HD Assets**
  is on Graphics. **More** opens additional settings on Graphics, Effects,
  Controls and Interface. All graphics options, including Modern water,
  remain available. The HD pack and Download Sources captions appear in
  full, and download sizes follow the current pack list.

- HD textures and terrain, unit models, map models and online skins now have independent choices
  under Graphics → More → HD Artwork. All four start off, including for profiles with older HD
  settings. Downloading does not enable a pack. Accept and restart to apply a choice. Original
  Graphics and quality presets leave these choices alone, and Defaults clears them. Türkiye’s art
  archive is excluded.

- Restored the original 12 armies, five general ranks, faction command bars and cursors.
  The original rules and interface work with both Classic and Modern graphics.

- Removed Türkiye, the extra talent trees, Direct Strike, Apocalypse and Art of Defense.
  Automatic tunnel routing and other gameplay enhancements are opt-in. Players can still
  order units through GLA tunnels manually.

- With **Cash transfer** enabled, press Tab to choose an ally, set the amount
  and send money.

- Fixed a supply dock that could exhaust system memory when optional supply regrowth
  refilled an empty dock.

### Linux

- The Linux game window now displays **Command and Conquer Generals Modernized**.

- Improved rendering performance on Linux Vulkan in crowded helicopter scenes over Modern
  water, including the 100-helicopter test scene.
