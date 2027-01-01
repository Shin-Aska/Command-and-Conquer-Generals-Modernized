# Retired HUD art staging audit

Measured on 2026-12-02 against `build-linux/overlay`, after the existing retired faction/talent/mode
filters and before the proposed HUD exclusions. The scratch evidence file is
`build-linux/classic-goal/evidence/hud-art-inventory.json`; it lists each source/staged path, byte size,
logical texture, mapped name and current stage-filter result. The audit script is
`build-linux/classic-goal/hud-art-inventory.py`.

| Family still staged | Files | Bytes |
| --- | ---: | ---: |
| USA/China/GLA fork HUD, controls and disconnect art | 48 | 36,714,493 |
| Observer desk | 11 | 7,099,692 |
| Shared Helpbox tooltip | 2 | 137,093 |
| Old bar paintings and China beacon | 11 | 1,681,233 |
| Custom faction portraits | 2 | 3,146,970 |
| Total | 74 | 48,779,481 |

These are 26 mapped-image INIs containing 1,141 definitions and 48 physical textures, totaling
46.52 MiB. A token audit found no candidate mapped name in the extracted reference stock WNDs,
ControlBarScheme.ini or Mouse.ini. Logical `.tga` names in the mapped definitions also resolve to
physical `.dds` textures, so exclusions must match all suffixes.

## Removal recommendation

Exclude these source families from release staging, keeping the developer sources:

- `INI/MappedImages/*/ReforgedHud*.ini`
- `INI/MappedImages/*/ReforgedBar*.ini`
- `INI/MappedImages/*/ReforgedFactionPortraits.ini`
- `Art/Textures/ReforgedHud*`
- `Art/Textures/ReforgedBar*`
- `Art/Textures/ReforgedFactionPortraits.*`

All actual `ReforgedBar*` texture matches are the nine legacy bar plates plus China beacon; no
`ReforgedBarrelHeat` texture is present. The runtime control-bar plate table is measurement-only:
`ControlBarPlateForSide` returns null while `TheControlBar` exists. Stock schemes load only
Default/ControlBarScheme.ini and ControlBarScheme.ini. Every selectable/saved HUD layout normalizes
to `HUD_LAYOUT_RETAIL`, independently of graphics preset. Runtime Advanced uses original gadget
factory visuals and needs none of these atlases. The ordinary options form has no candidate art.

The observer interlock is repaired in source: `drawObserverConsole` first clears hits with
`forgetConsole`, checks `isCurrentSchemePainted`, restores original console windows and returns
for an unpainted stock scheme. This prevents the fork console's `keepConsoleWindows` path from
hiding the original observer controls or retaining stale input. Native verification remains pending.

Three retained optional paths currently use candidate art but already provide safe alternatives:

- `Mouse::draw` uses Helpbox cursor pieces, falling back to the original Mouse.ini rectangle/colors
  when `ControlBarDrawNinePieceBox` returns false. The nine-piece helper tests required corners.
- `AirliftPanel` and the optional trainer in `GameConsole` use Helpbox card pieces, falling back to
  solid panels. `getTabImage` returns null for stock schemes with no tab-panel image; callers preserve
  original controls or use their existing plain fallback.
- `InGameUI::drawIncomeReadout` requests a faction Powers atlas readout plate. `HudReadout_draw`
  explicitly draws a solid dark plate when this image is absent. The stock superweapon text branch
  does not draw the fork tray. `UIStyle::factionPortrait` similarly falls back to original
  `armyPortrait`; the retired picker has no attach call, and QuickMatch custom page setup is guarded
  against retail layout.

Keep independent helper/visual definitions and art such as `ReforgedForceAttack`, `ReforgedReconHud`,
`ReforgedMatchClock`, guard shields and world markers. `ClassicCommands.ini` references
`SNForceAttack`, and optional clock/recon rendering still resolves its own mapped images. A broad
`Reforged*` filter would remove these unrelated features. Original radar, commands, powers, observer
rows and gadget skin resolve from installed archives; HD models/textures and the SDL renderer remain
independent of the removed layout artwork.

The staging worker received the exact recommendation and observer interlock. This audit did not
change or restage the overlay while native verification was using it. Native tooltip/optional-panel,
observer, original HUD, menu and Advanced checks should follow the next controlled staging pass.
