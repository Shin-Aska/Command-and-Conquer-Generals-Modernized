"""Read the isolated PTDogwod01 models and build two experimental crowns.

The UV rectangles, trunk joints and dimensions below belong to these two
dogwoods. This is a preview tool for a single tree type, not a general W3D
writer. No part of it is called from the game.
"""
from math import cos, sin, tau, dist, hypot
from random import Random
import struct


def chunks(data):
    """Bound each W3D child to its parent, ignoring the container flag."""
    pos = 0
    while pos < len(data):
        kind, size = struct.unpack_from("<II", data, pos)
        pos += 8
        end = pos + (size & 0x7fffffff)
        if end > len(data):
            raise ValueError("Truncated W3D chunk")
        yield kind, data[pos:end]
        pos = end


def model_data(data):
    # The optimized tree path draws the first submesh at its translated pivot.
    roots = list(chunks(data))
    mesh = dict(chunks(next(d for k, d in roots if k == 0)))
    name = mesh[0x1f][8:24].split(b"\0")[0]
    offset = (0, 0, 0)
    pivots = []
    for tag, node in roots:
        if tag == 0x100:
            for part, parent, *xyz in struct.iter_unpack("<16sIfff28x", dict(chunks(node))[0x102]):
                if parent < len(pivots):
                    xyz = [a + b for a, b in zip(xyz, pivots[parent])]
                pivots.append(xyz)
                if part.split(b"\0")[0] == name:
                    offset = xyz
    uv = dict(chunks(dict(chunks(mesh[0x38]))[0x48]))[0x4a]
    positions = list(struct.iter_unpack("<3f", mesh[2]))
    normals = list(struct.iter_unpack("<3f", mesh[3]))
    coords = list(struct.iter_unpack("<2f", uv))
    indices = [i for tri in struct.iter_unpack("<3I20x", mesh[0x20]) for i in tri]
    if not (len(positions) == len(normals) == len(coords) <= 65536 and indices
            and max(indices) < len(positions)):
        raise ValueError("Invalid tree geometry")
    vertices = []
    for pos, normal, st in zip(positions, normals, coords):
        vertices.extend(v + o for v, o in zip(pos, offset))
        vertices.extend((*normal, *st))
    result = dict(vertices=vertices, indices=indices)
    colours = dict(chunks(mesh[0x38])).get(0x3b)
    if colours and len(colours) == len(positions)*4:
        result["shade"] = list(colours[::4])  # The prototype bakes greyscale occlusion.
    return result


def unit(x, y, z):
    length = hypot(x, y, z)
    return x / length, y / length, z / length


def triangle(vertices, i, j, k, surface):
    """W3dTriStruct includes the face plane as well as the three indices."""
    x, y, z = vertices[i]
    u, v, w = (p-q for p, q in zip(vertices[j], vertices[i]))
    a, b, c = (p-q for p, q in zip(vertices[k], vertices[i]))
    nx, ny, nz = unit(v*c-w*b, w*a-u*c, u*b-v*a)
    return struct.pack("<4I4f", i, j, k, surface, nx, ny, nz, nx*x + ny*y + nz*z)


def chunk(tag, payload, container=False):
    return struct.pack("<II", tag, len(payload) | (0x80000000 if container else 0)) + payload


def encode(roots, mesh, material, stage, vertices, normals, uvs, triangles, colours):
    # Recompute W3dMeshHeader3 counts and bounds in mesh space, before the pivot.
    header = bytearray(mesh[0x1f])
    low = tuple(map(min, zip(*vertices)))
    high = tuple(map(max, zip(*vertices)))
    centre = tuple((a+b)*.5 for a, b in zip(low, high))
    radius = max(dist(p, centre) for p in vertices)
    struct.pack_into("<II", header, 40, len(triangles), len(vertices))
    struct.pack_into("<I", header, 68, 0x0b)  # Position, normal and vertex colour
    struct.pack_into("<10f", header, 76, *low, *high, *centre, radius)
    mesh[0x1f] = header
    mesh[2] = b"".join(struct.pack("<3f", *v) for v in vertices)
    mesh[3] = b"".join(struct.pack("<3f", *n) for n in normals)
    mesh[0x20] = b"".join(triangles)
    mesh[0x22] = b"".join(struct.pack("<I", i) for i in range(len(vertices)))
    stage[0x4a] = b"".join(struct.pack("<2f", *uv) for uv in uvs)
    material[0x3b] = b"".join(bytes((round(255*k),)*3 + (255,)) for k in colours)
    material[0x48] = b"".join(chunk(tag, data) for tag, data in stage.items())
    mesh[0x38] = b"".join(chunk(tag, material[tag], tag == 0x48) for tag in (0x39, 0x3a, 0x3b, 0x48))
    roots[0] = b"".join(chunk(tag, data, tag in (0x2a, 0x30, 0x38)) for tag, data in mesh.items())
    return b"".join(chunk(tag, data, True) for tag, data in roots.items())


# Count, distance from trunk, height and radius of each group of leaves.
TIERS = [(6, 8.2, 16.95, 5.3), (7, 9.45, 21.4, 5.15), (5, 7.15, 24.95, 5.25), (3, 3., 27.7, 4.3)]


def clusters(seed):
    rand = Random(seed).uniform
    for count, radius, height, size in TIERS:
        phase = rand(0, tau)
        for i in range(count):
            a = phase + tau*(i+rand(-.19, .19))/count
            r = radius*rand(.86, 1.11)
            z = height + rand(-1.6, 1.6)
            yield r*cos(a), r*sin(a), z, size*rand(.91, 1.1)


