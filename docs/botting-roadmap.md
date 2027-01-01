# Generals Modernized — botting roadmap

**Draft for 2027.** A bot is an independent Lua player. Its author controls
everything from the opening build to the movement of individual units.
Two authors could pit their bots against each other in vanilla Zero Hour
or Reborn without changing either game. A mod could also bundle a bot.

**Choose one game for the match and one controller per player.** The
lobby checks both installed and bundled bots against the same rules.

```mermaid
%%{init: {"flowchart": {"nodeSpacing": 26, "rankSpacing": 36}}}%%
flowchart LR
    accTitle: Two sources of bots, one skirmish lobby
    accDescr: The shared library and active mod contribute bot manifests. The lobby checks compatibility with the selected game and runs each chosen bot in its own slot.
    library["Shared library<br/>Installed bots"] --> catalog["Bot catalog<br/>Read bot.json"]
    bundle["Active mod<br/>Bundled bots"] --> catalog
    catalog --> lobby["Skirmish lobby<br/>Check compatibility"]
    game["Match rules<br/>Game, map and factions"] --> lobby
    lobby --> first["Slot 1<br/>Bot A and its memory"]
    lobby --> second["Slot 2<br/>Bot B and its memory"]
    classDef shared fill:#ddf5ec,stroke:#258269,color:#104b3b
    class catalog,lobby shared
```

## One package, two locations

Each version is a self-contained folder with a data-only `bot.json` and
an entry point `bot.lua`. The script returns one table of callbacks.
Its author can ship the same folder independently or include it in a mod.

```text
<library>/bots/harbor.kestrel/1.2.0/
  bot.json
  bot.lua

CoastalControl/bots/coast.raider/1.0.0/
  bot.json
  bot.lua
```

- **Installed bots** live beside `mods/` and `profiles/` in the
  [shared library](../GeneralsMD/Code/Mods/ModManager.cpp). Scan this
  location even when no mod is active. No bot needs its own game profile.
- **Bundled bots** appear while their mod is active. Switching away
  removes those entries from the lobby and leaves installed copies alone.
  Preserve `bots/` during [import](../GeneralsMD/Code/Mods/Import.cpp)
  for both INI and Lua mods. Keep it outside the game file override order.

