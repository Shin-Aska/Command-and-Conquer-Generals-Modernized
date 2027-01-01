#!/usr/bin/env python3
"""Export a local terrain and tree fixture from installed BIG files.

The preview also works without a fixture. Keep exports local, as they include
the map's texture quadrants. The game, profiles and archives are never written.
"""
import argparse
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "Tools" / "RandomMapLab"))
from mapstyle import StyleMap, bigfile, load_bytes  # noqa: E402


class Terrain(StyleMap):
    def _read_lighting(self, reader, version):
        # Keep the two terrain fill lights as well as the main light returned
        # by StyleMap. They follow both object fill lights in version 3.
        start = reader.pos
        light = super()._read_lighting(reader, version)
        end = reader.pos
        main = light["terrain"]
        self.sun = main["ambient"] + main["diffuse"] + main["direction"]
        if version >= 3:
            reader.pos = start
            hour = reader.read_int()
            reader.pos += ((hour-1)*6+4)*36
            for _ in range(2):
                reader.pos += 12
                self.sun.extend(reader.read_real() for _ in range(6))
            reader.pos = end
        else:
            self.sun.extend([0.]*12)
        return light

    def _read_tiles(self, r, version):
        if version != 8:
            raise ValueError("The preview expects version 8 blend tiles")
        start = r.pos
        super()._read_tiles(r, version)
        end = r.pos
        cells = self.width * self.height
        if cells != len(self.tiles) or cells != len(self.heights):
            raise ValueError("Inconsistent terrain dimensions")
        self.paint = struct.unpack_from(f"<{3*cells}H", r.data, start + 4 + 2*cells)
        row = (self.width + 7) // 8
        blends = struct.unpack_from("<I", r.data, start + 8 + 8*cells + row*self.height)[0]
        r.pos = end
        r.read_int()
        for _ in range(r.read_int()):
            r.pos += 12
            r.read_ascii()
        self.masks = [(0, 0)]
        for _ in range(1, blends):
            # SW, SE, NE, NW and diagonal, as in the Win32 vegetation preview.
            tile, h, v, right, left, flags, wide = struct.unpack_from("<I6B", r.data, r.pos)
            r.pos += 18
            inv = flags & 1
            mask = 0
            if h:
                mask = 9 if inv else 6
            if v:
                mask = 3 if inv else 12
            if right:
                mask = (7 if wide else 2) if inv else (14 if wide else 4)
            if left:
                mask = (11 if wide else 1) if inv else (13 if wide else 8)
            flip = (right and not inv) or (left and inv) or ((h or v) and flags & 2)
            self.masks.append((tile, mask | (16 if flip else 0)))


def archive(folder, name):
    return next((p for p in folder.iterdir() if p.name.lower() == name.lower()), None)


def materials(folders):
    textures = {}
    names = {}
    for folder in folders:
        for filename in ("ini.big", "inizh.big", "terrain.big", "terrainzh.big"):
            path = archive(folder, filename)
            if not path:
                continue
            with path.open("rb") as f:
                for key, offset, size in list(bigfile._read_index(f)):
                    key = key.replace("\\", "/").lower()
                    if key.startswith("art/terrain/"):
                        textures[key.split("/")[-1]] = path, offset, size
                    if key == "data/ini/terrain.ini":
                        f.seek(offset)
                        current = None
                        for line in f.read(size).decode("latin-1").splitlines():
                            fields = line.split(";")[0].lower().replace("=", " ").split()
                            if len(fields) >= 2 and fields[0] == "terrain":
                                current = fields[1]
                            elif current and len(fields) >= 2 and fields[0] == "texture":
                                names[current] = fields[1]
    return {name: textures[file] for name, file in names.items() if file in textures}


def quadrants(source, count):
    path, offset, size = source
    with path.open("rb") as f:
        f.seek(offset)
        data = f.read(size)
    w, h, bits, flags = struct.unpack_from("<HHBB", data, 12)
    stride, start = bits // 8, 18 + data[0]
    if (data[2] != 2 or bits not in (24, 32) or w != h or w*w != count*4096
            or w % 64 or start+w*h*stride > len(data)):
        raise ValueError(f"Unsupported terrain TGA at {path} {offset}")
    for q in range(count*4):
        x0 = q//4 % (w//64)*64 + (q & 1)*32
        y0 = q//4 // (w//64)*64 + ((q >> 1) & 1)*32
        out = bytearray()
        for y in range(y0, y0+32):
            row = h-y-1 if flags & 32 else y
            for x in range(x0, x0+32):
                col = w-x-1 if flags & 16 else x
                pos = start+(row*w+col)*stride
                b, g, r = data[pos:pos+3]
                out.extend((r, g, b))
        yield out