def leaf_cards(centre, patches, full, rng):
    """Spread progressively smaller leaf sprays over a flattened sphere."""
    x, y, z, radius = centre
    rand = rng.uniform
    phase = rand(0, tau)
    layers = [(2, .17, 1.43), (5, .46, .97)]
    if full:
        layers.append((14, .705, .43))
    for layer, (count, reach, size) in enumerate(layers):
        for i in range(count):
            # A golden-angle spiral avoids rows of parallel planes around the rim.
            a = phase + i*2.39996 + rand(-.23, .23) + layer*1.54
            t = (i+rand(.16, .84))*2/count-1
            d = reach*radius*rand(.87, 1.08)
            w = size*radius*rand(.85, 1.12)
            h = w*rand(1.02, 1.29)
            horizontal = (1-t*t)**.5
            origin = (x+d*horizontal*cos(a), y+d*horizontal*sin(a), z+.78*d*t)
            if layer == 0:
                tilt = rand(.24, .97)
                right = -sin(a), cos(a), rand(-.2, .2)
                up = -sin(tilt)*cos(a), -sin(tilt)*sin(a), cos(tilt)
            else:
                tilt = rand(-1.25, 1.25)
                right = (-sin(a)*cos(tilt)-t*cos(a)*sin(tilt),
                         cos(a)*cos(tilt)-t*sin(a)*sin(tilt), horizontal*sin(tilt))
                up = (horizontal*cos(a), horizontal*sin(a), t)
            u0, v0, u1, v1 = rng.choice(patches)
            if rng.getrandbits(1):
                u0, u1 = u1, u0
            shade = rand(.94, 1.04)
            card = []
            for s, q in ((-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5)):
                p = tuple(v+s*w*across+q*h*along for v, across, along in zip(origin, right, up))
                px, py, pz = p
                # Blend the local cluster normal with the overall crown and skylight.
                normal = unit(px-x+.18*px, py-y+.18*py, 1.4*(pz-z)+.19*(pz-17)+3.45)
                exposure = .93 + .19*(pz-z)/radius + .02*(hypot(px, py)-7)
                uv = (u0 if s < 0 else u1, v0 if q < 0 else v1)
                card.append((p, normal, uv, min(1, max(.6, exposure*shade))))
            yield card


def build_canopy(model, *, full, seed=472):
    roots = dict(chunks(model))
    mesh = dict(chunks(roots[0]))
    material = dict(chunks(mesh[0x38]))
    stage = dict(chunks(material[0x48]))
    vertices = list(struct.iter_unpack("<3f", mesh[2]))
    normals = list(struct.iter_unpack("<3f", mesh[3]))
    uvs = list(struct.iter_unpack("<2f", stage[0x4a]))
    if (len(vertices), len(mesh[0x20])//32) not in ((52, 32), (90, 56)) or b"PTDOGWOD01\0" not in mesh[0x1f]:
        raise ValueError("Expected the original or HD PTDogwod01 mesh")
    hd = len(vertices) == 90
    # The sheets put bark on opposite sides. Inset the small sheet to keep bark
    # from bleeding onto the edges of the new cards with texture filtering.
    if hd:
        patches = [(u, v, u+108/256, v+124/256) for u in (34/256, 146/256) for v in (2/256, 130/256)]
        base, bark = (.55, -.1, 8.7), (.013, .10)
    else:
        patches = [(1.5/64, 1.5/64, 51/64, 62.5/64)]
        base, bark = (-.55, -.8, 9.4), (.865, .975)
    # Keep the trunk intact. Tuck the large original cards into the shaded interior.
    colours = [1.0]*len(vertices)
    for i, (x, y, z) in enumerate(vertices):
        u = uvs[i][0]
        if (hd and u > .12) or (not hd and u < .84):
            vertices[i] = (x*.47, y*.47, 20+(z-20)*.55)
            normals[i] = unit(x, y, z-12)
            colours[i] = .65
    faces = struct.iter_unpack("<4I16x", mesh[0x20])
    triangles = [triangle(vertices, *face) for face in faces]
    surface = struct.unpack_from("<I", mesh[0x20], 12)[0]

    def add_quad(corners):
        first = len(vertices)
        for p, normal, uv, exposure in corners:
            vertices.append(p)
            normals.append(normal)
            uvs.append(uv)
            colours.append(exposure)
        triangles.append(triangle(vertices, first, first+1, first+2, surface))
        triangles.append(triangle(vertices, first, first+2, first+3, surface))

    groups = list(clusters(seed))
    for x, y, z, _ in groups[:TIERS[0][0]]:
        # Cross two tapered bark strips to support each low branch from any side.
        tip = (x, y, z)
        for dx, dy, dz in ((-y/9, x/9, 0), (.5*x/9, .5*y/9, -1)):
            limb = []
            for s, (cx, cy, cz), width, v in ((-1, base, .30, .28), (1, base, .30, .28),
                                               (1, tip, .095, .68), (-1, tip, .095, .68)):
                p = (cx+s*dx*width, cy+s*dy*width, cz+s*dz*width)
                limb.append((p, unit(dx*s, dy*s, .38), (bark[int(s > 0)], v), .84))
            add_quad(limb)
    for k, group in enumerate(groups):
        # Independent streams keep every inner card fixed across detail levels.
        for card in leaf_cards(group, patches, full, Random(seed+631*k)):
            add_quad(card)
    return encode(roots, mesh, material, stage, vertices, normals, uvs, triangles, colours)
