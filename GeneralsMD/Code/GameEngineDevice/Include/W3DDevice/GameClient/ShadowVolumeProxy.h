// A stencil caster is built once per mesh. Keep its vertices attached to actual
// source vertices so the same topology can follow a moving skeleton.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ShadowVolumeProxy {

// Three exposed edges per triangle, six indices per extruded edge. Even a
// completely disconnected mesh fits one legacy 65,504-index static slot.
constexpr int MaxTriangles = 3600;

// Keep the original face order and first vertex at each position for legacy
// meshes. A seam may use a later copy with different skin weights, so even a
// first copy that no triangle references must participate in the weld.
template<class Vertex, class Triangle>
bool weld(const Vertex *vertices, int vertexCount, const Triangle *triangles, int triangleCount,
    std::vector<int> &sourceIndices, std::vector<Triangle> &faces)
{
    sourceIndices.clear();
    faces.clear();
    if (!vertices || !triangles || vertexCount < 1 || triangleCount < 1) return false;

    std::map<std::array<float, 3>, int> positions;
    std::vector<int> remap(vertexCount, -1);
    for (int i = 0; i < vertexCount; ++i) {
        const Vertex &v = vertices[i];
        if (!std::isfinite(v.X) || !std::isfinite(v.Y) || !std::isfinite(v.Z)) continue;
        const auto entry = positions.emplace(std::array<float, 3>{v.X, v.Y, v.Z}, int(sourceIndices.size()));
        if (entry.second) sourceIndices.push_back(i);
        remap[i] = entry.first->second;
    }

    const auto valid = [&](int index) { return index >= 0 && index < vertexCount && remap[index] >= 0; };
    faces.reserve(triangleCount);
    for (int t = 0; t < triangleCount; ++t) {
        const Triangle &f = triangles[t];
        if (!valid(f.I) || !valid(f.J) || !valid(f.K)) {
            sourceIndices.clear();
            faces.clear();
            return false;
        }
        faces.push_back(Triangle{remap[f.I], remap[f.J], remap[f.K]});
    }
    return true;
}

template<class Vertex, class Triangle>
bool simplify(const Vertex *vertices, int vertexCount, const Triangle *triangles, int triangleCount,
    std::vector<int> &sourceIndices, std::vector<Triangle> &faces, const unsigned short *boneLinks = nullptr)
{
    sourceIndices.clear();
    faces.clear();
    if (!vertices || !triangles || vertexCount < 3 || triangleCount < 1) return false;

    std::vector<int> cellFor(vertexCount, -1);
    for (int t = 0; t < triangleCount; ++t) {
        const Triangle &f = triangles[t];
        for (int v : {f.I, f.J, f.K}) {
            if (v < 0 || v >= vertexCount) return false;
            cellFor[v] = 0;
        }
    }

    // Normalize each axis independently so a thin wing retains both surfaces.
    // Unreferenced vertices must not stretch the grid.
    const double inf = std::numeric_limits<double>::infinity();
    double low[] = {inf, inf, inf}, high[] = {-inf, -inf, -inf};
    for (int v = 0; v < vertexCount; ++v) {
        if (cellFor[v] < 0) continue;
        const double p[] = {vertices[v].X, vertices[v].Y, vertices[v].Z};
        for (int a = 0; a < 3; ++a) {
            if (!std::isfinite(p[a])) return false;
            low[a] = (std::min)(low[a], p[a]);
            high[a] = (std::max)(high[a], p[a]);
        }
    }

    const auto normal = [vertices](int i, int j, int k) {
        const Vertex &a = vertices[i], &b = vertices[j], &c = vertices[k];
        const double x = double(b.X) - a.X, y = double(b.Y) - a.Y, z = double(b.Z) - a.Z;
        const double u = double(c.X) - a.X, v = double(c.Y) - a.Y, w = double(c.Z) - a.Z;
        return std::array<double, 3>{y*w - z*v, z*u - x*w, x*v - y*u};
    };

    struct Cell {
        double distanceSquared = 1.0; // furthest possible point is 0.75
        int source = -1, local = -1;
    };
    std::unordered_set<std::uint64_t> emitted;
    emitted.reserve(MaxTriangles);
    for (int steps : {40, 32, 24, 20, 16, 12, 8, 6, 4, 3, 2, 1}) {
        const int side = steps + 1;
        std::vector<Cell> cells(boneLinks ? 0 : side * side * side);
        std::unordered_map<std::uint64_t, int> boneCells;
        double scale[3];
        for (int a = 0; a < 3; ++a)
            scale[a] = high[a] == low[a] ? 0.0 : steps / (high[a] - low[a]);
        for (int v = 0; v < vertexCount; ++v) {
            if (cellFor[v] < 0) continue;
            const double p[] = {vertices[v].X, vertices[v].Y, vertices[v].Z};
            int id = 0;
            double distanceSquared = 0.0;
            for (int a = 0; a < 3; ++a) {
                const double x = (p[a] - low[a]) * scale[a];
                const int nearest = int(x + 0.5);
                id = id * side + nearest;
                distanceSquared += (x - nearest) * (x - nearest);
            }
            if (boneLinks) {
                // Skin positions are bone-local. Store only occupied pairs so a
                // large bone ID never requires an additional dense 3D grid.
                const auto key = (std::uint64_t(id) << 16) | boneLinks[v];
                const auto entry = boneCells.emplace(key, int(cells.size()));
                if (entry.second) cells.emplace_back();
                id = entry.first->second;
            }
            cellFor[v] = id;
            if (distanceSquared < cells[id].distanceSquared)
                cells[id] = {distanceSquared, v, -1};
        }

        // Emit in input order. Rotate the key to filter duplicate faces while
        // retaining the two windings of deliberately double-sided geometry.
        emitted.clear();
        const auto compact = [&](int id) {
            Cell &cell = cells[id];
            if (cell.local < 0) {
                cell.local = int(sourceIndices.size());
                sourceIndices.push_back(cell.source);
            }
            return cell.local;
        };
        for (int t = 0; t < triangleCount; ++t) {
            const Triangle &f = triangles[t];
            int i = cellFor[f.I], j = cellFor[f.J], k = cellFor[f.K];
            if (i == j || j == k || i == k) continue;
            // Across a joint the positions only share a coordinate system
            // after posing. Retain the authored winding of these faces.
            if (!boneLinks || (boneLinks[f.I] == boneLinks[f.J] && boneLinks[f.I] == boneLinks[f.K])) {
                const auto before = normal(f.I, f.J, f.K);
                const auto after = normal(cells[i].source, cells[j].source, cells[k].source);
                const double dot = before[0]*after[0] + before[1]*after[1] + before[2]*after[2];
                if (dot == 0.0) continue;
                if (dot < 0.0) std::swap(j, k);
            }
            if (j < i && j < k) { std::swap(i, j); std::swap(j, k); }
            else if (k < i) { std::swap(i, k); std::swap(j, k); }
            // Compact first so a key fits in 64 bits regardless of how many
            // (grid cell, bone) pairs the original mesh occupied.
            i = compact(i);
            j = compact(j);
            k = compact(k);
            constexpr std::uint64_t base = 3 * (MaxTriangles + 1);
            if (!emitted.insert((i * base + j) * base + k).second) continue;
            if (emitted.size() > MaxTriangles) break;
            faces.push_back(Triangle{i, j, k});
        }
        if (!faces.empty() && emitted.size() <= MaxTriangles) return true;
        faces.clear();
        sourceIndices.clear();
    }
    return false;
}

} // namespace ShadowVolumeProxy