To distribute Raider separately, copy `coast.raider/1.0.0/` unchanged
from `CoastalControl/bots/` to `<library>/bots/`. The location controls
when the lobby discovers it. Its manifest still limits it to
[Coastal Control](modding-roadmap.md#the-mod-folder).

## Compatibility and selection

Read manifests without executing Lua. The lobby shows each bot's author,
version and source. A player picks **Bot** for an open slot and chooses
a compatible bot and faction. A mod can suggest a default in
`skirmish.lua`. The player can change it without editing files.

<details open>
<summary>bot.json — an independent bot supporting two games</summary>

```json
{
  "id": "harbor.kestrel",
  "name": "Kestrel",
  "author": "Harbor",
  "version": "1.2.0",
  "botApi": 1,
  "targets": [
    { "ruleset": "zero_hour", "factions": ["FactionAmericaAirForceGeneral"] },
    { "ruleset": "reborn_omega", "version": "1.08",
      "factions": ["FactionAmericaAirForceGeneral"] }
  ]
}
```

</details>

<details>
<summary>bot.json — Raider, bundled with Coastal Control</summary>

```json
{
  "id": "coast.raider",
  "name": "Raider",
  "author": "Coastal Control",
  "version": "1.0.0",
  "botApi": 1,
  "targets": [
    { "ruleset": "coastal_control", "version": "1.0.0",
      "factions": ["HarborGuard"],
      "requires": {
        "objects": ["HQ", "Builder", "Yard", "CoastalGun"],
        "commands": ["TrainBuilder", "BuildYard", "TrainGun"],
        "publicStarts": true,
        "minApproaches": 1
      }
    }
  ]
}
```

</details>

1. **Identify the active ruleset.** The engine supplies `zero_hour` for
   Vanilla and identifies known legacy releases such as `reborn_omega`
   from their content. For an unrecognized INI mod, show its game data
   digest as an exact target ID that a bot author can copy. Lua mods
   declare their own ID and version in `main.lua`, even when they use
   Zero Hour as a base. Renaming or cloning a profile leaves its ruleset intact.
2. **Match a target.** Check the bot API independently of the mod API.
   One target must match the ruleset, its version when specified, and the
   selected faction. An unknown version fails an exact version check.
   Check requirements against the final definitions, map and match
   rules. A required command can be defined but locked at match start.
   Recheck on lobby changes. Show the reason a choice is
   unavailable, such as `Raider requires public starts`.
3. **Resolve the exact package.** Use `id@version` for lobby defaults.
   Collapse identical copies. If the same ID and version have different
   contents, show both sources and require an explicit choice. Never
   select by folder order.
4. **Start only selected bots.** Give each slot its own Lua environment,
   memory and player view, even for two copies of the same bot. Bots can
   read their own package and use the bot API. They cannot replace game
   files, inspect another bot's memory or issue orders for another slot.
   Collect orders from all slots before resolving the tick so the last
   bot called cannot react to the first bot's orders on that tick.

## Skirmish controllers

Extend [skirmish slots](../GeneralsMD/Code/GameEngine/Include/GameNetwork/GameInfo.h)
and [unattended matches](../GeneralsMD/Code/GameEngine/Source/Common/GameEngine.cpp)
with the same bot selection. Vanilla and INI mods need no `main.lua` or
`ai.lua` to use it. Map scripts retain control of their own sides.

```mermaid
%%{init: {"flowchart": {"nodeSpacing": 26, "rankSpacing": 36}}}%%
flowchart TD
    accTitle: Two ways to control a computer player
    accDescr: Each slot uses either a profile interpreted by the engine or a Lua bot with private memory. Both see player information and issue orders through normal command validation.
    profile["ai.lua<br/>Warden profile"] --> native["Engine AI<br/>Plans and unit control"]
    view["Player's view<br/>Map, units and events"] --> native
    view --> bot["Lua bot<br/>onFrame and slot memory"]
    script["Bot package<br/>Raider's bot.lua"] --> bot
    native --> orders["Shared command checks<br/>and simulation"]
    bot --> orders
    classDef shared fill:#ddf5ec,stroke:#258269,color:#104b3b
    class native,bot shared
```

| Slot | Who decides what to do | Who directs individual units |
| --- | --- | --- |
| `controller = "human"` | The player | The player and normal unit behaviors |
| `controller = "ai", ai = "Warden"` | The engine follows the slot's [AI personality](modding-roadmap.md#two-ai-personalities-for-one-faction) from `ai.lua` | The engine handles combat micro |
| `controller = "bot", bot = "coast.raider@1.0.0"` | The selected bot package | The bot can issue orders to every unit on every tick |

### Warden against Raider

In the [Coastal Control example](modding-roadmap.md#lua-definitions),
replace the `slots` field in `skirmish.lua` to pit the mod's
[Warden profile](modding-roadmap.md#engine-ai-profiles) against Raider.
The lobby resolves the same bot ID whether Raider ships with the mod
or a player installs it separately.

```lua
slots = {
  { team = 1, start = 1, faction = "HarborGuard", controller = "ai", ai = "Warden" },
  { team = 2, start = 2, faction = "HarborGuard", controller = "bot", bot = "coast.raider@1.0.0" },
}
```

### Matches to try

Both slots use the same map, rules and game data. Watch these example
matchups as an observer or run them headless. Neither requires a human
player slot.

| Active game | Slot 1 | Slot 2 |
| --- | --- | --- |
| Vanilla Zero Hour | Harbor's Kestrel as Air Force | Ridge's Anvil as Tank |
| Reborn Omega 1.08 | The same Kestrel package as Air Force | Ridge's Reborn edition of Anvil as Tank |
| Coastal Control | Bundled Raider as Harbor Guard | Another author's installed Harbor Guard bot |

A Zero Hour-only bot and a Reborn-only bot need a common target before
they can play each other. Sharing faction names is insufficient.
The [mod tests](../GeneralsMD/Code/Tests/run_mod_check.py) show how mods
can reuse a Zero Hour faction ID for a different army. Supporting two
targets means the bot author has accounted for each game's roster and
orders. Listing a target cannot translate a strategy automatically.

## The Lua bot API

The proposed Lua interface draws on BWAPI's model of a bot that reacts
to events, inspects the match and commands individual units.
[AI callbacks](https://bwapi.github.io/class_b_w_a_p_i_1_1_a_i_module.html),
[game queries](https://bwapi.github.io/class_b_w_a_p_i_1_1_game.html),
[unit commands](https://bwapi.github.io/class_b_w_a_p_i_1_1_unit_interface.html).

### What a bot can see and do

The engine calls `onStart(g, s)` after placing the starting forces.
`g` is the read-only player view and `s` starts as an empty table private
to the slot. Every **simulation tick**, deliver events in simulation
order, then call `onFrame(g, s)` once. All callbacks for one slot see
the same filtered snapshot of that tick, even in headless matches.
`onEnd(g, s, result)` receives the outcome.

Run callbacks in a restricted environment with fixed work limits and
simulation time. Let authors trace ticks, visible IDs, orders and
rejections.

| Interface | Proposed contract |
| --- | --- |
| Game content | `g.ruleset.id`, `g.ruleset.version` and `g.me.faction` identify the selected game and army. Expose the resolved unit, weapon and command definitions to the bot whether they came from retail INI, a mod adapter or Lua. |
| Player and map | `g.me` exposes credits, power, upgrades and allies. Query visible resources, explored ground, height, passability, path length and legal build sites. `g.map` supplies public waypoints. The lobby decides whether `g.enemyStart` is known. |
| Technology | `g:tech()` lists the player's visible options and grants by ID. Show prerequisites, costs, research time, roster effects and whether a choice can be changed. Each option identifies its producer type (`at`), command ID (`command`) and status (`active`, `pending`). |
| Production | `g:commands(id)` returns the producer's current command definitions by ID. A train command's `target` is the unit type. With a full queue or insufficient funds, the command stays listed and `g:canIssue` returns `false, reason`. |
| Unit inspection | `g:mine(type)`, `g:enemies()`, `g:near(point, radius)` and `g:unit(id)` return read-only records. Inspect type, owner, position, health, velocity, order, target, weapon range, cooldown and production queue where observable. Lists use stable unit ID order. |
| Events | `onUnitCreate`, `onUnitComplete`, `onUnitShow`, `onUnitHide`, `onUnitDamage`, `onUnitDestroy` and `onOwnerChange` receive `(g, s, id)` for observable changes. IDs are stable for the match. A hidden enemy's ID stops resolving. Its death in fog sends no event. |
| Orders | Check `g:canIssue(id, command, target)`, then submit with `g:issue(id, command, target)`. The optional target is a unit ID or position. Move, stop, attack, attack-move, gather, build, train, choose a branch, research, use abilities or cancel. Use the active game's command IDs. |
| Results | Submission returns a ticket or `nil, reason`. Recheck ownership, visibility, funds and prerequisites at execution. Report through `onCommandResult(g, s, ticket, tick, ok, reason)`. Accepted training enters the queue. `onUnitComplete` signals the actual spawn. |

Send `onTechChange(g, s)` when the bot's choices or grants change and
`onCommandsChange(g, s, id)` when an owned producer's roster changes.
Deliver both before `onFrame` with the updated player view. A hidden
enemy unlock sends no event. If an order loses its command before
execution, report the rejection without charging or substituting a unit.

The existing [Strategic AI](../GeneralsMD/Code/GameEngine/Source/GameLogic/AI/AIPlayer.cpp)
scouts, retreats and handles some kiting. It must never issue orders for
a bot-controlled slot. Route bot orders through the normal
[unit queues](../GeneralsMD/Code/GameEngine/Source/GameLogic/AI/OrderQueue.cpp)
and [command execution](../GeneralsMD/Code/GameEngine/Source/GameLogic/System/GameLogicDispatch.cpp).
The engine still owns pathfinding, collision, aiming, reloads and damage.

## Example bot — Raider on Breakwater

Raider plays Harbor Guard on Breakwater. It starts with an HQ, a builder
and 1,000 credits. Its goal is to destroy the opposing HQ. It needs a
public enemy start and at least one reachable approach. The example map
offers two routes, Quay and Bluff.

Raider revisits strategy every 15 ticks and controls each gun every tick.
These timings, the two-gun advantage and the choice of routes belong to
this bot. Another bot can organize its army differently with the same API.

<details>
<summary>bots/coast.raider/1.0.0/bot.lua — scouting, production and combat</summary>

```lua
-- bot.lua
local Raider = {}

function Raider.onStart(g, s)
  local hq = g:mine("HQ")[1]
  s.hq, s.home = hq.id, hq.exit
  s.reports, s.passed = {}, {}
  s.defendUntil, s.rethink = 0, true
end

function Raider.onUnitDamage(g, s, id)
  if id == s.hq then
    s.defendUntil, s.rethink = g.tick + 8 * g.hz, true
  end
end

function Raider.onUnitDestroy(g, s, id)
  s.passed[id], s.rethink = nil, true
end

local function threats(g, enemies, point, radius)
  local n = 0
  for _, e in ipairs(enemies) do
    if e.range > 0 and g:distance(e.pos, point) <= (radius or e.range) then
      n = n + 1
    end
  end
  return n
end

local function chooseRoute(g, s, enemies)
  local best, bestRisk, defenders
  for _, name in ipairs(g.map.approaches) do
    local p = g:waypoint(name)
    if g:visible(p) then
      s.reports[name] = { count = threats(g, enemies, p, 450), tick = g.tick }
    end
    local r = s.reports[name]
    if r and g.tick - r.tick >= 30 * g.hz then
      s.reports[name], r = nil, nil
    end
    -- Clear beats unknown. Unknown beats a defended approach.
    local risk = r and 2 * r.count or 1
    if not bestRisk or risk < bestRisk then
      best, bestRisk, defenders = name, risk, r and r.count
    end
  end
  return best, defenders
end

local function produce(g, s, defend)
  local builder, yard = g:mine("Builder")[1], g:mine("Yard")[1]
  if not builder and (not yard or not defend) then
    if g:pending("Builder") == 0 then g:issue(s.hq, "TrainBuilder") end
  elseif not yard then
    if g:pending("Yard") == 0 then
      local site = g:buildSite(builder.id, "Yard", s.home)
      if site then g:issue(builder.id, "BuildYard", site) end
    end
  elseif yard.idle and g:pending("CoastalGun") == 0 then
    g:issue(yard.id, "TrainGun")
  end
end

local function plan(g, s, guns, enemies)
  local route, defenders = chooseRoute(g, s, enemies)
  local ready = 0
  s.scout = nil
  for _, u in ipairs(guns) do
    if 2 * u.health >= u.maxHealth then
      ready, s.scout = ready + 1, s.scout or u.id
    end
  end
  if threats(g, enemies, s.home, 450) > 0 then
    s.defendUntil = g.tick + 8 * g.hz
  end
  local goal = "regroup"
  if g.tick < s.defendUntil then
    goal = "defend"
  elseif s.goal == "attack" and ready >= 2 and not s.reports[s.route] then
    goal, route = "attack", s.route  -- Keep advancing when a report expires.
  elseif defenders == nil and ready > 0 then
    goal = "scout"
  elseif defenders ~= nil and ready >= defenders + 2 then
    goal = "attack"
  end
  if goal ~= s.goal or route ~= s.route then s.passed = {} end
  s.goal, s.route, s.rethink = goal, route, false
  produce(g, s, goal == "defend")
end

local function fight(g, u, enemies, left)
  local target
  for _, e in ipairs(enemies) do
    if left[e.id] > 0 and g:inRange(u.id, e.id) then
      if not target or (e.range > 0 and target.range == 0) or
          ((e.range > 0) == (target.range > 0) and left[e.id] < left[target.id]) then
        target = e
      end
    end
  end
  if not target then return false end

  if u.cooldown == 0 then
    local ticket, why = g:issue(u.id, "attack", target.id)
    if ticket or why == "unchanged" then
      left[target.id] = left[target.id] - g:damage(u.id, target.id)
    end
  else
    -- Find a safer step that keeps the next shot in range and on time.
    local best, risk = nil, threats(g, enemies, u.pos)
    for _, p in ipairs(g:neighbors(u.pos)) do
      local t = g:travelTicks(u.id, p)
      if t and t + g.delay <= u.cooldown and g:distance(p, target.pos) <= u.range then
        local n = threats(g, enemies, p)
        if n < risk then best, risk = p, n end
      end
    end
    if best then g:issue(u.id, "move", best) end
  end
  return true
end

function Raider.onFrame(g, s)
  local guns, enemies = g:mine("CoastalGun"), g:enemies()
  if s.rethink or g.tick % 15 == 0 then plan(g, s, guns, enemies) end

  -- Account for shots already committed before assigning the next volley.
  local left = {}
  for _, e in ipairs(enemies) do left[e.id] = e.health end
  for _, u in ipairs(guns) do
    if u.locked and left[u.target] then
      left[u.target] = left[u.target] - g:damage(u.id, u.target)
    end
  end

  local via = g:waypoint(s.route)
  for _, u in ipairs(guns) do
    if g:distance(u.pos, via) <= 40 then s.passed[u.id] = true end
    if not u.locked then
      local recalled = s.goal == "defend" and g:distance(u.pos, s.home) > 450
      if recalled or 2 * u.health < u.maxHealth or s.goal == "regroup" then
        g:issue(u.id, "move", s.home)
      elseif s.goal == "scout" then
        g:issue(u.id, "move", u.id == s.scout and via or s.home)
      elseif not fight(g, u, enemies, left) then
        local dest = s.passed[u.id] and g.enemyStart or via
        g:issue(u.id, "attack_move", s.goal == "defend" and s.home or dest)
      end
    end
  end
end

return Raider
```

</details>

| Query used by Raider | Meaning |
| --- | --- |
| `tick`, `hz`, `delay` | Current logic tick, ticks per game second and delay in ticks before a submitted order can execute. |
| `mine(type)`, `pending(type)` | Completed objects of that type and the count still requested, queued or under construction. Count each pending object once. The HQ's `exit` is a world position. |
| `waypoint(name)`, `visible(point)`, `enemies()` | Public coordinates, current sight and currently visible, detected opponents. `range` is the known ground weapon range, zero for unarmed objects in this example. |
| `distance(a, b)`, `neighbors(point)`, `travelTicks(id, point)` | World distance, adjacent ground cells in stable order and estimated travel time including turning and settling. An unreachable cell returns `nil`. |
| `inRange(id, target)`, `damage(id, target)` | Whether the weapon can reach a legal target and its estimated damage from observable data. `cooldown` counts ticks to the next shot. `locked` means a shot is committed. |
| `buildSite(id, type, near)`, `issue(id, command, target)` | Suggest a site using known terrain or return `nil`. Repeating an active or pending order returns `nil, "unchanged"` so the bot can keep aiming or moving. |

### Checks for a playable bot

| Change to the same skirmish | Expected behavior |
| --- | --- |
| Both approaches are unseen | Send one healthy gun to Quay. Keep the others home. |
| Spot two guns at Quay, lose sight of them, then see an empty Bluff | Remember the contact for 30 game seconds. Advance through Bluff. When the sighting expires behind the squad, keep advancing. |
| Two guns can shoot two armed enemies | With 150 health left on the first target and 800 on the second, both guns focus the first. At 60 health, one 90-damage shot suffices and the other gun switches targets. |
| A gun is reloading | Step only if the move reduces exposure, keeps the target in reach and finishes before the next shot. Never interrupt a committed shot. |
| The HQ takes fire or a gun drops below half health | Recall distant guns on the damage event and defend for eight game seconds after the last threat. A wounded gun withdraws independently. |
| Lose the builder and yard | Train a replacement builder and rebuild. Count pending work and pay ordinary costs. |
| An enemy moves or dies entirely in fog | The bot receives identical observations and makes identical decisions until new evidence appears. |

### Choosing a tech branch and adapting production

To leave scouting and unit control to the engine, set
[tech and production priorities in `ai.lua`](modding-roadmap.md#tech-choices-for-the-built-in-ai).

In a mod with the [Marines tech tree](modding-roadmap.md#changing-factory-rosters-during-a-match),
a variant of Raider could choose a doctrine using its route reports.
The original Breakwater match needs no tech tree. In the variant, call
`chooseTech(g, defenders)` from `plan` after `chooseRoute`. Set
`s.rethink = true` in `onTechChange` and `onCommandsChange` so Raider
revisits its plan on the next `onFrame` instead of waiting 15 ticks.

```lua
local function chooseTech(g, defenders)
  local tech = g:tech()
  local branch = "Marines"
  if tech.Marines and tech.Marines.active then
    if defenders == nil then return end  -- Keep scouting.
    branch = defenders > 0 and "Siege" or "Raiding"
  end
  local pick = tech[branch]
  if not pick or pick.active or pick.pending then return end
  for _, center in ipairs(g:mine(pick.at)) do
    if g:canIssue(center.id, pick.command) then
      return g:issue(center.id, pick.command)
    end
  end
end
```

When Raider needs reinforcements, `reinforce` checks every factory that
could train its preferred unit. If none offers the command, Raider tries
the next unit. If the factories are busy or funds are low, it waits.

```lua
local priorities = {
  { at = "WarFactory", command = "TrainSiegeTank" },
  { at = "WarFactory", command = "TrainScoutCar" },
  { at = "Barracks", command = "TrainMarine" },
}

local function reinforce(g)
  for _, order in ipairs(priorities) do
    local offered = false
    for _, b in ipairs(g:mine(order.at)) do
      local cmd = g:commands(b.id)[order.command]
      if cmd then
        offered = true
        if g:pending(cmd.target) > 0 then return end
        if b.idle and g:canIssue(b.id, order.command) then
          return g:issue(b.id, order.command)
        end
      end
    end
    if offered then return end
  end
end
```

| Change during play | Raider's response |
| --- | --- |
| The best known approach is defended | Choose Siege. Train Marines while looking for the arsenal plans. |
| Collect the plans with two War Factories and one heavy bay | Issue `TrainSiegeTank` only at the upgraded factory. A second pickup adds no duplicate order. |
| Lose the plans while Siege is active | Check the other producers. With scout cars still unavailable, fall back to Marines at the Barracks. |
| Scout a clear route and switch to Raiding | Stop requesting tanks and train scout cars. Let a queued tank finish and keep using tanks in the field. |

## Saves, replays and updates

Keep the existing game content checks. Exclude bot packages from the
match's game data digest so updating an unused bot leaves it unchanged.
Add a separate record to
[saves](../GeneralsMD/Code/GameEngine/Source/Common/System/SaveGame/GameState.cpp)
and [replays](../GeneralsMD/Code/GameEngine/Source/Common/Recorder.cpp)
for each bot slot, including in Vanilla. Record the bot ID, version, API,
digest of the complete package, faction, settings and seed. Either source
can supply the exact same package. If it is missing or changed, name the
required version and digest. Installing a newer bot alongside it must
leave the original match reproducible.

Keep persistent data in `s` as numbers, strings, booleans and plain
tables. Save it with pending commands, ordered events and the simulation
random state. On resume, restore that state without rerunning `onStart`.

## What to prove first

**December 2026.** Test the two manifests against sample game, faction
and map selections. Check that the lobby can explain an unsupported
faction, an unknown Reborn version or a missing command before it runs
any bot code.

**2027 priorities**

1. Give one bot a slot in vanilla Zero Hour. Move a unit, reject an order
   for an enemy unit and verify that a target disappears from the bot's
   view when it enters fog. The engine AI must leave that slot alone.
2. Run two independently installed bots in Vanilla, then in Reborn with
   compatible versions. Swap their starts and repeat with the same seed.
   Try an unsupported faction and a missing bot. The lobby should explain
   which slot needs attention before launch.
3. Run bundled Raider on Breakwater without `ai.lua` against an installed
   bot. Install a second copy of Raider and verify identical copies appear
   once while conflicting copies require a choice. Switch games and check
   that the bundled copy leaves the catalog.
4. Put Warden against Raider and swap their starts. Compare bot memory,
   orders, queues, credits and victory at the same tick in live play,
   replay and a resumed save.
5. In the [tech variant](#choosing-a-tech-branch-and-adapting-production),
   revoke the plans between submission and execution, then repeat just
   after the tank enters the queue. Verify that only the accepted tank
   costs credits and completes. Compare both runs with their replays and
   resumed saves.
