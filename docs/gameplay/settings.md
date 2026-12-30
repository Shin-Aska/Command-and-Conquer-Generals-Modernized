# Generals Modernized settings

The [Windows x64](../windows.md) and [Linux](../linux.md) builds share the same game settings.
At the main menu, turn off **Options → Graphics → Image → Original Graphics** to enable
Modern graphics. Press **Accept** before starting a match. Each player can choose their
own graphics in multiplayer.

| Where to look | Settings |
| --- | --- |
| Display | [Asset preloading](#asset-preloading) |
| Graphics | [Portraits](#options-navigation), [hardware ray tracing and lighting](#hardware-ray-tracing-and-lighting) |
| Effects | [Terrain](#terrain-and-ground-foliage), [weather](#weather), [battle marks](#battle-marks), [hazard clouds](#hazard-clouds), [aircraft wash and crashes](#aircraft-wash-and-crash-effects) |
| Water | [Waves and shading](#modern-water-options), [reflections](#water-reflections), [splashes](#water-splashes) |
| Interface | [Main menu](#menu-appearance), [HUD layouts](../../README.md#graphics-and-interface-options), [mission speed](#simulation-speed) |
| Skirmish lobby | [Game speed and simulation ticks](#simulation-speed) |
| Hotkeys | [Command buttons and shortcuts](#hotkeys) |
| Mods | [Import and manage offline mods](../../README.md#mods) |

## Options navigation

On Graphics, Controls and Interface, **More...** opens additional settings.
**Back** returns to that tab’s first page.
**Cancel** discards changes and **Accept** applies and saves them. Effects shows **Shadows**,
**Battlefield**, and **Smoke & Particles** on one page. Water shows **Surface**, **Waves**, and
**Water Optics**. The version line shows **Generals Modernized** and the release
number from [`CLASSIC_VERSION`](../../CLASSIC_VERSION).

**Graphics → More... → HD Artwork → HD Portraits** controls the bundled portraits independently of Original
Graphics and quality presets. It starts enabled for fresh and existing profiles. Press **Accept**
to save a change for the next launch. **Cancel** preserves the saved choice and **Defaults** enables
it. The Original Portraits AppImage and Windows executable use the installed games' portraits
regardless of this setting. The other packages include the HD pack. Pictures missing from
the pack keep their original game artwork. The original Generals and Zero Hour game data still
comes from your own installation.

## Menu appearance

**Options → Interface → Menus → Original Main Menu** selects the original C&C Generals
menu, warm colours and menu music when its layout and artwork are installed. Files bundled in
Zero Hour's `ZH_Generals` directory count too. Without a saved preference, the checkbox starts
unchecked and the game uses the Zero Hour menu. If the original menu files are missing, the
checkbox is disabled and the saved choice returns when the files are installed again.
**Accept** applies the change immediately in menus or when you return to the main menu after
a match. **Cancel** discards edits. **Defaults** clears the checkbox.
With shell maps disabled or the optional original shell map
missing, the original menu uses its static background and music. Explicit shell-map overrides
keep their own scene and music. Each original USA, GLA and China campaign is offered only when
all its configured mission maps are installed. Zero Hour campaigns, skirmish and Options remain
available independently. The `UseOriginalMainMenu = yes/no` preference leaves graphics, HD Portraits and match rules unchanged.

## Simulation speed

Use the **Game Speed** slider in the skirmish lobby to choose 0.5×, 1.0×, 1.25×, 1.5× or 2.0×.
**Advanced → Match rules → Simulation ticks** sets the number of updates per game second
from 15 to 60. The default is 30. At 1.0×, a 10-second build takes 10 seconds at any tick rate.
The rendering frame limit is separate.

Campaign and Generals' Challenge use **Options → Interface → Game Speed → Mission Speed**.
Changes apply to the next mission.

## Hotkeys

In the Classic scheme, stock command buttons take their letters from the game labels.
Use **Options → Hotkeys** to change bindings. The game saves overrides in your player
profile. The [water reflection shortcut](#water-reflections) also works with stock Steam data.

## Asset preloading

**Options → Display → Menus → Preload Assets** is on by default. It loads sounds into
memory and prepares graphics pipelines while the map loads. This can extend loading
time, especially on a cold driver cache. Changes apply to the next map.

<details>
<summary>Audio cache, graphics warmup and timing checks</summary>

Mission loading retains scripted sound effects, dialogue and music, the map drawables’ ambient
and movement sounds, unit voices, and sounds named in loaded effect definitions in a bounded
256 MiB cache. Mission audio and voices of units already on the map get the budget first, then
voices from every loaded object template and voice-tagged audio events, then the wider effect
library. This covers units built or reinforced later, all factions, inherited/reskinned voices,
and `Voice...` entries in `UnitSpecificSounds`, including special and upgraded commands. Creation
and fear responses are collected from their template slots even when they lack the voice flag.
Each encoded file is limited to 16 MiB. Missing files and files beyond
those limits keep the normal loading path. Both action branches, grouped scripts and audio-wait
conditions are scanned without executing scripts or selecting random sound variants. Effect
definitions and object templates are inspected without playing effects, using their current map overrides. Localization
and map audio overrides are resolved before caching. Streams receive independent RAM files, and
the cache is released between missions. Sound-effect decompression still uses the existing sample
cache. The game reads cached sounds from memory and decodes them as needed.

The setting also starts Vulkan shader and pipeline compilation after the map and its overrides are read.
Workers prepare water, terrain, models, foliage, shadows and MSAA variants while the world loads.
The renderer checks the final water geometry after restoring saved elevations and waits for all
queued pipelines. In single-player games it also renders the loaded view behind the loading
screen without advancing the simulation. Classic renders it once. Modern can retry up to
five times in a 350 ms window if a pass takes longer than one simulation tick. On Linux,
Modern also uses idle time during the campaign fade to keep the GPU from downclocking.
`RENDER VIEW PRELOAD` reports pass counts and elapsed time.
Materials first encountered during play can still compile on demand.
`RENDER PRELOAD BEGIN` and `RENDER PRELOAD` report pending jobs, unavailable
combinations and time spent waiting.

- `ZH_RENDER_PRELOAD=0` disables graphics warmup.
- `ZH_AUDIO_PRELOAD=0` disables audio preloading regardless of the saved setting.
- `ZH_AUDIO_TIMING=1` reports stream opens and slow audio reads or sample loads
  to stderr, including filenames. `AUDIO PRELOAD` in the debug log reports the file count,
  resident size, skipped files and loading time.

</details>

## Hardware ray tracing and lighting

Enabling **Options → Graphics → More... → Quality → Hardware RT** tests the
current graphics device. The Ultra preset also runs this check. **Accept** saves
a successful choice. If the test fails, the checkbox stays clear. The game
checks the device again on the next launch if Hardware RT is enabled.

- **Sun shadows** use hardware ray queries for eligible static buildings when
  mapped shadows are active. Other casters use the shadow map. With hardware ray
  tracing off or unavailable, the full pass uses mapped shadows. The renderer reuses static building
  geometry as the camera moves. To diagnose a hitch, set `ZH_HARDWARE_SUN_DIAGNOSTICS=1`
  before launch to log scene builds, depth-cache reuse and shadow timings to stderr.
  Capturing this verbose output can affect frame times.
- **Modern water** uses hardware queries to speed up the screen-space search
  in SSR and Hybrid. Hybrid also draws its planar reflection. **Path Tracing**
  uses hardware ray queries when available and otherwise traces with software
  shaders. See the [water reflection guide](../water/water-preview.md#reflections).

**Options → Graphics → More... → Light & Glow → Sun Shafts** offers **Off**, **Low** and **High**
with Original Graphics off. The SDL renderer also softens fog-of-war edges
automatically with Original Graphics off on supported devices. Both effects are
independent of the hardware ray tracing checkbox. Fog smoothing affects only the
picture. The game still uses the same visibility rules.

## Battlefield effects

### Terrain and ground foliage

Under **Options → Effects → Battlefield**, the following settings affect full-detail terrain.

- **Ground Relief** uses sunlight to bring out stones, cracks and ridges.
- **Ground Foliage** adds shrubs, twigs, pebbles and rocks on suitable ground.
- **3D Grass** controls grass density and how far individual blades stay visible.
- **Interactive Vegetation** lets vehicles leave tracks and explosions flatten grass.

The Low, Medium, High and Ultra graphics presets set **3D Grass** to Off, Low,
Medium and High, respectively. High and Ultra enable Interactive Vegetation.
You can lower grass quality or turn it off while keeping tracks and blast effects.

### Weather

**Options → Effects → Battlefield → Weather** adds rain, blowing sand or drifting snow according to the map, with gusts,
ambient sound and atmospheric haze/sky lighting. Maps with built-in rain or snow use Modern effects
with the map's timing and sounds. On Winding River, steady rain now splashes on land and leaves
rings on water. Turning Weather off or Original Graphics on restores the original map effects.

Rain added by terrain type comes in short spells with longer dry breaks and soft transitions.
The match seed determines whether the map starts clear or rainy, so replays keep the same opening.
Low blowing dust stays on dry ground.

Original Graphics retains the saved weather preference. Heat Haze has a separate
setting. See the [November 2026 Linux weather tests](../archive/research/weather/weather-enhancements-2026-11-15/README.md)
for the scenes tested and their limitations.

Warm Light's haze blends into a lighter tint over visible Modern water, following the
height of the visible surface. A gradual shoreline fade
also follows China mission 3's moving flood mesh. The native Linux blend preserves
fog of war and the rain transition, and works with AO and Atmosphere disabled.

### Battle marks

With Original Graphics off, open **Options → Effects → Battlefield → Battle Marks**.
Press **Accept** to apply the change to the current match and save
`GroundMarks = yes/no` in `Options.ini`.

Shell and missile impacts leave burns, destroyed buildings leave stains and cracks, large blasts add
a burnt ring, and tank treads keep their dark section for longer. These marks hold for about one
minute and fade over the next three. Turning the option off removes the current marks.
Turning it back on allows new marks. Map-authored scorches keep their existing behavior.
[Interactive Vegetation](../releases/v1.3.0-classic.md#tracks-fallen-trees-and-blast-marks)
also controls damage that can persist after a heavy strike.

The SDL GPU renderer draws battle marks in windowed and offscreen runs.
A headless run draws none. Original Graphics keeps the saved preference.

### Hazard clouds

**Options → Effects → Smoke & Particles → Hazard Clouds**, directly below **Smoke**, selects
**Original** or **Volumetric**. Original is the default. With **Original Graphics** off, you can switch styles
while playing if the device supports volumetric clouds. The game saves `CloudStyle = 0` or
`CloudStyle = 1` in `Options.ini`.
The [isolated preview](../volumetric-hazards/cloud-preview.md) shows green toxin, blue beta,
purple gamma and amber radiation clouds.
Their transparency defaults are 67%, 77%, 74% and 0%, respectively. These reduce
optical thickness while preserving each hazard's footprint and timing. Nuclear
heat distortion and embers remain independent.

The clouds read each live field's actual emission radius and remaining lifetime.
Toxin billows build outward. Nuclear haze fades into its full footprint with darker
smoke, rising embers and heat distortion. Terrain samples keep the smoke close to
hills, while elevated emitters stay at their deck height. Visible infantry stir
the smoke without pushing units or changing damage, weapons, AI or simulation state.
The appearance of blast, spray and attached model effects remains authored by their
particle definitions.

The [shared cloud renderer](../volumetric-hazards/hazard-clouds.md#what-volumetric-draws) handles overlapping fields.
Unknown effects and unavailable GPU resources fall back to the original effects.
The preview saves its own colors separately from the game.

### Aircraft wash and crash effects

**Options → Effects → Smoke & Particles → Air Wash/Crash** is one switch for aircraft
wash over ground and water and aircraft crash visuals. It starts enabled, including for profiles
created before the switch was added. It is available with **Original Graphics** enabled and with
either water style. Press **Accept** to apply the choice to the current match and save
`AircraftSurfaceEffects = yes/no` in `Options.ini`.

With Modern water, emitting rotor spray depresses the surface and sends waves toward nearby
shores. Low jet passes leave a moving wake with spreading wave fronts and foam along the flight
path. Aircraft impacts send out expanding rings. Ground wash includes helicopter dust and snow
and jet runway effects.

<details>
<summary>Rotor spray and jet altitude limits</summary>

Rotor spray drives both water pressure and fresh foam. Up to sixteen spraying helicopters push
water, while all spraying helicopters can build foam. Spray is full through
altitude 20, thinned between 20 and 60, and absent from 60 or when particle
admission suppresses it. Without spray, a helicopter claims no pressure slot
and adds neither pressure nor foam. Existing waves and foam settle naturally.
Jet surface effects use their own 140–220 altitude range.

</details>

### Water splashes

Turn off **Original Graphics** to change **Options → Water → Surface → Water Splashes**.
High leaves it off and Ultra turns it on. With **Air Wash/Crash** enabled, this adds aircraft impact spray
and foam on either water style, impact sprite rings on Original water, and spray from low jet
passes on Modern water. Shell and debris splashes work independently of **Air Wash/Crash**.
On Modern water, shells still send waves across the surface with **Water Splashes** off.

With **Water Splashes** off, helicopters can still kick up spray. Modern water still shows
rotor and jet wakes, their surface foam, and crash rings. Turning off **Air Wash/Crash**
suppresses aircraft wash and crash effects on both surfaces. Wreck models, normal flight
contrails and exhaust remain. Aircraft movement, damage and combat results stay the same. Each
player can choose their own visual setting.

## Modern water options

Turn off **Original Graphics** at the main menu and select **Modern** under
**Options → Water → Surface → Water Style**. **Water shading** under **Waves** changes
the resolution of just the water. Choose **Full**, **Half** or **Quarter**.
See [render scale and water shading](../releases/v1.3.0-classic.md#render-scale-and-water-shading)
for the preset values at 4K.

The Water page separates **Shore Turning** (waves turn toward shores) and
**Wave filtering** (smooths distant waves and sun glints). Both start enabled.
Each can be switched off independently. Accepting changes applies them to the current map.
**Wave detail** offers Low (64×64), Medium (128×128), and High (256×256).
Lower detail reduces wave simulation work without changing the water mesh.

<details>
<summary>How the game reads older water settings</summary>

`Options.ini` stores the switches as `WaterShoreWaveTurning = yes/no` and
`WaterWaveFiltering = yes/no`, and `WaterFftResolution` as `64`, `128`, or `256`.
Older wave-detail values `0` and `1` still load as 128 and 256. Older
`WaterQuality` values supply defaults for missing switches. Low (`0`) disables both,
Medium (`1`) enables shore turning only, and High (`2`) enables both. Explicit new
switches take precedence, and the next save replaces the old quality key.
Changing these controls keeps reflection and refraction choices independent.
Selecting a global graphics preset intentionally sets its water controls too.

Modern water always uses map-aware wave movement. Pressing **Accept** clears any
old `WaterMovementBehavior` preference.

</details>

### Water reflections

With Modern water selected, enable **Reflections** under **Options → Water → Water Optics**.
Press **Ctrl+Shift+W** during play to cycle through the modes. You can rebind this shortcut
under **Options → Hotkeys**.

Choose a **Reflection mode** and press **Accept** to apply it during the current
game and save it for later sessions.

| Mode | What you see |
| --- | --- |
| Legacy | A 512×512 planar reflection. |
| SSR | Reflections from the current screen. Hidden or off-screen objects can be missing. |
| Hybrid | A 1024×1024 planar reflection combined with screen-space reflections. |
| Path Tracing | Experimental water reflections with approximate materials and incomplete scene coverage. A stationary view can accumulate up to 64 samples. |

See the [reflection guide](../water/water-preview.md#reflections) for details and preview controls.

### Boundary-aware water

Modern FFT water uses terrain-fitted wave cages at exposed shores. The same incoming FFT
phases drive the mesh and its lighting. Fitted ellipsoids redirect motion along the bank.
This adapts [Jeschke et al. (2020), Making Procedural Water Waves Boundary-Aware](https://visualcomputing.ist.ac.at/publications/2020/MPWWBa/)
with equal tangential radii, bounded displacement, and a small material-based contact wash.
It does not simulate overturning breakers or the paper's spray particles.

Cages are enabled by default for supported projected water. Set `ZH_WATER_WAVE_CAGES=0`
to compare with the previous shoreline damping. `ZH_WATER_DEBUG=wave-cage` displays support
in red and the tangential/normal radii in green/blue. `ZH_WATER_DEBUG=cage-wash` displays
wash coverage, contact proximity, and the incoming crest gate. Rivers, enclosed pools,
and authored patch seams retain their existing wave treatment. Missing cage resources
fall back to ordinary terrain damping.

### Fire below water

Flame effects fade out as the local water rises over their emission point, disappearing
two world units below the surface. The check uses the emitter's world transform, so a
fire on a roof, bridge or vessel above flooded terrain remains visible. Water heights
include both polygon water and the moving flood grid used by Generals' China mission 3.
The visible flame billboards are also clipped against the water level beneath each
particle. Clipping preserves texture coordinates, fire age, glow and the original soft
fade width, and uses the same geometry in the main view and sorted reflections.

An observed dry-to-wet crossing produces a brief white steam puff at the waterline.
Nearby emitters share a cooldown, so a building's many flame bones do not stack clouds.
First observations, including loading an already flooded save, establish the water
contact state quietly. Steam is client-only, short-lived and excluded from saved effects.

The particle renderer samples water before the logic/render overlap and shares the fade
with the main view, reflections, Firelight, smoke illumination and heat haze. This applies
to additive or emissive `FireLook` systems with either Classic or Modern water under
enhanced graphics. Known combustion-smoke systems stop creating fresh puffs when their
source is submerged, before either CPU or GPU allocation. Existing particles, including
those restored from a save, disperse over their remaining lifetime. Dust, toxin clouds,
exhaust and unknown mod systems keep their existing behavior. Burning damage, fire
spreading, mission scripts and the save format are unchanged.

### Tree sway below water

Under enhanced graphics, batched tree vertices at or below the local water surface receive
no wind sway. Movement eases smoothly to full strength over the first three world units
above the surface, so exposed branches continue moving. Both Classic and Modern water use
the same water snapshot, including China mission 3's moving flood grid. The tree's reflection,
mapped sun shadow and projected silhouette share the same per-vertex weight. Projected
shadows also follow the vertical component of branch movement.

The renderer samples water at each tree and refreshes the affected vertices when the
water level changes. Dry foliage and Original Graphics keep their usual sway.
