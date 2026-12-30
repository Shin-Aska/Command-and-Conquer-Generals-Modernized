# Generals Modernized — proposed Lua mod architecture

**Draft for 2027.** The proposed loader reads `main.lua` first. A standalone
mod would ship as a folder of Lua files and loose assets, with **no `.big`
archives, INI files or retail game data**.

```mermaid
%%{init: {"flowchart": {"nodeSpacing": 24}}}%%
flowchart LR
    accTitle: Generals Modernized Lua mod structure
    accDescr: The loader reads main.lua first. Skirmish uses the mod's own game definitions. Campaign, Challenge and visual overrides are optional.
    loader["Mod loader"] --> main["main.lua<br/>Entry point"]
    main --> menu["Menus<br/>Layout, style and actions"]
    menu --> art["Animated background or<br/>images by screen size"]
    menu --> skirmish["skirmish.lua<br/>Match setup and rules"]
    menu -.-> campaign["campaign.lua<br/>Linear or branching missions"]
    menu -.-> challenge["challenge.lua<br/>Opponent ladder"]
    main --> content["Game content<br/>No .big required"]
    content --> roster["Maps, factions, buildings,<br/>units and weapons"]
    content --> orders["commands.lua<br/>Build and train orders"]
    content -.-> players["ai.lua<br/>Engine AI profiles"]
    content -.-> effects["effects.lua<br/>Named effects"]
    main --> environment["Environment"]
    environment -.-> vegetation["vegetation.lua<br/>3D grass and foliage"]
    environment -.-> water["water.lua<br/>Classic and Modern water"]
    classDef entry fill:#ddf5ec,stroke:#258269,color:#104b3b,stroke-width:2px
    classDef module fill:#e8f0fc,stroke:#5279a9,color:#173b64
    class main entry
    class skirmish,campaign,challenge,orders,players,effects,vegetation,water module
```

Dotted lines mark optional extensions. The modder defines the menus,
their appearance and each button's action. Without `campaign.lua` and
`challenge.lua`, **Skirmish is the only play mode**. Showing that button
only needs `main.lua`. Starting a match also needs a playable map, opposing
players and the definitions their factions use.

The [botting roadmap](botting-roadmap.md) covers autonomous opponents
that players can install separately or mod authors can bundle.

## Where the game gets its content

- **Standalone** (`base = "standalone"`) uses engine defaults and the mod's
  own rules, units, maps, models, textures and sounds. A missing asset
  produces an error. The loader never searches retail archives for it.
- **With Zero Hour** (`base = "zero_hour"`), a mod can reuse installed
  INI definitions and assets. Authors can still keep every edit loose.
- **Without `main.lua`**, Vanilla and existing INI mods keep their current
  loading path.

## A standalone skirmish — Coastal Control

Start with a human and a computer playing the same faction on opposite
teams. Each starts with a headquarters, a builder and 1,000 credits. Build
a yard, train two mobile coastal guns and destroy the enemy headquarters.
One faction is enough to test the whole match.

```mermaid
%%{init: {"flowchart": {"nodeSpacing": 26, "rankSpacing": 34}}}%%
flowchart LR
    accTitle: Files used by a Coastal Control skirmish
    accDescr: The Breakwater skirmish uses the Harbor Guard faction and the Warden AI profile. Buildings and units share commands. The coastal gun uses DeckGun and an optional impact effect.
    setup["skirmish.lua<br/>Rules and slots"] --> maps["maps.lua<br/>Breakwater"]
    maps --> world["Loose .map file<br/>Terrain and starts"]
    setup -->|AI slot| profile["ai.lua<br/>Warden profile"]
    setup --> sides["factions.lua<br/>Harbor Guard"]
    sides --> buildings["buildings.lua<br/>HQ and Yard"]
    sides --> units["units.lua<br/>Builder and CoastalGun"]
    buildings --> orders["commands.lua<br/>Build and train"]
    units --> orders
    profile --> orders
    units --> weapons["weapons.lua<br/>DeckGun"]
    weapons -.-> fx["effects.lua<br/>CoastalSpray"]
    classDef shared fill:#ddf5ec,stroke:#258269,color:#104b3b
    class setup,orders shared
```

### The mod folder

```text
CoastalControl/
  main.lua
  skirmish.lua
  maps.lua
  factions.lua
  buildings.lua
  units.lua
  commands.lua
  weapons.lua
  ai.lua
  effects.lua
  maps/breakwater/breakwater.map
  terrain/shingle.tga
  models/hq.w3d
  models/yard.w3d
  models/builder.w3d
  models/gun.w3d
  ui/coast.ttf
  ui/tide.webm
  ui/coast-wide.png
  ui/coast-large.png
  ui/coast.png
  fx/spray.png
  audio/splash.wav
```

