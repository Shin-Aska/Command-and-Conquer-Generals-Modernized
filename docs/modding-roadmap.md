# Generals Modernized — internal modding roadmap for 2027 and beyond

This draft starts from [1.2.1](releases/v1.2.1-classic.md). The
[ModDB article](archive/moddb-2027-modding-roadmap.md) describes what authors
could build. The phases below set implementation priorities and acceptance
tests. They carry no release dates.

Phases 1–3 are essential for authors to develop and test their own mods.
Game modes and graphics can proceed independently after that. The AI work
in phase 6 needs the objectives from phase 4. Packaging follows in phase 7.
Modded multiplayer is a longer-term goal.

Use **Coastal Control** as the example mod throughout. Start with one
coastal gun and build up to a skirmish against an AI opponent. Someone
outside the team should be able to recreate it from the public API
reference and examples, without a dedicated adapter or private functions.

## Checks for every phase

- Keep Vanilla defaults, existing INI-only mods and authored map scripts
  working on Windows and Linux. Keep original archives and profiles intact.
- Pair each adapter change with a test using the original mod and a small
  independent example. Extend [test_modmanager](../GeneralsMD/Code/Tests/test_modmanager.cpp)
  with synthetic packages so contributors can run checks without private mods.
- For simulation changes, extend [test_mod_game](../GeneralsMD/Code/Tests/run_mod_check.py).
  With a fixed seed, compare world checksums at the same tick in live play,
  replay and a resumed save. Check that incompatible content produces a
  useful error. Record the build, platform, inputs and any skipped tests.

## 1. Shared C++ functions and extended INI

Inventory the fields each adapter translates, approximates or drops. Start
with [water obstacles](../GeneralsMD/Code/GameEngineDevice/Source/W3DDevice/GameClient/Water/W3DWater.cpp)
and [Reborn Omega’s INI extensions](../GeneralsMD/Code/Mods/Reborn.cpp).

- Let an object declare whether it obstructs waves. Map Zero Hour Enhanced’s
  reflection surfaces and collision boxes to that setting. Keep movement,
  building placement and collision rules independent.
- Give weapon effects a shared way to query impact surface and owner
  upgrades. Use it to honor Reborn’s skipped detonation effect override.
- Generalize Reborn’s object inheritance and module overrides. Document
  defaults and override order. Report unknown fields with the file and line.

**Done when** waves pass through `WaterBox4096` in unmodified Zero Hour
Enhanced and through a new mod’s equivalent object with a different name.
Solid obstacles must still block waves. Verify that Reborn’s Scud Storm
changes effects after Anthrax Beta and that an INI-only mod can inherit
an object and replace one module without changing its parent.

## 2. Optional Lua scripting and API reference

Build on the phase 1 queries. Extend the [importer](../GeneralsMD/Code/Mods/Import.cpp)
to accept Lua source in declared mod paths. Bind an INI event to a named
callback and publish the first versioned API with a working coastal gun.

- Restrict scripts to approved engine functions. Exclude native modules,
  arbitrary file access, processes and networking. Limit memory and work
  per callback and define how failures stop a faulty script.
- Define event order, simulation ticks, seeded randomness and the script
  state saved with a match. Include scripts and API versions in compatibility
  checks. Keep cosmetic effects independent of simulation decisions.

**Done when** the example selects spray, dust or incendiary effects as
documented. A missing callback, forbidden operation or runaway script
produces a diagnostic without hanging the game or damaging a profile.

## 3. Developer mode and debugging tools

Launch an offline test match from a working folder using an isolated
profile and the same file precedence as an imported mod.

- Report missing assets, invalid references and script errors with the
  source path and line. Show which file supplied a unit, weapon or effect.
- Let authors spawn a target, inspect a unit and trace a callback. Reload
  supported visual changes to INI and Lua in place. For gameplay edits,
  offer to restart the scenario with the same map, factions and seed.
- Expose repeatable headless skirmishes and report outcomes and script errors.

**Done when** an author can find a misspelled `FX_WaterPlume`, fix it
and retest the shot without reimporting. A fresh import of the corrected
folder must reproduce the result with developer mode off.

## 4. Custom game modes

Build on [recorded match rules](classic-restoration/classic-match-rules.md). Let a mod register
a skirmish mode, declare the map objects it needs and display objectives
and timers. Expose ownership changes, game timers and victory conditions
to Lua. Keep the mode optional and validate the map before starting.
For custom placement rules, use the same check for the build preview
and the order itself so an invalid placement never charges the player.

In Coastal Control, a player wins after holding at least two of three
batteries continuously for 120 seconds. Reset the clock on loss of the
majority. Changing from three batteries to two keeps the clock running.

**Done when** the same script works on two maps. Test a loss of control
at 119 seconds, a save during the countdown and a replay through victory.
An ordinary skirmish on either map must retain its usual victory rules.

## 5. Scriptable Modern graphics

