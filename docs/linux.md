# Generals Modernized on Linux

This guide covers playing Generals Modernized and repeating its Linux validation checks.
See the [platform guide](../PORTING.md) for other builds and the [changelog](../CHANGELOG.md)
for release history.

## Linux rendering

Every rendered Linux run uses SDL3 GPU with **Vulkan**, for both Classic and Modern graphics.
Startup prints SDL's actual GPU driver (`SDL GPU driver: vulkan`), including `-offscreen` runs.
An optional ray-query or hardware RT request can fall back to ordinary Vulkan on unsupported
hardware; it cannot select another renderer. A failure to create Vulkan stops startup with an
explicit error. The GPU-driver environment hint cannot override this requirement.

`-headless` simulation starts no SDL video or GPU device and remains independent of Vulkan.
The existing W3D compatibility layer supplies the stock HUD and art under either graphics preset.
New and existing profiles use the original archive HUD under either preset. Retired `HudLayout`
values migrate to `2`; their incompatible layout selector is no longer offered.

## How to play

Open a terminal in the repository root. After building with `./build-linux.sh Release`, launch:

```sh
./build-linux/GeneralsModernized/bin/generals
```

If asked for game files, select the installed Zero Hour folder containing `INIZH.big`, with the
original Generals available in `ZH_Generals/` or in its own install folder. In the main menu,
choose **Solo Play → Skirmish**, select a map and your general, add an AI opponent, then click
**Start**. [README.md](../README.md#play) has the complete build-and-play steps.

For an existing development checkout with `build-linux/play-root` prepared, launch against that
file-link farm:

```sh
./build-linux/GeneralsModernized/bin/generals -root "$PWD/build-linux/play-root"
```

The `./build-linux/play.sh` helper, when present in a local checkout, wraps this command. It is
not tracked by Git, so a fresh clone uses the staged executable directly. The gameplay commands
above open a window for interactive play; the automated checks later in this guide use isolated
user data and run without a visible window.

## Options navigation

Options has nine tabs across the top: Display, Graphics, Effects, Water, Audio, Controls,
Interface, Network and Hotkeys. **More...** in the upper right opens additional settings on
Graphics, Controls and Interface. **Back** returns to that tab’s first page.
**Cancel** discards changes and **Accept** applies and saves them. Effects shows **Shadows**,
**Battlefield**, and **Smoke & Particles** on one page. Water shows **Surface**, **Waves**, and
**Reflections & Clarity**. The version line shows **Generals Modernized** and the release
number from [`CLASSIC_VERSION`](../CLASSIC_VERSION).

**Graphics → More... → HD Portraits** controls the bundled portraits independently of Original
Graphics and quality presets. It starts enabled for fresh and existing profiles. Press **Accept**
to save a change for the next launch; **Cancel** preserves the saved choice and **Defaults** enables
it. The Original Portraits AppImage and Windows executable use the installed games' portraits
regardless of this setting. The other packages include the HD pack. Pictures missing from
the pack keep their original game artwork. The original Generals and Zero Hour game data still
comes from your own installation.

## Simulation speed

The current integration runs the simulation at 30 ticks per wall-clock second. Game speed controls
how much game time each tick advances: **100%, 125%, 150% (default) or 200%**. The campaign and
Generals' Challenge use **Options → Interface → Game Speed in Missions**; a change applies to the
next mission. Skirmish has its own lobby control, and network games use 150%.
The former campaign Turbo Mode checkbox has been replaced by these speed choices. Rendering and
its frame-rate limit remain separate from the simulation clock.

## Terrain and ground foliage

Native SDL3/Vulkan now supplies the three newer upstream terrain features: height-derived sun
lighting per pixel, subdivided terrain geometry and **Ground Foliage**. Full-detail terrain and its
roads use the sampled heights for lighting; subdivision gives the ground a smoother surface.
Original Graphics and the lower-detail terrain paths keep their existing geometry and vertex light.

**Options → Effects → Battlefield → Ground Relief** uses sunlight to bring out stones,
cracks and ridges on full-detail terrain. Turn off **Options → Graphics → Original Graphics**
to enable the checkbox. Ground Relief works with either water style and either main menu.
The High preset leaves it off and Ultra turns it on. You can also set it by hand.

**Options → Effects → Battlefield → Ground Foliage** adds grass, shrubs, twigs, pebbles and rocks on eligible ground.
It starts off for new profiles and is selected only by Ultra among the presets; the existing High
preset remains unchanged. Foliage requires full-detail, subdivided terrain and is suppressed by
Original Graphics and headless runs. Its native shader includes wind sway, distance folding and
alpha-tested shadows. Feature availability queries the native providers.

The existing Linux enhancements remain: particles and lighting, model effects, HDR/AO/post effects,
atmosphere and weather, heat and blast distortion, range overlays, battle marks, shared volumetric
clouds, Classic-water foam and splashes, and Modern-water reflection modes. Underwater fire and tree
sway handling, asset preloading, briefing audio and cinematic smoothing are carried through the merge.
EA's four unit veterancy levels remain, and mod support stays removed; general talent ranks are separate.
Classic water keeps sparkles and wakes without reflecting scene objects. Modern water retains Clean
FFT and Legacy/SSR/Hybrid/Path Traced reflections. The overlay now includes the
incoming loose audio and W3D models alongside textures, with INI CRLF conversion preserved.

## Release preflight on GitHub

A push to `main`, a pull request or a manual run of **Linux build and release** builds and tests
the engine, assembles all six package formats, checks their manifests and runs the distribution
installation checks. No version tag is needed for this preflight. Public CI has no original game
data, so it reports asset-dependent skips and does not replace gameplay or replay validation.

Every run also stages `linux-release-metadata` for review. Branch builds derive the candidate tag
from the built engine's `VERSION` and use `docs/releases/vX.Y.Z.md` when present. For this candidate,
that is [v4.5.2.md](releases/v4.5.2.md). Development versions without their own notes use the generic
engine-package notes. Pushed version tags retain any suffix and must match the engine version.

Only a push of a `v` version tag can enter the publishing job, after the package checks succeed.
A successful branch run leaves `linux-x86_64-packages` and `linux-release-metadata` as reviewable
artifacts and does not create a tag or GitHub release.

## Linux 4.5.2 integration

The current source baseline is upstream `v4.5.2` at
`3248db55c8edbf7a3dc4b9ff9e497d9944f0f451`, merged with the accepted Linux
rotor/jet foam changes. [Integration decisions](releases/v4.5.2.md) include the
shared 20–60 airborne cadence, spray-driven rotor water effects, independent jet surface effects and the retained terrain option.

## Linux 4.5.1 validation

The local x86_64 Release build used upstream `dace023f8` and engine fingerprint `69C246AB`.
The main engine suite passed 1,025 tests, including the fork's aircraft-impact checks and
upstream's team-start tests. The release preflight selected the same 4.5.1 notes and launch
image from the built version and from an explicit `v4.5.1` tag.

- The checkout launcher recorded a two-player match on seed 7. The recording, its playback and
  a second match all reached frame 1,200 with checksum `6B82D994`.
- A solo Art of Defense match spawned its first wave at frame 1,200. In the rally-point scenario,
  the barracks trained seven Tank Hunters and five entered the five-seat bunker.
- The staged launcher was also used to capture low jet passes and helicopter rotor wash over
  Modern water on an RTX 4060.

<a id="current-upstream-integration-validation-2026-11-16"></a>

## Upstream integration validation (2026-11-16)

The local integration branch is `sync/post-4.0.0-upstream`, combining upstream
`761ee2ccce81f5249b8d1ab44cd789057dc7b265` with the Linux baseline
`dbaa972641c8b9eb048ac3b599491513cd468bd5`. The validation artifacts below were built **before the
merge commit**, from the resolved `dbaa972-dirty` working tree. Their source fingerprint is
`761A2673` over 5,629 files; the later workflow/documentation changes do not alter that fingerprint.
The raw executable SHA-256 is
`e309e89449d1ee3f0e08c8d71ee0c065444b59083698ac8401373b90fc9ad822`; the stripped build-tree package executable is
`ace2ec525a632cda364bb0a4a65ccb98769966b858ec35914bc886a6a2ee20f1`.

The reskin startup validator now records successful authored module removals by tag and compares
against immutable type/tag identities captured when the reskin actually inherited its modules.
A later parent-only addition creates no inherited obligation; accidental loss of an inherited type
still fails. Overrides preserve the provenance, and a new inheritance baseline resets it. This fixes
the Debug-start diagnostic without changing gameplay INIs or module payloads.

| Check | Result |
|:--|:--|
| Release build; full game-engine test and two fingerprint checks | Passed; 3/3 checks in 49.59 s |
| Reskin regression tests; existing replacement regression | Passed: 3 tests / 41 checks and 1 test / 10 checks |
| Actual startup module oracle | Passed in 87.05 s: 58 AI replacements / 0 lost locomotors; 324 reskins / 0 missing inherited behaviors |
| Reconciled registered-test ledger | 201 cases: 191 passed, 2 failed, 8 skipped |
| GPU/mixed subset | 24/25 passed; the known two-pixel fixed-function reference mismatch remains failed |
| Seven native renderer scenes | Passed; terrain/grass/sun controls, Classic water and Modern SSR/Hybrid/PT all retained `8B87FBA8@360` |
| Classic/Red Alert interface captures | Both passed with real P/Q input and implicit packaged-overlay discovery; `9880A8AE@360` |
| Fresh match recording, replay, repeat, save and reload | Passed with clean exits and `88768E56@2400` |
| Positive package resolution and integrity | Passed: 26,726 resolved paths, INI/EXE CRC agreement and 370 install files unchanged |
| Staged overlay | 335 audio files, 305 W3D models and 314 textures match source; INIs retain CRLF |
| Actual-data audio and texture fixtures | Passed after private-fixture corrections; all 7,342 textures loaded with zero errors |

The other failed registered case is `packaging_resolution_check`: its armed negative control cannot
run without the optional genuine `ReforgedTextures.big`, which is absent here. Its separate positive
package checks passed; the failed negative-control check is not reported as green. The eight skipped
registered cases are `replay_check`, `net_check`, `data_gone_check`, `linux_portable_check`,
`ffprogram_values_check`, `arch_differential`, `d3dx_oracle` and `d3dx_assemble_oracle`; reasons are
recorded in the handoff. Separate fresh replay/save runs do not turn those registered skips into passes.

Runtime qualification used native Vulkan on the RTX 4060 with driver 595.112.07. These bounded scenes
and same-machine, same-build determinism checks do not establish cross-platform or cross-version
network agreement. Debug application runtime, real remote multiplayer, exhaustive GUI/campaign
completion and long-duration stability remain unrun. Upstream's new formats reject older saves
and replays; existing player files were not modified. The dated 60 Hz history and older benchmarks
below retain their original build identities and are not new measurements of this candidate.

The local CI preflight fixed the workflow's syntax gate to check all five intended shell helpers
individually. All five pass; a malformed second-script control now fails with exit 2 instead of
being ignored. The mocked no-art vendor test passed its three checks, and all 14 release-helper
fixture tests passed. This is preflight coverage only: the full Sniper build, Ubuntu 22.04
Lavapipe/Xvfb run, package/Flatpak builds and distro-install checks have **not run locally**;
The remaining CI checks are planned for GitHub; local CI-tool installation was not approved and is not being pursued. Preflight evidence is under
`build-linux/ci-local/evidence/`.

Final local evidence is under `build-linux/upstream-parity-evidence/acceptance/`, including
`verification-handoff.txt`, `verification-handoff.json`, `final-test-dispositions.json`,
`package-asset-identities.json`, `final-cpu-focus.log`, `runtime-cases.log`, `sidebar-comparison.json`
and `package-roundtrip.log`. Earlier diagnosis and focused oracle evidence remains under the sibling
`final-validation/` directory. The reconciled ledger retains prior failed attempts and unaffected
fixture evidence alongside the final affected-check reruns. The GPU group preceded the final
diagnostic-only provenance fix; renderer/shader sources and the native GPU fixture hash were unchanged.
The final native application scenes were repeated separately.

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
all its configured mission maps are installed; Zero Hour campaigns, skirmish and Options remain
available independently. The `UseOriginalMainMenu = yes/no` preference does not change graphics,
HD Portraits or rules. Existing graphics preference keys and numeric option values keep their prior
meaning; player-facing settings call the two looks **Original** and **Modern**.

## Water reflections

New profiles use Original Graphics and Original water. To play with modern rendering, turn off
**Options → Graphics → Original Graphics** and restart. Select **Modern** under **Water → Surface → Water Style** for
modern water and reflections. The original armies, rules, faction command bars and cursors work
with either preset. Each multiplayer participant can choose their own graphics.

Modern water always uses map-aware wave movement. The former **Water Movement Behavior**
switch has been removed; old `WaterMovementBehavior` preferences are ignored and removed
when you next Accept the options menu.

**Options → Water → Reflections & Clarity → Reflection mode** selects **Legacy**, **SSR**,
**Hybrid** or **Path Tracing**. **Accept** applies the choice during
the current game and saves it for later sessions.

Hybrid is the default and combines the improved 1024×1024 planar capture with
screen-space reflections. Legacy preserves the original 512×512 planar rendering.
SSR uses only the current screen, so hidden or off-screen objects can be missing.
Path tracing is a water-only experiment with approximate materials and incomplete
scene coverage. A stationary view can accumulate up to 64 samples.
See the [reflection guide](water-preview.md#reflections) for details and preview controls.

## Aircraft wash and crash effects

**Options → Effects → Smoke & Particles → Air Wash/Crash** is one switch for aircraft
wash over ground and water and aircraft crash visuals. It starts enabled, including for profiles
created before the switch was added. It is available with **Original Graphics** enabled and with
either water style. Press **Accept** to apply the choice to the current match and save
`AircraftSurfaceEffects = yes/no` in Options.ini. Graphics quality presets leave this choice alone.

With Modern water, emitting rotor spray depresses the surface and sends waves toward nearby
shores. Low jet passes leave a moving wake with spreading wave fronts and foam along the flight
path. Aircraft impacts send out expanding rings. Ground wash includes helicopter dust and snow
and jet runway effects. A viable wet rotor spray event drives both water pressure
and fresh foam at the emitted patch. Up to sixteen spraying helicopters push
water, while all spraying helicopters can build foam. Spray is full through
altitude 20, thinned between 20 and 60, and absent from 60 or when particle
admission suppresses it. Without spray, a helicopter claims no pressure slot
and adds neither pressure nor foam. Existing waves and foam settle naturally.
Qualifying jet surface effects keep their independent 140–220 envelope.

**Options → Water → Surface → Water Splashes** is editable with **Original Graphics** off. High leaves
it off and Ultra turns it on. With **Air Wash/Crash** enabled, this adds aircraft impact spray
and foam on either water style, impact sprite rings on Original water, and spray from low jet
passes on Modern water. Original water also shows shell and debris splashes even with
**Air Wash/Crash** off.

With **Water Splashes** off, helicopters can still kick up spray. Modern water still shows
rotor and jet wakes, their surface foam, and crash rings. Turning off **Air Wash/Crash**
suppresses aircraft wash and crash effects on both surfaces. Wreck models, normal flight
contrails and exhaust remain. Aircraft movement, damage and combat results stay the same. Each
player can choose their own visual setting.

## Hardware ray tracing and lighting

On Linux with SDL Vulkan, **Options → Graphics → More... → Detail → Hardware RT**
starts off. Checking it tests the current graphics device. **Accept** saves a
successful choice. A failed test clears the checkbox and shows a message. The
game checks saved enables again when it starts.

- **Sun shadows** use hardware ray queries for eligible static buildings when
  mapped shadows are active. Other casters use the shadow map. With hardware ray
  tracing off or unavailable, the full pass uses mapped shadows. The renderer reuses static building
  geometry as the camera moves. To diagnose a hitch, set `ZH_HARDWARE_SUN_DIAGNOSTICS=1`
  before launch to log scene builds, depth-cache reuse and shadow timings to stderr.
  Capturing this verbose output can affect frame times.
- **Modern water** uses hardware queries to speed up the screen-space search
  in SSR and Hybrid. Hybrid also draws its planar reflection. **Path Tracing**
  uses hardware ray queries when available and otherwise traces with software
  shaders. See the [water reflection guide](water-preview.md#reflections).

**Options → Graphics → More... → Lighting → Sun Shafts** offers **Off**, **Low** and **High**
with Original Graphics off. The SDL renderer also softens fog-of-war edges
automatically with Original Graphics off on supported devices. Both effects are
independent of the hardware ray tracing checkbox. Fog smoothing affects only the
picture. The game still uses the same visibility rules.

## Weather

**Options → Effects → Weather** adds rain, blowing sand or drifting snow according to the map, with gusts,
ambient sound and atmospheric haze/sky lighting. Maps with built-in rain or snow use Modern effects
with the map's timing and sounds. On Winding River, steady rain now splashes on land and leaves
rings on water. Turning Weather off or Original Graphics on restores the original map effects.

Rain added by terrain type comes in short spells with longer dry breaks and soft transitions.
The match seed determines whether the map starts clear or rainy, so replays keep the same opening.
Low blowing dust stays on dry ground.

The option starts off for new profiles. Original Graphics suppresses it while retaining the saved preference.
Only client presentation changes; other players may choose their own setting. The separate Heat Haze option
is unchanged. See the [weather qualification guide](reference/weather-enhancements-2026-11-15/README.md) for
the implementation boundaries and current validation status.

Warm Light's haze blends into a lighter tint over visible Modern water, using the
drawn surface height rather than the submerged terrain. A gradual shoreline fade
also follows China mission 3's moving flood mesh. The native Linux blend preserves
fog of war and the rain transition, and works with AO and Atmosphere disabled.

## Battle marks

The native Linux renderer supports **Options → Effects → Battle Marks** when Original Graphics is off.
The option starts off for new profiles. Accepting a change applies it to the current match and saves it
as `GroundMarks = yes/no` in Options.ini.

Shell and missile impacts leave burns, destroyed buildings leave stains and cracks, large blasts add
a burnt ring, and tank treads keep their dark section for longer. Ground marks hold for about one
minute and fade over the next three. Turning the option off removes the current ground marks;
turning it back on allows new marks. Map-authored scorches keep their existing behavior.

Battle marks use the shared terrain/scorch renderer. Linux requires an active SDL GPU device,
including offscreen rendering; a headless run draws none. Windows retains its Direct3D 11 requirement.
Original Graphics suppresses the feature while retaining the saved preference.

Validation on 2026-11-14 used the native Vulkan executable and isolated game data. The option-off and
Classic pictures matched the previous executable pixel for pixel. Paired scenes with marks on/off
kept the same gameplay CRC, including a real tank attack and destroyed building. Captures verified
the initial marks, reduced opacity during fading, and identical on/off pictures after expiry.
Live console changes persisted and enabled new marks without restarting the match. A checkbox
change saved through the real Options menu's Accept also passed in a private Xvfb window.
Local commands, input fixtures, logs, executable hashes and screenshots are retained in
`build-linux/battle-marks-evidence/`.

## Fire below water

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
exhaust and unknown mod systems keep their existing behavior. This is a visual change:
burning damage, fire spreading, mission scripts and the save format are unchanged.

## Tree sway below water

Under enhanced graphics, batched tree vertices at or below the local water surface receive
no wind sway. Movement eases smoothly to full strength over the first three world units
above the surface, so exposed branches continue moving. Both Classic and Modern water use
the same water snapshot, including China mission 3's moving flood grid. The tree's reflection,
mapped sun shadow and projected silhouette share the same per-vertex weight. Projected
shadows also follow the vertical component of branch movement.

Water is sampled at the tree's position before logic/render overlap, and changes refresh
the affected vertex data. Dry foliage keeps its original sway payload. Original Graphics
and legacy Windows D3D9 retain their existing behavior; the cache is client-only and the
save format is unchanged.

The Linux Release build and three focused CTests passed on 2026-11-15. Native Vulkan
readbacks checked submerged, partly exposed and dry geometry at opposite wind phases,
including alpha gaps and matching mapped/projected shadows. A private China 3 save load
confirmed the actual vertex weights and rendered with both water styles. Local captures,
commands and vertex samples are under `build-linux/tree-water-evidence/`. Windows and
Metal runtime qualification and performance measurements remain unrun.

## Native enhancement validation (2026-11-15)

The SDL3/Vulkan renderer now has native providers for the enhanced lighting, particles,
model appearances, post-processing, environment effects and Classic-water foam. Options use
individual renderer capabilities; Linux does not pretend to be the Direct3D 11 backend.
Original Graphics keeps its existing exclusions and saved preferences. Feature availability is
independent of whether its checkbox is currently selected.

The current validation candidate is `c7503c364f05364026d1b485ae21d9ff6aaa68bd71dd7fa95d799486cf381cfd`
(SHA-256), with source fingerprint `BCBDFF8F`. The final runs used a Release build on the
RTX 4060 (driver 595.112.07), Core i7-12700 and native Vulkan. The broad build passed. The CPU pass had **141 passes, two skips and no
failures**; the skips needed game data and a MinGW compiler, respectively. The narrow final
foam correction then passed five CPU/fingerprint checks. All **24 final GPU/mixed checks
passed**, with no Vulkan validation errors, covering shader bindings, delayed draws, scene
captures, reset/recreation, resource ownership, model effects, particles, water and sorting.
These results supplement the older platform results below; they do not replace their limits.

An additional default capture/replay reference check reproduced the documented two-pixel
NVIDIA mismatch in draw 1, worst pixel `(33, 20)`. Actual GPU replay still matches its captured
picture, and all seven generated capture/program/texture files match retained baseline bytes.
HEAD and current generators emit byte-identical vertex/pixel HLSL and SPIR-V for that exact
ordinary draw. The Windows follow-up identified the BC1 palette difference described
[below](#remaining-nvidia-comparison-failure).

The lighting checks cover headlights, blast/Firelight, hemisphere ambient and emissive draws,
including legacy fallback and reflection/shadow isolation. Native post-processing has separate
scene captures for ambient occlusion, particles and refraction; water keeps its own snapshots.
Internal HDR is selected only for the appropriate post chain. Turning that chain off keeps
independent environment effects on an ungraded, eight-bit scene with additive gain one.
Ordinary smoke/fire copy-through comparisons, real cloak and initial-load Team Glow checks,
and the existing water/cloud/HUD comparisons are retained in the local evidence. Team Glow
continues to follow initial asset loading, so change it before the next map.

Actual native particle stress runs reached 107,999 and 1,012,898 live GPU particles, with matching
on/off simulation checksums. Those were earlier immutable candidates, with their exact workload
and resource limits recorded separately; they are not an equal-load speed comparison. Corrected
native reach-overlay scenes visibly match the baked overlay's footprint, including the existing
layering below later bridges/models and shroud. The overlay hook captures ground and roads,
not a later bridge deck.

Classic-water foam passed **12 real-game runs in six on/off pairs** on the current candidate:
pond, river, their HDR variants, Original Graphics and Modern water. The foam appears at the
shallow banks; deep water and the lower HUD remain unchanged. Classic and Modern on/off
pictures are pixel-identical, and every pair retained gameplay CRC `A00B3F2F` at frame 300.
A separate 2,108-check GPU fixture covers whole plain-water/feather fallback and admission of
registered main views while rejecting special off-screen targets. Modern water's existing
reflection paths remain separate. Three short actual Modern-water HDR checks also passed:
SSR selected its screen-space path without an unused mirror, Hybrid refreshed its planar
mirror, and Path traced reached a ready scene. All kept the same gameplay CRC and rendered
cleanly; this is a smoke check, not a repeat of every reflection-quality case.

The remaining model, environment, combat and supported-options UI checks have closed. The
staged package passed a real HDR/foam match without an overlay override: its frame-240 picture
was pixel-identical to the explicit-overlay candidate, and its frame-300 gameplay CRC was
`A00B3F2F`. The build-tree package contains the exact tested executable and matching overlay;
no stripping or rebuilding changed its identity. Previous package files remain in the local
validation evidence for recovery.

Twelve timed runs measured native end-to-end offscreen present intervals at 1920×1080/MSAA0,
with three alternating pairs and 1,800 samples per variant. These are not hardware GPU times
or displayed/vsynced FPS:

| Measured scene | Mean interval |
|:--|--:|
| Selected enhancement option bundle off | 2.469 ms |
| Same scene, option bundle on | 3.217 ms |
| Fixed 5,000 particles on CPU | 1.586 ms |
| Same total, 2 CPU + 4,998 native particles | 1.292 ms |

The particle comparison measured an 18.5% lower mean interval. It deliberately uses different
CPU ceilings to exercise the existing overflow policy; it is neither an identical-cap nor a
pure-GPU comparison. The bundle measures the selected options' cost in one authored scene,
not the cost of the whole port. All repeats and a 297.976 ms OFF-run outlier were retained.
The [benchmark report and reproduction bundle](reference/linux-renderer-parity-2026-11-15/benchmarks/README.md)
contain median/p95 values, raw samples, settings, qualification and limitations. No 100k/million
particle speedup or break-even claim follows from these measurements.

Root's independent final audit accepted engineering and delivery completion, including the
feature bindings, source/package identity, runtime evidence, benchmarks and disclosed reference
residual. Normal shutdown is separately authorized and pending root's terminal action; this
document does not claim that shutdown has already happened. Windows and Metal runtime checks were not
run; shader translation checks include MSL. Native scene attachments remain single-sampled,
as before this work; the post route does not silently replace a multisampled native scene.

Local hashes, source snapshots, commands, logs and screenshots are under
`build-linux/feature-parity-evidence/`; the final check inventory is in `final-validation/`,
and the water scenes are in `classic-water-foam/actual-scenes-acceptance.json`.
All game runs use private profiles and copied/file-linked data. The installed game is unchanged.

## Hazard clouds

**Options → Effects → Smoke & Particles → Toxin & Radiation Clouds**, directly below **Smoke**, selects
**Original** or **Volumetric**. Original is the default. To enable Volumetric clouds, turn off
**Original Graphics** and restart first; the individual cloud-style selector then applies live and
persists as `CloudStyle = 0` or `CloudStyle = 1` in the player's Options.ini.
The Linux package uses the same renderer as the [isolated preview](cloud-preview.md),
including the approved green toxin, blue beta, purple gamma and amber nuclear colors.
Their transparency defaults are 67%, 77%, 74% and 0%, respectively. These reduce
optical thickness while preserving each hazard's footprint and timing; nuclear
heat distortion and embers remain independent.

The clouds read each live field's actual emission radius and remaining lifetime.
Toxin billows build outward; nuclear haze fades into its full footprint with darker
smoke, rising embers and heat distortion. Terrain samples keep the smoke close to
hills, while elevated emitters stay at their deck height. Visible infantry stir
the smoke without pushing units or changing damage, weapons, AI or simulation state.
The appearance of blast, spray and attached model effects remains authored by their
particle definitions.

The client admits at most eight visible cloud layers within a 192 MiB cache budget.
Fields outside that budget, unknown mod effects, or unavailable GPU resources retain
their Classic hazard appearance. Smoke caches and wakes reset on map/device changes.
The demo's color editor remains available for further tuning; its saved color file
is independent of the normal game's approved defaults.

Validation on 2026-10-18 used the real Linux executable with isolated profiles and
real hazard objects. All four palettes, nuclear owner continuity, overlapping
fields, hillside contact, Modern water, the eight-field budget and short-lived
fallout passed. Live Classic/Volumetric switching persisted, active fields restored
from a save, and the paired appearances produced the same gameplay-state CRC.
The Graphics menu was checked visually at 1280×800. GPU validation reported no
cloud shader or resource errors. These checks establish behavior and compatibility;
they are not a crowded-battle FPS benchmark.
The final approved transparency preset also passed 30 real-game checks covering
all four palettes, Modern water and equal Classic/Volumetric gameplay CRCs. Those
results are in `build-linux/cloud-preview/approved-transparency-game-check/`.

Repeat the checks with
[`hazard-cloud-check.py`](../GeneralsMD/Code/Tools/hazard-cloud-check.py); its
[runtime check guide](../GeneralsMD/Code/Tools/cloud_preview/runtime-check.md)
documents the fixtures. Its `--root` argument needs a prepared file-link root;
[Checks with game data](#checks-with-game-data) explains how to retain one with
`replay-check.sh --keep`. Substitute that path for the guide's local example.
Local results are indexed by
`build-linux/cloud-preview/production-validation-combined.json`, with exact
executable hashes, logs and screenshots in the referenced per-case manifests.
The published stripped executable and matching overlay also passed the four-palette
fixture. Both the installed Linux launcher target and the development package were
updated; their build IDs match the final build. The publisher retains the previous
installed executable and managed overlay in a `.thin-publish-backup.*` directory
inside the package and prints that recovery path after publishing.

## Modern water options

The Water page separates **Shore Turning** (waves turn toward shores) and
**Wave filtering** (smooths distant waves and sun glints). Both start enabled.
Each can be switched off independently; accepting changes applies them to the current map.
**Wave detail** offers Low (64×64), Medium (128×128), and High (256×256), with High
as the default. Lower detail reduces wave simulation work without changing the water mesh.

`Options.ini` stores the switches as `WaterShoreWaveTurning = yes/no` and
`WaterWaveFiltering = yes/no`, and `WaterFftResolution` as `64`, `128`, or `256`.
Older wave-detail values `0` and `1` still load as 128 and 256. Older
`WaterQuality` values migrate each missing switch: Low (`0`) disables both,
Medium (`1`) enables shore turning only, and High (`2`) enables both. Explicit new
switches take precedence, and the next save replaces the old quality key.
Changing these controls keeps reflection and refraction choices independent;
selecting a global graphics preset intentionally sets its water controls too.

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

## Boundary-aware water

Modern FFT water uses terrain-fitted wave cages at exposed shores. The same incoming FFT
phases drive the mesh and its lighting; fitted ellipsoids redirect motion along the bank.
This adapts [Jeschke et al. (2020), Making Procedural Water Waves Boundary-Aware](https://visualcomputing.ist.ac.at/publications/2020/MPWWBa/)
with equal tangential radii, bounded displacement, and a small material-based contact wash.
It does not simulate overturning breakers or the paper's spray particles.

Cages are enabled by default for supported projected water. Set `ZH_WATER_WAVE_CAGES=0`
to compare with the previous shoreline damping. `ZH_WATER_DEBUG=wave-cage` displays support
in red and the tangential/normal radii in green/blue; `ZH_WATER_DEBUG=cage-wash` displays
wash coverage, contact proximity, and the incoming crest gate. Rivers, enclosed pools,
and authored patch seams retain their existing wave treatment. Missing cage resources
fall back to ordinary terrain damping.

## Upstream synchronization: post-4.0.0 (2026-11-17)

The `sync/post-4.0.0-upstream` branch combines Linux `main` through `458075944`
(Linux 4.0.1) with upstream through `419d88bee`, preserving the existing integration
history. See [the post-4.0.0 integration record](upstream-sync-post-4.0.0.md) for
reconciliation decisions and validation limits.

## Upstream synchronization: v3.3.0 (2026-10-24)

Merged upstream tag `v3.3.0` (`f036c761`) into the Linux fork, preserving its four
water reflection modes, Hybrid default, Modern water, Volumetric clouds, mapped
sun shadows, preview tools and Linux packaging. The merge retains upstream's
renderer capability checks, shared hazard-cloud core, shader work and gameplay fixes.

See [the v3.3.0 integration record](upstream-sync-3.3.0.md) for reconciliation decisions,
checks and remaining validation limits. The older records below describe earlier builds.

## Upstream synchronization (2026-10-15)

Merged upstream `e81b9f6a` (v3.0.1, 86 incoming commits) while preserving the Linux
build fixes and Modern/Classic water. The unified options menu retains the water selector.
Water capture timing now uses the 60 Hz logic rate; restoring the old division by 30
makes the new timing regression test fail. The source fingerprint includes the water files.

Upstream v3 rejects saves and replays from earlier versions. Validation used fresh matches;
existing player saves were left intact. The pre-sync main is retained locally at
`codex/before-upstream-sync-20261015` (`90cb6ad1`).

Validated on Ubuntu 26.04.1, GCC/G++ 16.0.1 (20260322), RTX 4060, NVIDIA 595.99.02,
and SDL3 Vulkan. Final code revision: `028f38b1`.

| Check | Result |
|:--|:--|
| Full Release build, existing dependencies | Passed |
| CTest, NVIDIA selected, game-data cache unset | 95 registered: 73 passed, 21 skipped, 1 failed |
| `ffref_capture_selfcheck` | Existing two-pixel mismatch in draw 1, worst pixel `(33, 20)`; tolerance unchanged |
| Archive filesystem check with isolated user data and game assets | Passed: 25,293 files compared byte for byte, 2 tests / 10 checks |
| Two-player AI matches, seeds 0 and 1, 24,000 frames each | Each match, its replay, and a second run agreed; install integrity check passed |
| Fresh Tournament Island, Modern and Classic water | Both rendered successfully; inspected 1920x1080 stills and 60-frame clips |

The replay and visual checks were captured before the final fingerprint/tooltip-text updates;
the full CTest run used the final code. CTest skips include asset-dependent, audio and external
oracle checks; the archive and replay checks above were run separately with assets. Windows,
macOS, and cross-machine network compatibility were not tested. Both water styles report the
same single rejected render-target feedback draw already present in the pre-sync capture.

Logs and capture manifests are retained locally under `build-linux/upstream-sync-20261015/`.
The final executable SHA-256 is
`ea6325ed15a4729f47ff4606ca4573b064543295df5f8e0fd38e834f3fb24888`.

## VS Code launch setup

The repository includes `.vscode/launch.json`, `.vscode/tasks.json` and an extension recommendation
for [Microsoft C/C++](https://code.visualstudio.com/docs/cpp/launch-json-reference). GDB is the
configured Linux debugger. The recommendation does not install the extension or debugger.
The normal launch profiles use VS Code's [built-in terminal launcher](https://github.com/microsoft/vscode-js-debug/blob/main/OPTIONS.md#node-terminal-launch)
to run the native executable directly. They need neither the C/C++ extension nor GDB; the
JavaScript debugger bundled with VS Code supplies the terminal launcher.

1. Open the repository root folder in VS Code.
2. Prepare `build-linux/play-root` as described below or set `-root` to your game data folder.
3. In **Run and Debug**, select **Generals Modernized: Play (no debugger)** and press **F5** or click the
   green play button. Select **Generals Modernized: AI skirmish (no debugger)** to watch an AI match instead.
4. For debugging, have the C/C++ extension and GDB available, then select **Generals Modernized: Play (Linux)**
   in **Run and Debug** and press **F5**. **Generals Modernized: AI skirmish (Linux)** runs the AI match under GDB.

The two normal launches are also available under **Terminal → Run Task** with the **Linux:** prefix.
**Run and Debug** also lists the Linux Release builds and both thin-publish profiles by their CLion names.
VS Code, CLion and Zed publish to `~/Games/GeneralsModernized/bin/generals`. Copies in other
folders stay in place. To update an existing copy elsewhere, pass its executable path to
`bash GeneralsMD/Code/Tools/publish-linux-executable.sh --build`.

The Play and AI skirmish profiles and tasks run `CC=gcc-16 CXX=g++-16 ./build-linux.sh Release`
before launching. The AI entries use seed 0, the `brutal` AI command-line setting, an observer
camera and a 12,000-frame limit.
The Play entries pass `-root`, `-nosizzle`, `-noshellmap` and `-multiInstance`: they skip the sizzle
video and background map while keeping menu animations. The AI entries retain `-quickstart`, which
also disables window animations. Both use the staged executable and overlay, and keep settings,
saves and replays under `build-linux/vscode-user`.
Edit the `-root` argument in both `launch.json` and `tasks.json` if your prepared farm is elsewhere.
The normal profiles keep their arguments in `command`; the debugger profiles and process tasks
use `args`.
Release contains debug symbols on this build, with optimized code; for a Debug build, change the
build task's `Release` argument to `Debug`.

For a fresh clone, build first, then follow [Checks with game data](#checks-with-game-data) and
run the replay harness with `--keep`. When `build-linux/play-root` does not exist yet, copy its
kept file-link root into that location, replacing the example temporary path below:

```sh
cp -a /tmp/replay-check.REPLACE/root build-linux/play-root
```

This copies the directories and symbolic links, leaving the installed game archives where they
are. A fresh clone does not contain those archives or the prepared root.

## Verified environment


Validation date: **2026-10-07**. Native Linux x86_64 build; no Wine or Proton.

| Component | Tested version |
|:--|:--|
| Distribution | Ubuntu 26.04.1 LTS (Resolute Raccoon) |
| C and C++ compiler | GCC/G++ 16.0.1 20260322, experimental snapshot |
| Ubuntu compiler package | `16-20260322-1ubuntu1` |
| CMake | 4.2.3 |
| Ninja | 1.13.2 |
| Graphics card | NVIDIA GeForce RTX 4060 |
| NVIDIA driver | 595.91.07 |
| Renderer | SDL3 GPU using Vulkan |
| Secondary GPU comparison | Intel UHD 770, Mesa 26.0.8 |
| Build configuration | Release |
| Game data | Existing Steam install, including custom `.big` archives, with `ZH_Generals/` inside Zero Hour |

This records one machine's results. See [README.md](../README.md#build) for prerequisites and the
build command. Other drivers, distributions, GPUs and release packages need separate checks.

## Build fixes

- CMake now records the static-library dependencies needed by the allocator, platform CD factory
  and renderer hooks. The renderer link probe includes all platform objects.
- The bridge shadow depth-bias value uses the portable `uint32` type instead of the Windows-only
  `DWORD` name. It passes the same 32-bit float representation to the render-state API.
- Hotkey code and its tests use `u'A'`-style character literals, matching the engine's `char16_t` text type.
  `widechar_check` requires `unifdef`; shader validation uses `spirv-val` from `spirv-tools`.

## Validation results

The source checks below were repeated after incorporating the fork's existing `main` at
`45f18bd4` and applying the Linux fixes through `3aa1ee20`.

| Check | Result |
|:--|:--|
| `CC=gcc-16 CXX=g++-16 ./build-linux.sh Release` | Passed; executable and overlay staged |
| CTest, NVIDIA selected, `ZH_GAME_DATA` unset | 97 registered: 74 passed, 22 skipped, 1 failed |
| `test_fontchars`, `test_gameengine`, `widechar_check`, `test_shader_sdl` | Passed |
| `ffref_capture_selfcheck`, NVIDIA | Failed; two pixels outside tolerance in one draw |
| `ffref_capture_selfcheck`, Intel | Passed; intentional error control detected |

The 22 skipped checks need game data, packaging infrastructure or a platform-specific oracle.
The separate gameplay checks below supplied the installed assets; they do not turn those skipped
CTest checks into passes.

| Check with installed assets | Result |
|:--|:--|
| Seed 0, two AI players, 12,000 frames; recording, replay and second run | Passed; all three ended at CRC `0xE9015ED3` |
| AI activity in that match | 53 structures built after frame 0; both armies built units and fought |
| RTX 4060 skirmish rendering | Screenshot at frame 900 inspected; exited successfully at frame 1,000 |
| RTX 4060 main menu | Menu and button text inspected after the opening animation |
| Original install integrity | Passed; 393 entries unchanged by sizes, times and content hashes |

The replay CRC is an observation for this source and installed data, including its custom archives.
It is not a universal expected checksum for other installs or versions.

Test settings, saves and replays used separate user-data directories.

### Remaining NVIDIA comparison failure

`ffref_capture_selfcheck` compares captured draws with the independent, double-precision
fixed-function reference renderer. On the RTX 4060 with driver 595.91.07, `draw_00001.cap` has
**2 pixels outside tolerance out of 1,675 written pixels**. At the reported worst pixel `(33, 20)`,
the GPU gives RGBA `(2, 50, 65, 255)` and the nominal reference gives `(3, 53, 65, 255)`.

The mismatch repeats on NVIDIA. The same self-check passes on the Intel UHD 770 with Mesa 26.0.8;
its deliberate error control also fails as expected. A subsequent Windows RTX 4060 run traced the
same two pixels to native BC1 palette interpolation. With the measured NVIDIA palette in the
reference, all 4,096 pixels matched in that draw on Windows. The original Linux test results above
predate the reference correction.

The NVIDIA test run reports this failure alongside successful menu and skirmish rendering. These
checks cover the scenes and draws exercised, rather than every graphics feature.

## Asset preloading

Mission loading retains scripted sound effects, dialogue and music, the map drawables’ ambient
and movement sounds, unit voices, and sounds named in loaded effect definitions in a bounded
256 MiB cache. Mission audio and voices of units already on the map get the budget first, then
voices from every loaded object template and voice-tagged audio events, then the wider effect
library. This covers units built or reinforced later, all factions, inherited/reskinned voices,
and `Voice...` entries in `UnitSpecificSounds`, including special and upgraded commands. Creation
and fear responses are collected from their template slots even when they lack the voice flag.
Each encoded file is limited to 16 MiB; missing files and files beyond
those limits keep the normal loading path. Both action branches, grouped scripts and audio-wait
conditions are scanned without executing scripts or selecting random sound variants. Effect
definitions and object templates are inspected without playing effects, using their current map overrides. Localization
and map audio overrides are resolved before caching. Streams receive independent RAM files, and
the cache is released between missions. Sound-effect decompression still uses the existing sample
cache; this change removes disk reads for cached sounds rather than pre-decoding every effect.

Options > Interface > Preload Assets controls this cache and is enabled by default, including
for existing Options.ini files without the new key. Changes apply to the next map. The setting
also starts Vulkan shader and pipeline compilation after the map and its overrides are read.
Workers prepare water, terrain, models, foliage, shadows and MSAA variants while the world loads.
The renderer checks the final water geometry after restoring saved elevations and waits for all
queued pipelines. In single-player games it also renders the loaded view behind the loading
screen without advancing the simulation. Classic renders it once. Modern can retry up to
five times in a 350 ms window if a pass takes longer than one simulation tick. On Linux,
Modern also uses idle time during the campaign fade to keep the GPU from downclocking.
`RENDER VIEW PRELOAD` reports pass counts and elapsed time.
A cold driver cache can extend loading. Materials first encountered during play can still
compile on demand. `RENDER PRELOAD BEGIN` and `RENDER PRELOAD` report pending jobs, unavailable
combinations and time spent waiting.
`ZH_RENDER_PRELOAD=0` disables only graphics warmup.
For a timing comparison, `ZH_AUDIO_PRELOAD=0` forces it off regardless of the saved setting.
`ZH_AUDIO_TIMING=1` reports stream opens and slow audio reads or sample
loads to stderr, including filenames, to identify sounds not covered by the cache. `AUDIO PRELOAD` in the debug log reports the file count, resident size,
skipped files and loading time. Background timing runs must still use isolated user data and a
file-link install root; `ZH_ALLOW_AUDIO=1 ZH_AUDIO_BACKEND=null` exercises audio processing silently.

## Checks with game data

Commands below run from the repository root. Keep proprietary game files outside Git. Create a
data directory containing a `zerohour` link to your install; these links supply assets to the test
harnesses and are not used directly as the engine's runtime root:

```sh
mkdir -p build-linux/game-data
ln -s '/path/to/Command & Conquer Generals - Zero Hour' build-linux/game-data/zerohour
```

For a Steam install, `zerohour/ZH_Generals/` provides the base game. If your base game is installed
separately, arrange a test install with its `ZH_Generals/` pointing to those files. Do not move or
overwrite the original archives.

Configure asset-dependent CTest checks:

```sh
cmake -S GeneralsMD/Code -B build-linux -DZH_GAME_DATA="$PWD/build-linux/game-data"
cmake --build build-linux
ctest --test-dir build-linux --output-on-failure
```

Asset-dependent checks include install loading, replays and networking. They may take considerably
longer than the unit tests. Enabling them is not a claim that this session ran every such check.

### Repeat a match and its replay

```sh
GeneralsMD/Code/Tools/replay-check.sh \
  --generals "$PWD/build-linux/generals" \
  --data "$PWD/build-linux/game-data" \
  --seeds 0 --maxframes 12000 --keep
```

The harness builds a temporary file-link farm of the install, records a two-player AI skirmish,
plays its replay and repeats the seed. It compares the world checksum at the stopping frame and
checks that the AI built something. It also hashes the real install before and after; `--keep`
retains its logs, isolated user data and temporary root for inspection.

A passing comparison demonstrates same-machine, same-build determinism. Agreement with Windows,
another CPU architecture or another version requires separate evidence.

### Render a frame on NVIDIA

Use the temporary `root` path printed by the preceding `--keep` run. Set `play_root` below to that
path, or another file-link farm with real directories and individually linked files, rather than
the actual game install. The staged executable discovers its own overlay.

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

This was the NVIDIA ICD path on the tested Ubuntu install; other systems may use a different path.
The screenshot is written as `sshotNNN.bmp` in the isolated user-data directory. `-offscreen` renders
through the GPU without opening a window; `-headless` runs the simulation without rendering.

For menu screenshots, `-screenshot` counts shell passes. Pace an offscreen menu with
`ZH_OFFSCREEN_HZ=60` so its opening animation has time to finish before capture.

### Compare the GPU self-checks

To reproduce the NVIDIA comparison with captures kept in a separate directory:

```sh
mkdir -p build-linux/gpu-check/nvidia
SDL_VIDEODRIVER=offscreen \
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/nvidia_icd.json \
ZH_USER_DATA_DIR="$PWD/build-linux/gpu-check/nvidia" \
  ./build-linux/ffref_capture_selfcheck
```

On the tested machine, using `/usr/share/vulkan/icd.d/intel_icd.json` with a separate user-data
directory selects the Intel GPU for comparison. Passing on Intel does not resolve the NVIDIA
failure.
