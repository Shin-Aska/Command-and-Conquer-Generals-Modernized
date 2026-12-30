# Stock collision damage check

The restored path follows the `RETAIL_COMPATIBLE_CRC` arms of improved-original
`GeneralsMD/Code/GameEngine/Source/GameLogic/Object/Update/PhysicsUpdate.cpp:1387–1450`
at reference revision `c09788f87d9ba30323c227596d836dd668f21a0f`.
Its other arms document the 2026 single-target collision fixes; those change collateral damage
and are not the stock experience selected here.

A descending collider above `DefaultStructureRubbleHeight` fires its configured temporary area
weapon. Structure impacts then destroy the collider regardless of its kind. Stock vehicle crash
weapons have nominal damage 30 and primary radius 30, and affect allies, enemies and neutrals;
actual health loss depends on armor, geometry and range. The building weapon uses EXPLOSION,
and the non-building weapon uses CRUSH. These are observations of the installed `INIZH.big`;
no definitions from that archive are copied into this repository.

The added roof-triggered direct damage and aircraft structure-crash exemptions were removed.
Stock death modules default to no added DeathMomentum; jets use the module's original FallHowFast
lift and original destruction timer. Existing client-only crash FX/splash wrappers remain.

## Reproduce

Use a freshly staged executable/overlay and the development overlay containing
`Scenarios/crasharea.txt`, with isolated user data as described in [linux.md](../linux.md).
The authoring uses only stock object names and ordinary scenario commands.

```sh
<staged-bin>/generals -headless -quickstart -noshellmap -observer -multiInstance -noFPSLimit \
  -map "Maps\Twilight Flame\Twilight Flame.map" -autoskirmish 2 -takeover \
  -side 0 FactionAmerica -side 1 FactionChina -seed 7 -maxframes 900 \
  -scenario crasharea -logPrefix crasharea_
```

The scene places harmless power plants and Hackers along the flight path; Avengers shoot the
Raptor. The existing `jetcrash` and `cargocrash` fixtures also exercise aircraft deaths, but their
comments describe retired Reforged blast/fire weapons and cannot establish stock collision parity.

For a scenario run only, the actual physics collision records `HEADLESS CRASH DAMAGE` for each
nearby object, with collider ID, direct/collateral identity, horizontal distance and health before
and after the real temporary weapon call. This diagnostic reads state and does not change it.

## Expected distinction

An accepted run must contain an actual structure or non-building physics crash and an eligible
neighbor inside its effective radius. Under stock area behavior, that neighbor (`direct 0`) can
lose health alongside the directly collided object. Under the former target-only patch, only the
direct target loses that collision's health. The outer row provides controls, while the log gives
actual distances rather than assuming where the aircraft will crash. A run with no crash event or
no eligible collateral neighbor is inconclusive and must not be reported as passing.

Repeat the same seed and staged data with ClassicGraphics on/off; the headless simulation does not
need Vulkan, and rendered visual comparison should use the same scenario separately. No gameplay
run of this new fixture was performed in the source-repair pass; integration build and runtime
validation belong to the parent task.

On the native Linux checkpoint with fingerprint `0x4616DE65`, a real aircraft collision at frame 188 damaged two power plants in the same physics update. Collider 289 reduced object 274 from 800 to 770 health on direct impact and object 273 from 800 to 770 as collateral. The probe reached frame 900 with checksum `0x6CCF01DA`. [Collision evidence](../../build-linux/classic-goal/evidence/checkpoint-crash/area.log)