Let impact events request waves, foam and temporary grass displacement.
Respect visibility, the player’s graphics choices and the renderer’s
[existing water limits](releases/v1.2.1-classic.md#ship-wakes-and-wave-distortion).
Provide a particle fallback for Classic graphics. Use the same approach
later for wakes, weather and lighting transitions.

**Done when** a recorded barrage produces the intended effects on land
and water without revealing hidden units. Compare frame times with effects
on and off. Classic, Modern and headless runs must agree on world checksums
even when the renderer drops an effect.

## 6. Programmable AI and campaign tools

Use the phase 4 objectives to guide a computer player. Let Lua choose
build orders, scouting targets, attacks and retreats using information
available to that player. Submit normal game orders for validation,
pathfinding and combat. Preserve [authored map AI](../GeneralsMD/Code/GameEngine/Source/GameLogic/Map/SidesList.cpp)
unless the author explicitly selects a replacement.

Reuse the objective and timer functions in missions. Let a campaign
declare which outcomes carry into its next mission and store that
progress in the mod profile.

**Done when** a seeded test shows the AI scouting a battery, sending
infantry to capture it before the opponent wins and defending it once
ahead. Verify that it cannot query unseen defenders. In a two-mission
example, a captured battery must remain captured after saving, loading
and advancing.

## 7. Mod dependencies and packaging

Extend the [mod manager](../GeneralsMD/Code/GameEngine/Include/Common/ModManager.h)
with a manifest describing the mod ID, version, required API, dependencies,
optional add-ons and settings. Show the mod’s settings in Options and
keep existing single-mod imports working.

- Resolve load order before launch. Explain missing versions, dependency
  cycles and file conflicts, including which package supplies each override.
- Export a distributable package from the development folder. Record the
  active package versions, content digests, load order and gameplay settings
  for saves and replays.

**Done when** another machine can import Coastal Control and an optional
add-on, reproduce the author’s match and remove the add-on cleanly.
An incompatible update must identify the mismatch before loading a save.

### Nested mods and legacy packages

Use [EPA's startup failures and idle AI](../PORTING.md#nested-mods-and-empire-of-the-pacific-alliance)
as a regression case. Selecting the last submod should resolve the whole
chain while keeping the parent profiles independently usable. Each package
only needs to describe its immediate requirements.

| Example package | Requires | Rule stored with this version |
| --- | --- | --- |
| ROTR 1.86 patch | ROTR 1.85 | Replace matching files and inherit the rest. |
| ROTR 1.87 PB 2.0 | ROTR 1.86 | Exclude the inherited `!Rotr_AI.gib` and `!Rotr_INI.gib` for this branch only. |
| EPA 1.0 | ROTR 1.87 PB 2.0 | Require EPA to supply `Data/Scripts/SkirmishScripts.scb` for standard skirmishes. |

1. Store each imported version once. An author manifest or a separate local
   file describes the ordered requirements, version constraints, exclusions
   and required file providers. For older mods, let the player choose an
   installed parent, exclude inherited archives and preview the result in
   **Options → Mods**. Save and share those rules without bundling assets.
   Match legacy imports by content digest. A renamed download should still work.
2. Resolve requirements recursively, parents first. Include a shared parent
   once, pin exact versions and digests, and show the dependency chain on a
   missing parent, incompatible versions or a cycle. Require explicit order
   for conflicting siblings. Keep the last working selection on failure.
3. Build one read-only `Mods::Mount`
   for the selected profile. Apply exclusions to the named ancestor before
   indexing its archives. Within each layer preserve existing loose-file and
   archive precedence. Across layers the child wins. Use the same index for
   file reads and directory listings. Retain the winning package, archive and
   overridden candidates for each path. Keep the rules in data so adding a
   submod requires no new `ModFamily` or filename checks in C++.
4. Validate required providers again when the map and match rules are known.
   Show which script will run and why. If a rule would bypass required AI
   scripts, offer to turn that rule off before starting the match. Respect
   authored map scripts and explain when they take precedence.
5. Keep saves and settings under the selected profile. Fingerprint the ordered
   versions, digests, exclusions, overrides and gameplay options for replays
   and saves. On update or removal, list affected profiles and retain pinned
   versions until the player accepts a replacement or removes the last reference.

Test with small synthetic archives in [test_modmanager](../GeneralsMD/Code/Tests/test_modmanager.cpp).
Cover a parent, patch and two nested submods, a shared dependency, a stale
object visible only through directory enumeration and a script supplied by
the wrong layer. Verify that switching back restores the parent and that
changing a provider invalidates the old replay. With private EPA files,
check actual AI construction in [run_mod_check.py](../GeneralsMD/Code/Tests/run_mod_check.py)
and verify that an incompatible match rule is caught before launch.

## 8. Modded multiplayer

Keep mods offline until the earlier phases demonstrate repeatable simulation
and reliable content checks. Start with two machines on a LAN using the
same build. Compare the build, map, resolved packages, script API and match
rules before players can start. Disable developer commands and live reload.

**Done when** two independent peers finish the example match with matching
checksums and can replay it. Test different local graphics settings and
confirm that changing one script on one peer blocks the match with a useful
message. Verify Windows, Linux and mixed-platform pairs separately before
claiming support for each combination.
