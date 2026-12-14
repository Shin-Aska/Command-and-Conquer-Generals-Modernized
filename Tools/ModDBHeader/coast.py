"""Generate the private Generals Modernized photo map with the engine's CkMp writer."""

from math import cos, exp, radians, sin
from pathlib import Path
import random
import struct
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "GeneralsMD/Code/Tools/cloud_preview"))
from generate_map import MapWriter, write_sides, write_waypoint


SIZE, BORDER = 224, 20
SEA = 35
WIDTH = SIZE + 2 * BORDER
SHEETS = (("SandLargeType3Light", 6), ("SandMediumType7Grassy", 4),
          ("GrassMediumType19", 4), ("GrassMediumType14", 4),
          ("DirtMediumType3", 4), ("CliffMediumType12", 4), ("SandType3wet", 2))


def shore(y):
    return (914 + .55 * (y - 800) + 16 * sin(y / 49) + 7 * cos(y / 18)
            - 65 * exp(-((y - 655) / 88) ** 2) - 105 * exp(-((y - 1270) / 88) ** 2))


def terrain(x, y):
    # The sea bed slopes up to a strip of sand, a grass shelf, then wooded hills.
    noise = sin(x / 16 + y / 41) + sin(y / 22 - x / 26) + .5 * cos((y + x) / 8)
    d = x - shore(y) + 2 * noise
    if y < 440:
        return 88, 2
    if y < 580:
        d = max(d, 520 - y)
    # Distant headlands behind the fleet.
    ridge = y - 2090 + sin(x / 185) * 110 + 58 * cos(x / 50) + 4 * noise
    d = max(d, ridge)
    z = SEA + min(17, max(-30, .34 * d)) + noise * .6
    if d > 205 or ridge > 15:
        hill = max(0, min(1, max((d - 205) / 170, (ridge - 15) / 150)))
        hill *= max(0, min(1, (y - 830) / 220))
        z += hill * (31 + 14 * sin(y / 77) + 13 * cos(x / 57) + 2 * noise)
    if d < 4:
        tile = 6
    elif d < 23 + 3 * noise:
        tile = 0
    elif d < 45 + 5 * noise:
        tile = 1
    elif z > 68 and noise < .4:
        tile = 5
    elif abs(d - 96 - 16 * sin(y / 55)) < 12 + 5 * noise:
        tile = 4
    else:
        tile = 2 if noise + cos(x / 42) > 0 else 3
    return max(1, min(254, round(z / .625))), tile


def write_ground(w):
    points = [terrain((x - BORDER) * 10, (y - BORDER) * 10)
              for y in range(WIDTH) for x in range(WIDTH)]
    area = len(points)
    with w.chunk("HeightMapData", 4):
        for n in (WIDTH, WIDTH, BORDER, 1, SIZE, SIZE, area):
            w.integer(n)
        w.body.extend(z for z, _ in points)

    # One texture per vertex. Interpolate over the crossing cells with the
    # two edge/diagonal layers supported by WorldHeightMap (v6).
    first = []
    total = 0
    for _, width in SHEETS:
        first.append(total)
        total += width ** 2
    shapes = {1: (3, 1), 2: (2, 1), 4: (2, 0), 8: (3, 0),
              6: (0, 0), 9: (0, 1), 12: (1, 0), 3: (1, 1)}
    blends = {}
    layers = [[], [], []]
    for i, (_, base) in enumerate(points):
        y, x = divmod(i, WIDTH)

        def tile(t):
            width = SHEETS[t][1]
            index = first[t] + x // 2 % width + width * (y // 2 % width)
            return 4 * index + x % 2 + 2 * (y % 2)

        corners = [base] * 4
        if x + 1 < WIDTH and y + 1 < WIDTH:
            corners = [points[j][1] for j in (i, i+1, i+WIDTH+1, i+WIDTH)]
        base = max(corners, key=corners.count)
        cell = [tile(base)]
        for t in dict.fromkeys(corners):
            if t == base or len(cell) == 3:
                continue
            mask = sum(1 << k for k, c in enumerate(corners) if c == t)
            # Opposite corners require two separate diagonals.
            for m in ((1, 4) if mask == 5 else (2, 8) if mask == 10 else (mask,)):
                axis, invert = shapes[m]
                flags = bytes([int(k == axis) for k in range(4)] + [invert, 0])
                cell.append(blends.setdefault((tile(t), flags), len(blends) + 1))
        for layer, value in zip(layers, cell + [0, 0]):
            layer.append(value)
    with w.chunk("BlendTileData", 6):
        w.integer(area)
        for layer in layers:
            w.body.extend(struct.pack(f"<{area}h", *layer))
        w.body.extend(bytes(2 * area))
        for n in (total, len(blends) + 1, 1, len(SHEETS)):
            w.integer(n)
        for start, (name, width) in zip(first, SHEETS):
            for n in (start, width ** 2, width, 0):
                w.integer(n)
            w.ascii(name)
        w.integer(0)
        w.integer(0)
        for tile_index, flags in blends:
            w.body.extend(struct.pack("<i6sii", tile_index, flags, -1, 0x7ADA0000))