The first eight Lua files define the game. This match also uses
`ai.lua` for the computer opponent. Dropping `onImpact` lets the author
omit `effects.lua`, the spray texture and the splash sound. The mod
supplies any assets referenced inside the models.

Keep simple rules with the objects that use them. The HQ pays income,
each unit defines its movement and all targets take full damage. This
first match needs no separate economy, locomotor or armor files.

### How the files fit together

1. Read `main.lua` to select the API version and data source. Each play
   action maps to a file of the same name. Opening Skirmish reads
   `skirmish.lua`. The loader finds the other game definitions by filename.
2. Each file returns a table. Collect definitions by ID, then resolve
   references. For example, `Builder` offers `BuildYard`, which targets
   `Yard`. Units and buildings share one object namespace. Lists preserve
   order for slots, buttons and waypoints. IDs and paths match case exactly.
   Asset paths start at the mod root.
3. Validate the selected match before enabling **Start**. A missing
   reference should identify its owner, for example
   `units.lua → CoastalGun.weapon → unknown weapon DeckGun`. Report a
   malformed file with its path and line. An absent optional mode simply
   hides its button.
4. Build native game definitions once. Select one controller per occupied
   slot. Validate orders the same way for every player.

### Lua definitions

<details>
<summary>main.lua — menus and responsive backgrounds</summary>

```lua
-- main.lua
return {
  apiVersion = 1,
  base = "standalone",
  ruleset = { id = "coastal_control", version = "1.0.0" },
  menus = {
    main = {
      layout = "left",
      font = "ui/coast.ttf",
      background = {
        animation = "ui/tide.webm",
        images = {
          { minAspect = 21/9, src = "ui/coast-wide.png" },
          { minWidth = 1920, src = "ui/coast-large.png" },
          { src = "ui/coast.png" },
        },
      },
      buttons = {
        { label = "Skirmish", action = "skirmish" },
        { label = "Campaign", action = "campaign" },
        { label = "Challenge", action = "challenge" },
      },
    },
  },
}
```

The `ruleset` ID and version identify the game across profile renames.
Play the animation when enabled. Otherwise use the first image that
matches the window, checking again on resize. Omit `animation` to use
adaptive images alone.

</details>

<details open>
<summary>skirmish.lua — map, teams, starting credits and victory</summary>

```lua
-- skirmish.lua
return {
  map = "Breakwater",
  startingCredits = 1000,
  victory = "last_base",
  publicStarts = true,
  slots = {
    { team = 1, start = 1, faction = "HarborGuard", controller = "human" },
    { team = 2, start = 2, faction = "HarborGuard", controller = "ai", ai = "Warden" },
  },
}
```

These are the lobby defaults. `last_base` eliminates a player when they
lose their last building marked `countsForVictory`. The last team left
wins. Start locations are public here. Enemy units remain subject to fog
of war.

</details>

<details>
<summary>maps.lua — a loose map, its terrain and two starting positions</summary>

```lua
-- maps.lua
return {
  Breakwater = {
    label = "Breakwater",
    file = "maps/breakwater/breakwater.map",
    starts = { "Player_1_Start", "Player_2_Start" },
    approaches = { "Quay", "Bluff" },
    terrain = {
      Shingle = { texture = "terrain/shingle.tga" },
    },
  },
}
```

The mod's own `.map` supplies the heightfield, playable bounds, terrain
names and waypoint coordinates. Use `Shingle` throughout this first map.
Give each start room for the HQ, its exit and a yard. A slot's `start`
indexes the waypoint list from 1. Each occupied slot needs a distinct
start that exists on the map. Place `Quay` and `Bluff` on two different
ground routes between the bases. Both waypoints are public. What guards
them is hidden until spotted.

</details>

<details>
<summary>factions.lua — the playable side and its starting objects</summary>

```lua
-- factions.lua
return {
  HarborGuard = {
    label = "Harbor Guard",
    startingBuilding = "HQ",
    startingUnits = { "Builder" },
  },
}
```

Place the completed HQ on the assigned waypoint and the builder on free
ground beside it. The faction's other objects become available through
build and train commands. Player color belongs to the slot so the two
Harbor Guard armies remain distinguishable.

</details>

<details>
<summary>buildings.lua — headquarters, income, production and exits</summary>

```lua
-- buildings.lua
return {
  HQ = {
    label = "Headquarters", model = "models/hq.w3d",
    health = 1800, vision = 240, footprint = { 48, 48 }, exit = { 0, 40 },
    countsForVictory = true,
    income = { credits = 100, everySeconds = 10 },
    commands = { "TrainBuilder" },
  },
  Yard = {
    label = "Gun yard", model = "models/yard.w3d",
    health = 1000, vision = 180, footprint = { 40, 40 }, exit = { 0, 36 },
    cost = 400, buildSeconds = 10,
    commands = { "TrainGun" },
  },
}
```

