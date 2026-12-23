# Generals Modernized in 2027 — opening the engine to modders

When we released 1.2.0, we’d tested six mods and asked you which ones
you wanted to play next. Since then, we’ve added support for more mods,
from **Zero Hour Enhanced** to **Generals Continue**. Along the way,
we’ve written compatibility adapters that translate the files and settings
different teams use to extend Zero Hour.

Now imagine you’re starting a mod of your own. If the engine already
does something you need, why should you have to wait for us to write
an adapter for your mod?

[Generals Modernized 1.2.1](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/releases/tag/v1.2.1-classic)
is our **final update of 2026**. Please keep
[reporting bugs](https://github.com/Shin-Aska/Command-and-Conquer-Generals-Modernized/issues).
We’ll address them as time allows. From here on, we’re putting our full
development effort into making Generals Modernized an engine you can
build mods for directly.

## Our 2027 roadmap

We’ll start by going through the adapters and identifying the features
other mods could use. We’ll bring those features together as **shared C++
functions** in the engine, then make them available to modders through
**Lua**. We’d like you to be able to test changes straight from your mod
folder, design a game mode, teach the AI to play it and control how water
and grass react in Modern graphics.

These are our priorities for 2027. Some of the ideas below may take longer.

We’ll know we’ve finished moving a feature when the original mod still
works unchanged and a new author can use it just by following the Lua
examples. We shouldn’t even need to know their mod exists.

```mermaid
flowchart TD
    Review["Review the compatibility adapters"] --> Core["Build shared C++ engine functions"]
    Core --> Verify["Test existing mods with their original files"]
    Verify --> Lua["Expose the functions through Lua"]
    Lua --> Docs["Publish examples and an API reference"]
    Docs --> Tools["Test and debug mods"]
    Docs --> Rules["New rules and game modes"]
    Docs --> Graphics["New graphics and particle effects"]
    Rules --> AI["Script how the AI plays"]
    classDef shared fill:#ddf5ec,stroke:#258269,color:#104b3b
    class Core,Lua shared
```

## How one mod’s feature becomes available to everyone

A water reflection in **Generals Continue** used to cast a dark rectangle
across the map. A jammer in **Contra X** cast a huge circle. In 1.2.1,
one check for the size and shape of a visual effect fixes both shadows.
It works even if we’ve never seen the mod before.

Other parts of the engine still need to know which mod is running. Take
**Zero Hour Enhanced**. Our water simulation recognizes names like
`WaterPlane4096` and `WaterBox4096` because treating a reflection surface
and its collision box as solid obstacles can flatten the waves across
an entire lake.

We want any author to be able to tell the engine that waves should pass
through a particular object. The Enhanced adapter would simply map those
old names to the same setting a new mod could use directly. The water
simulation could then treat both mods alike. Where the engine can read
the original settings itself, we can retire that part of the adapter.

```mermaid
flowchart TD
    Existing["Existing mod"] --> Data["Original files"]
    Data --> Adapter["Compatibility adapter"]
    New["New mod for Generals Modernized"] --> INI["INI definitions"]
    INI --> Lua["Optional Lua scripts"]
    Adapter --> Core["Shared C++ engine functions"]
    INI --> Core
    Lua --> Core
    Core --> Rules["Game rules"]
    Core --> Effects["Graphics and sound"]
    classDef shared fill:#ddf5ec,stroke:#258269,color:#104b3b
    class Core shared
```

## What you could do with INI and Lua

Say you’re designing a coastal gun. Its shells should throw up spray
at sea and kick up dust on land. Once the player researches incendiary
rounds, shells that hit land should burst into flame.

Two existing mods show why this is worth doing. **Reborn Omega** specifies
a different Scud Storm explosion after the Anthrax Beta upgrade. Our
adapter currently skips that instruction. **Zero Hour Enhanced** checks
whether a smoke shell landed in water by creating an invisible object
with a lifetime of one millisecond and using the way it dies to pick
the effect.

Both teams need a way to choose an effect when a projectile hits. Once
the engine can answer questions about the surface and the player’s
upgrades, you could combine those answers in your own script.

You’d still define the weapon and its effects in INI. The importer would
also look for optional `.lua` files. You could keep an entire mod in INI,
add a script to just one weapon or package both files as an add-on that
leaves the original archives untouched.

Here’s how you might connect your gun to a script. **This syntax is a
proposal. Lua support isn’t part of 1.2.1.**

```ini
OnImpact
  Script   = CoastalGun.lua
  Callback = ShellImpact
End
```

When the shell lands, the engine would call `ShellImpact`. Each method
on `hit` would call a C++ function exposed to Lua.

```lua
function ShellImpact(hit)
    if hit:isWater() then
        hit:playEffect("FX_WaterPlume")
    elseif hit:ownerHasUpgrade("Upgrade_IncendiaryRounds") then
        hit:playEffect("FX_IncendiaryBurst")
    else
        hit:playEffect("FX_DustBurst")
    end
end
```

You’d supply the three effects and decide when each plays. The engine
would handle the particles and sound.

The same idea applies to gameplay. In **Tiberian Dawn Redux**, try placing
a GDI power plant too far from your base. You’ll see $400 leave your account
and come right back. If a mod could supply its own placement rule,
the engine could use it to draw the build radius, turn the preview red
and reject the order before you spend anything.

## Testing a mod from your working folder

You fire the coastal gun just off the beach. You hear the explosion,
but there’s no spray. Did the shell hit sand? Did you misspell the
name of the effect? Did the game even load your latest script?

Today, Generals Modernized imports a copy of your mod. To try an edit,
you have to switch back to Vanilla, restart and import the folder again.
We’d like a **developer mode** that lets you launch a test match from
the folder you’re editing. You could reload some visual effects while
you play or restart the same scenario to test a new rule.

In that match, you could select the gun, see which file supplied its
weapon and follow the last shell through `ShellImpact`. If the shell hit
water but the game couldn’t find `FX_WaterPlume`, the error would point
you to the line in `CoastalGun.lua` that asked for it.

## Making your own game mode

What if those guns were the reason you were fighting over the beach?

Imagine a skirmish mode called **Coastal Control**. Three gun batteries
guard a bay. Hold at least two of them for two minutes straight and
you win. Lose your majority and your clock resets.

Your Lua script could respond each time a battery changes hands, start
or reset the countdown and declare the winner. Players could see who
holds each battery and how much time is left. Other map makers could
place three batteries on their own coastlines and reuse your script.

## Teaching the AI to play

With ten seconds left on your clock, the computer is shelling your base.
Its scouts just spotted an undefended battery. How do you tell the AI
that capturing that gun matters more?

We’d like you to be able to set priorities and build orders in Lua.
You could send nearby infantry to capture the gun, then switch production
to units that can defend it. The engine would still handle pathfinding
and combat. To see whether your changes helped, you could run the same
skirmish with each strategy and compare results without watching every
match.

We’d like to share **Coastal Control** as a playable example you can
take apart and change. It should use the same documented tools and
functions available to every modder.

## Making water and grass react

Think back to that coastal gun. What if the explosion could move the
water and grass around it?

With **Modern water** in 1.2.1, ships already push waves aside and leave
curved trails of foam. With **3D Grass**, individual blades sway in the
wind. We’d like to give modders a way to drive those effects themselves.

- **At sea**, a shell could send a ring of waves toward the shore and
  leave foam behind long after the spray falls back into the water.
- **On land**, the blast could flatten the grass outward from the crater.
  As the dust clears, the blades could slowly spring back up.

You can already make the spray and dust with particles. Making the
surface itself react takes access to the renderer. We have the source
code, so we can expose those controls through Lua. Another team could
use them for a hovercraft that parts the grass, crosses the beach and
kicks up a wake, all without patching the game executable or maintaining
a custom DLL.

**If you were starting a mod for Generals Modernized tomorrow, what would
you want the engine to let you do?** Tell us in the comments. If you’ve
already worked around a limitation with a custom DLL, a clever INI trick
or an invisible object, we’d love to see how you did it.