def actors(w):
    rng = random.Random(641)
    serial = 0

    def put(name, x, y, angle, player=0, lift=0):
        nonlocal serial
        serial += 1
        with w.chunk("Object", 3):
            for value in (x, y, lift, radians(angle)):
                w.real(value)
            w.integer(1 if player else 0)
            w.ascii(name)
            w.dictionary({"originalOwner": f"StartOwner:{player}" if player else "team",
                          "uniqueID": f"Coast{serial}", "objectInitialHealth": 100,
                          "objectEnabled": True, "objectPowered": True, "objectIndestructible": True,
                          "objectRecruitableAI": False, "objectSelectable": True})

    # Both starts are on dry ground behind the camera.
    write_waypoint(w, 1, 280, 220)
    write_waypoint(w, 2, 1810, 220)
    put("AmericaAircraftCarrier", 743, 1340, -24, 1, 30)
    put("AmericaVehicleBattleShipReal", 826, 934, 22, 1, 30)
    put("AmericaVehicleBattleShipReal", 1015, 1455, -42, 1, 30)

    for x, y, angle in [(1040, 900, 156), (1100, 980, 174), (1150, 1080, 189)]:
        put("ChinaVehicleInfernoCannon", x, y, angle, 2)
    for x, y, angle in [(1065, 775, 152), (1130, 835, 142), (1200, 900, 156)]:
        put("Tank_ChinaTankEmperor", x, y, angle, 2)
    for x, y in [(988, 791), (1090, 883), (1170, 952)]:
        for rank in range(2):
            for column in range(4):
                put("ChinaInfantryRedguard", x + rank * 12 + 5 * column + rng.uniform(-2, 2),
                    y + column * 11 - 5 * rank + rng.uniform(-2, 2), rng.randrange(134, 174), 2)
    for x, y, angle in [(968, 798, 70), (979, 820, 53), (994, 839, 48),
                        (1022, 915, 63), (1076, 1004, 58), (1127, 1091, 56)]:
        put("SandBagWall01", x, y, angle)

    palms = ("TreePalm1", "TreePalm2", "TreePalm03", "TreePalm04", "TreePalm2short")
    canopy = ("TreePalm1", "TreePalm2short", "TreeBamboo02", "TreeBamboo03",
              "TreeOak01", "TreeBonsai01", "TreeOak05", "TreeBonsai02", "TreeWillow01")
    brush = ("Bush02", "Bush03", "Bush04", "Bush06", "Bush09", "Bush11")
    rocks = ("RockClusterSmall01", "RockClusterMedium01")
    for y in range(741, 1610, 19):
        for _ in range(5):
            yy = y + rng.uniform(-12, 12)
            x = shore(yy) + rng.uniform(190, 350)
            if yy < 1070 and x < 1160 + (yy - 700) * .51:
                continue
            put(rng.choice(canopy), x, yy, rng.randrange(360))
            put(rng.choice(brush), x + 6, yy - 4, rng.randrange(360))
    for cy in (679, 790, 853, 955, 1140, 1245, 1330, 1510):
        for _ in range(8):
            y = cy + rng.uniform(-24, 24)
            x = shore(y) + rng.uniform(-5, 42)
            put(rng.choice(rocks if x < shore(y) + 15 else brush), x, y, rng.randrange(360))
    for x, y in [(828, 663), (839, 656), (1178, 739), (1198, 772),
                 (1187, 1070), (1220, 1180), (1155, 1250), (1190, 1340)]:
        put(rng.choice(palms), x, y, rng.randrange(360))
    for x, y in [(871, 698), (913, 750), (944, 788), (947, 813), (990, 869),
                 (1048, 944), (1142, 1110), (1225, 946), (1181, 785), (1130, 692),
                 (1025, 637), (968, 653), (913, 634), (1090, 597), (1094, 667)]:
        for _ in range(9):
            put(rng.choice(brush + ("RockClusterSmall01",)), x + rng.gauss(0, 12), y + rng.gauss(0, 12),
                rng.randrange(360))
    for _ in range(1250):
        x, y = rng.uniform(120, 1810), rng.uniform(1910, 2215)
        if terrain(x, y)[0] > 70:
            put(rng.choice(canopy), x, y, rng.randrange(360))


def make_map():
    w = MapWriter()
    write_ground(w)
    with w.chunk("WorldInfo", 1):
        w.dictionary({"weather": 0, "compression": 0})
    write_sides(w)
    with w.chunk("ObjectsList", 3):
        actors(w)
    with w.chunk("PolygonTriggers", 4):
        w.integer(1)
        w.ascii("Bay")
        w.ascii("Water")
        w.integer(1)
        w.body.extend(bytes((1, 0)))
        w.integer(0)
        w.integer(4)
        for x, y in [(-150, -150), (2390, -150), (2390, 2390), (-150, 2390)]:
            for value in (x, y, SEA):
                w.integer(value)
    with w.chunk("GlobalLighting", 3):
        w.integer(2)
        for _ in range(4):
            for ambient in [(.31, .37, .45), (.49, .51, .55)]:
                for value in (*ambient, 1.05, .84, .56, .82, .45, -.66):
                    w.real(value)
            for _ in range(4):
                for value in (0,) * 8 + (-1,):
                    w.real(value)
    with w.chunk("WaypointsList", 1):
        w.integer(0)
    return w.finish()