`footprint` gives width and depth in world units. `exit` is the local
offset where a completed unit leaves the building. Only the HQ counts
for victory. Its periodic income funds replacements without a supply
network. The HQ is available at spawn only.

</details>

<details>
<summary>units.lua — a builder and a mobile gun</summary>

```lua
-- units.lua
return {
  Builder = {
    label = "Builder", model = "models/builder.w3d",
    health = 250, vision = 150, radius = 6,
    movement = { surface = "ground", speed = 35 },
    cost = 100, buildSeconds = 5,
    commands = { "BuildYard" },
  },
  CoastalGun = {
    label = "Coastal gun", model = "models/gun.w3d",
    health = 800, vision = 450, radius = 8,
    movement = { surface = "ground", speed = 25 },
    cost = 300, buildSeconds = 5,
    weapon = "DeckGun",
  },
}
```

Speed is in world units per simulation second. The engine supplies move
and stop for mobile units, plus attack and attack-move for armed units.
The command list adds the actions specific to this object.

</details>

<details>
<summary>commands.lua — the same build and train orders for players and AI</summary>

```lua
-- commands.lua
return {
  TrainBuilder = { kind = "train", target = "Builder", label = "Train builder" },
  BuildYard    = { kind = "build", target = "Yard", label = "Build gun yard" },
  TrainGun     = { kind = "train", target = "CoastalGun", label = "Train gun" },
}
```

Select a builder and click **Build gun yard** to choose a site. Select
the yard and click **Train gun** to queue a unit.
Prices and durations come from the target definition. Validate ownership,
availability, funds and placement before charging either player. One yard
and two guns cost exactly the starting 1,000 credits.

</details>

<details>
<summary>weapons.lua and effects.lua — damage, timing and optional presentation</summary>

```lua
-- weapons.lua
return {
  DeckGun = {
    delivery = "instant", targets = { "ground" },
    damage = 90, range = 400, reloadSeconds = 2,
    onImpact = "CoastalSpray",
  },
}
```

```lua
-- effects.lua
return {
  CoastalSpray = { texture = "fx/spray.png", sound = "audio/splash.wav" },
}
```

`ground` includes buildings and ground units. An instant hit needs no
projectile object. Two guns hitting the HQ for 90 damage each destroy it
in ten volleys, even with effects disabled.

An INI weapon in a mod using Zero Hour data can reference the same effect
without `units.lua` or `weapons.lua`.

```mermaid
flowchart LR
    accTitle: Two ways to use the same effect
    accDescr: DeckGun and an INI weapon reference CoastalSpray, defined in effects.lua with loose texture and sound files.
    unit["units.lua<br/>CoastalGun"] --> gun["weapons.lua<br/>DeckGun"]
    gun -->|onImpact| effect["effects.lua<br/>CoastalSpray"]
    ini["Optional INI weapon"] -.->|ProjectileDetonationFX| effect
    effect --> assets["Loose texture<br/>and sound"]
    classDef shared fill:#ddf5ec,stroke:#258269,color:#104b3b
    class effect shared
```

```ini
Weapon HarborCannon
  ProjectileDetonationFX = CoastalSpray
End
```

</details>

### Engine AI profiles

The second slot in `skirmish.lua` selects Warden from `ai.lua`.
The mod sets the build plan, priorities and tactics. The engine chooses
sites, assigns builders, assembles groups and handles combat. The profile
is read once. It needs no frame callback.

<details open>
<summary>ai.lua — Warden's priorities and default tactics</summary>

```lua
-- ai.lua
return {
  Warden = {
    priorities = { "defend_base", "rebuild", "attack" },
    maintain = {
      { actor = "HQ", command = "TrainBuilder", minimum = 1 },
      { actor = "Builder", command = "BuildYard", minimum = 1, site = "near_start" },
    },
    production = { { actor = "Yard", command = "TrainGun" } },
    attack = { unit = "CoastalGun", minimum = 2, target = "enemy_start" },
    tactics = { focusFire = true, kite = true, retreatBelow = 0.5 },
  },
}
```

Warden counts the starting builder and pending orders toward each
minimum. It rebuilds lost production, waits for funds and attacks with
at least two guns when the base is safe. The engine decides which target
to focus and whether a gun has time to move during a reload.

</details>

### Optional modes and graphics

<details>
<summary>campaign.lua and challenge.lua — independent play modes</summary>