def export(root, base, name, output):
    path = archive(root, "mapszh.big")
    if not path:
        raise ValueError("Choose the Zero Hour directory containing MapsZH.big")
    m = Terrain(load_bytes(path, f"maps/{name}/{name}.map"))
    art = materials(([base] if base.is_dir() else []) + [root])
    total = max(i+n for _, i, n in m.texture_classes)*4
    tiles = [None]*total
    for material, start, count in m.texture_classes:
        if material.lower() not in art:
            raise ValueError(f"Can't find {material}. Supply --base with the Generals data directory.")
        for i, pixels in enumerate(quadrants(art[material.lower()], count)):
            tiles[4*start+i] = struct.pack("<48s", material.encode("ascii")) + pixels
    w, h = m.width, m.height
    canopy = bytearray(w*h)
    trees = []
    for obj, cx, cy in m.objects:
        if obj.lower().startswith("tree"):
            # Keep the actual map anchors. Geometry is generated by the preview.
            kind = obj.lower()
            species = (2 if "palm" in kind else 1 if "maple" in kind else
                       3 if any(k in kind for k in ("pine", "fir", "conifer")) else 0)
            if 0 <= cx + m.border < w-1 and 0 <= cy + m.border < h-1:
                trees.append((cx*10, cy*10, species, int("short" in kind)))
            x, y = int(cx)+m.border, int(cy)+m.border
            for j in range(max(0, y-2), min(h, y+3)):
                for i in range(max(0, x-2), min(w, x+3)):
                    if (i-x)**2 + (j-y)**2 <= 5:
                        canopy[j*w+i] = min(3, canopy[j*w+i]+1)
    x, y = m.starts[0] if m.starts else (m.playable_x/2, m.playable_y/2)
    data = bytearray(struct.pack("<4s4I2f48s", b"VGP1", w, h, m.border, total, x*10, y*10, name.encode()))
    for tile in tiles:
        if tile is None:
            raise ValueError("Unexpected gap in the terrain tile table")
        data += tile
    bits, row = m.cliff_bits
    water = bytearray((w*h+7)//8)
    for idx, ground in enumerate(m.tiles):
        a, u = m.masks[m.paint[idx]]
        b, v = m.masks[m.paint[w*h+idx]]
        j, i = divmod(idx, w)
        cliff = bool(bits[j*row+i//8] & (1 << (i % 8)))
        blocked = bool(m.paint[2*w*h+idx] or cliff)
        for area, z in m.water_areas:
            if m.heights[idx]*.625 > z:
                continue
            x, y = i+.5-m.border, j+.5-m.border
            inside = False
            for k, (ax, ay) in enumerate(area):
                bx, by = area[k-1]
                if (ay > y) != (by > y) and x < (bx-ax)*(y-ay)/(by-ay)+ax:
                    inside = not inside
            blocked |= inside
            if inside:
                water[idx//8] |= 1 << (idx % 8)
        data += struct.pack("<3H4B", ground, a if u & 15 else ground, b if v & 15 else ground,
                            u, v, m.heights[idx], canopy[idx] | (4 if blocked else 0) | (8 if cliff else 0))
    # The optional trailer preserves the grass-only executable's exact input.
    data += struct.pack("<4sI", b"VGT1", len(trees))
    for tree in trees:
        data += struct.pack("<ffBB", *tree)
    data += water
    # Optional, after VGT1 so older previews can read the same fixtures.
    if m.lighting:
        data += struct.pack("<4s21f", b"VGL1", *m.sun)
    with output.open("xb") as f:
        f.write(data)
    print(f"{name} • {w} × {h} cells • {total} texture quadrants • {len(trees)} trees • {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="Zero Hour data directory")
    parser.add_argument("output", type=Path, help="new .vgp file")
    parser.add_argument("--map", default="Green Pastures", help="stock Zero Hour skirmish map")
    parser.add_argument("--base", type=Path, help="Generals data directory (default ROOT/ZH_Generals)")
    args = parser.parse_args()
    try:
        export(args.root, args.base or args.root / "ZH_Generals", args.map, args.output)
    except (OSError, ValueError, IndexError, struct.error) as error:
        parser.error(str(error))
