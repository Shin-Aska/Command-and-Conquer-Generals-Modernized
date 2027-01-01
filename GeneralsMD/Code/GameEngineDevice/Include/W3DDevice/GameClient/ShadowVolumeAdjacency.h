#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace ShadowVolumeAdjacency {

// Group the three directed edges of each welded triangle by their undirected
// endpoints. This replaces the search over every other face of the mesh.
template<class Neighbor, class ReadFace, class Dot>
void build(Neighbor *neighbors, int count, ReadFace readFace, Dot dot)
{
    if (count <= 0) return;
    struct Edge {
        int face;
        short lo, hi, opposite;
        bool forward, wrap;
    };
    std::vector<Edge> edges;
    edges.reserve(size_t(count) * 3);
    for (int i = 0; i < count; ++i) {
        Neighbor &n = neighbors[i];
        n.myIndex = i;
        for (auto &entry : n.neighbor) {
            entry = {};
            entry.neighborIndex = -1;
        }

        short v[3];
        readFace(i, v);
        if (v[0] == v[1] || v[1] == v[2] || v[2] == v[0]) continue;
        for (int j = 0; j < 3; ++j) {
            const short a = v[j], b = v[(j + 1) % 3];
            edges.push_back({i, a < b ? a : b, a < b ? b : a, v[(j + 2) % 3], a < b, j == 2});
        }
    }
    std::sort(edges.begin(), edges.end(), [](const Edge &a, const Edge &b) {
        if (a.lo != b.lo) return a.lo < b.lo;
        if (a.hi != b.hi) return a.hi < b.hi;
        return a.face < b.face;
    });

    // Keep the old traversal order (ascending face number) and store each
    // pair in the order its endpoints appear in this face's vertex array.
    const auto link = [&](const Edge &edge, int other) {
        auto &slots = neighbors[edge.face].neighbor;
        int pos = 0;
        while (pos < 2 && slots[pos].neighborIndex != -1 && slots[pos].neighborIndex < other) ++pos;
        for (int k = 2; k > pos; --k) slots[k] = slots[k - 1];
        slots[pos].neighborIndex = other;
        slots[pos].neighborEdgeIndex[0] = edge.forward != edge.wrap ? edge.lo : edge.hi;
        slots[pos].neighborEdgeIndex[1] = edge.forward != edge.wrap ? edge.hi : edge.lo;
    };
    for (size_t i = 0; i < edges.size(); ++i) {
        const Edge &a = edges[i];
        if (a.face < 0) continue;
        // A manifold edge has just one other face. Bound the search for
        // overlapping shells and keep unmatched edges open. Every link must
        // be reciprocal for the silhouette pass, even on non-manifold art.
        for (size_t j = i + 1; j < edges.size() && j - i <= 32; ++j) {
            Edge &b = edges[j];
            if (a.lo != b.lo || a.hi != b.hi) break;
            if (b.face < 0 || a.forward == b.forward || a.opposite == b.opposite) continue;
            if (std::fabs(dot(a.face, b.face) + 1.0f) <= 0.01f) continue;
            link(a, b.face);
            link(b, a.face);
            b.face = -1;
            break;
        }
    }
}

// Share a point and its extrusion across every incident silhouette edge.
// Vertex IDs stay 16-bit even when the volume needs more than 65535 indices.
struct Extrusion {
    std::vector<int> remap;
    std::vector<short> origins;
    std::vector<unsigned short> indices;

    bool build(const std::vector<short> &edges, int vertexCount)
    {
        remap.clear();
        origins.clear();
        indices.clear();
        if (vertexCount < 0 || vertexCount > 32768 || edges.size() % 2 ||
            edges.size() > indices.max_size() / 3) return false;
        if (edges.empty()) return true;
        for (short v : edges)
            if (v < 0 || v >= vertexCount) return false;

        remap.assign(vertexCount, -1);
        indices.reserve(edges.size() * 3);
        const auto point = [&](short v) {
            if (remap[v] < 0) {
                remap[v] = int(origins.size()) * 2;
                origins.push_back(v);
            }
            return static_cast<unsigned short>(remap[v]);
        };
        for (size_t i = 0; i < edges.size(); i += 2) {
            const auto a = point(edges[i]);
            const auto b = point(edges[i + 1]);
            const auto aFar = static_cast<unsigned short>(a + 1);
            const auto bFar = static_cast<unsigned short>(b + 1);
            indices.insert(indices.end(), {a, aFar, b, b, aFar, bFar});
        }
        return true;
    }
};

} // namespace ShadowVolumeAdjacency