```lua
-- campaign.lua
return {
  start = "harbor",
  missions = {
    harbor = { map = "maps/harbor.map", next = "ridge",
               branches = { convoy_saved = "channel" } },
    ridge = { map = "maps/ridge.map", next = "fort" },
    channel = { map = "maps/channel.map", next = "fort" },
    fort = { map = "maps/fort.map" },
  },
}
```

A victory at Harbor normally leads to Ridge. If the mission reports
`convoy_saved`, the player takes the Channel route instead. Save that
choice with campaign progress. Both routes end at Fort. Omit `branches`
for a linear campaign.

```lua
-- challenge.lua
return {
  rounds = {
    { opponent = "Admiral", map = "maps/harbor.map" },
    { opponent = "Marshal", map = "maps/fort.map" },
  },
}
```

</details>

<details>
<summary>vegetation.lua and water.lua — visual overrides</summary>

```lua
-- vegetation.lua
return {
  grass = { model = "models/grass.w3d", density = 0.6 },
  foliage = { model = "models/reeds.w3d", windStrength = 0.4 },
}
```

```lua
-- water.lua
return {
  classic = { scrollSpeed = 0.2 },
  modern = { waveHeight = 0.5, foam = true },
}
```

Omitted settings inherit the active graphics defaults. Changes to grass,
foliage and waves leave movement and collision rules alone.

</details>

## What Generals Modernized needs to supply

Today, [Windows](../GeneralsMD/Code/Main/WinMain.cpp) and
[Linux](../GeneralsMD/Code/Main/PosixMain.cpp) look for the game installation
before starting the mod manager. The [importer](../GeneralsMD/Code/Mods/Import.cpp)
skips loose Lua files. Standalone launch needs to read `main.lua` before
those checks. The following engine work is part of the proposal.

| Area | What the standalone path needs |
| --- | --- |
| Startup | Run the declarations in a restricted Lua environment. Supply [game defaults](../GeneralsMD/Code/GameEngine/Source/Common/GameEngine.cpp) for timing, camera, fog and player colors. Load only the selected folder and engine resources. Skip the retail shell map. |
| Players and map | Turn [factions](../GeneralsMD/Code/GameEngine/Source/Common/RTS/PlayerTemplate.cpp) into playable sides, supply neutral and observer slots, and use the [map starts](../GeneralsMD/Code/GameEngine/Source/GameLogic/System/GameLogic.cpp) to place each army. Register terrain textures from the mod. |
| Objects and combat | Build [object templates](../GeneralsMD/Code/GameEngine/Source/Common/Thing/ThingTemplate.cpp) from the tables. Supply draw, health, collision, movement, construction, production and death behavior. Default armor takes full damage. No power, upgrades or research are required for this match. |
| Controls | Provide a basic lobby, loading screen, HUD, selection, cursors, hotkeys and results screen without retail layouts, strings or icons. Turn [commands](../GeneralsMD/Code/GameEngine/Source/Common/System/CommandStore.cpp) into labeled buttons and use the same [placement checks](../GeneralsMD/Code/GameEngine/Source/Common/System/BuildAssistant.cpp) for players and AI. |
| Computer players | Resolve the selected `ai.lua` profile for each engine-controlled [skirmish slot](../GeneralsMD/Code/GameEngine/Include/GameNetwork/GameInfo.h). The [current loader](../GeneralsMD/Code/GameEngine/Source/GameLogic/Map/SidesList.cpp) can require `SkirmishScripts.scb`. Let standalone matches run without it. |
| Victory | Map `countsForVictory` to the [existing building check](../GeneralsMD/Code/GameEngine/Source/GameLogic/ScriptEngine/VictoryConditions.cpp). End the match when only one team has a qualifying building left. |

## What to prove first

**December 2026.** Start with four menu tests. Keep the example `main.lua`
and its artwork fixed and change only the files beside it.

| Optional mode files | Visible play buttons |
| --- | --- |
| Neither | Skirmish |
| `campaign.lua` | Skirmish, Campaign |
| `challenge.lua` | Skirmish, Challenge |
| Both | Skirmish, Campaign, Challenge |

**2027 priorities**

1. Open the menu from a loose folder without Generals or Zero Hour
   installed. Verify all four cases and resize the window to test the art.
2. Start Breakwater without retail files. Play against Warden, build a
   yard, train two guns and destroy the enemy HQ. Verify that losing the
   yard alone leaves the player in the match.
3. Test the shared effect in an INI mod and verify Classic and Modern
   graphics give the same simulation result.
4. Extend the [campaign manager](../GeneralsMD/Code/GameEngine/Source/GameClient/System/CampaignManager.cpp)
   beyond one fixed `NextMission`. Save and resume both routes from Harbor.
