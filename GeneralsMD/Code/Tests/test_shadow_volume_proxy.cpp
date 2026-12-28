#include "test_harness.h"
#include "W3DDevice/GameClient/ShadowVolumeAdjacency.h"
#include "W3DDevice/GameClient/ShadowVolumeProxy.h"

namespace {

struct Vertex { float X, Y, Z; };
struct Face { int I, J, K; };

struct Proxy {
    std::vector<int> source;
    std::vector<Face> faces;
    bool build(const std::vector<Vertex> &v, const std::vector<Face> &f)
    {
        return ShadowVolumeProxy::simplify(v.data(), int(v.size()), f.data(), int(f.size()), source, faces);
    }
};

} // namespace

TEST(shadow_volume_weld_preserves_first_source_face_order_and_degenerates)
{
    const std::vector<Vertex> vertices = {
        {0, 0, 0}, {1, 0, 0}, {-0.0f, 0, 0}, {0, 1, 0}, {1, 0, 0},
        {std::numeric_limits<float>::infinity(), 0, 0}
    };
    std::vector<Face> input = {{4, 2, 3}, {3, 2, 1}, {2, 1, 4}, {4, 2, 3}};
    Proxy proxy;
    const auto weld = [&] {
        return ShadowVolumeProxy::weld(vertices.data(), int(vertices.size()), input.data(),
            int(input.size()), proxy.source, proxy.faces);
    };
    CHECK(weld());
    CHECK(proxy.source == std::vector<int>({0, 1, 3}));
    CHECK_EQ(proxy.faces.size(), input.size());
    const Face expected[] = {{1, 0, 2}, {2, 0, 1}, {0, 1, 1}, {1, 0, 2}};
    for (size_t i = 0; i < input.size(); ++i) {
        const auto &f = proxy.faces.at(i);
        CHECK(f.I == expected[i].I && f.J == expected[i].J && f.K == expected[i].K);
    }
    for (int bad : {-1, 5, 6}) {
        input.back().K = bad;
        CHECK(!weld());
        CHECK(proxy.source.empty() && proxy.faces.empty());
    }
}

TEST(shadow_volume_weld_keeps_full_legacy_geometry_at_old_limits)
{
    std::vector<Vertex> vertices;
    std::vector<Face> input;
    for (int i = 0; i < 16384; ++i) vertices.push_back({float(i), float(i % 2), 0});
    for (int t = 0; t < 21845; ++t) input.push_back({t % 16382, t % 16382 + 1, t % 16382 + 2});
    Proxy proxy;
    CHECK(ShadowVolumeProxy::weld(vertices.data(), int(vertices.size()), input.data(),
        int(input.size()), proxy.source, proxy.faces));
    CHECK_EQ(proxy.source.size(), vertices.size());
    CHECK_EQ(proxy.faces.size(), input.size());
    CHECK_EQ(proxy.source.at(16383), 16383);
    CHECK_EQ(proxy.faces.at(16381).K, 16383);
}

TEST(shadow_volume_proxy_250k_triangles_preserve_planar_outline_and_large_source_ids)
{
    // A very thin wing with separate top and bottom surfaces, opposite windings.
    std::vector<Vertex> vertices;
    std::vector<Face> input;
    constexpr int size = 250;
    for (int layer = 0; layer < 2; ++layer) {
        for (int y = 0; y <= size; ++y) {
            for (int x = 0; x <= size; ++x) {
                const int i = int(vertices.size());
                vertices.push_back({float(x), float(y), layer ? -0.00001f : 0.00001f});
                if (y == size || x == size) continue;
                const int j = i + 1, k = i + size + 1;
                input.push_back(layer ? Face{i, k, j} : Face{i, j, k});
                input.push_back(layer ? Face{j, k, k+1} : Face{j, k+1, k});
            }
        }
    }
    CHECK_EQ(input.size(), 250000u);
    Proxy proxy, again;
    CHECK(proxy.build(vertices, input));
    CHECK(again.build(vertices, input));
    CHECK(proxy.source == again.source);
    CHECK_EQ(proxy.faces.size(), again.faces.size());
    CHECK(!proxy.faces.empty());
    CHECK(proxy.faces.size() <= ShadowVolumeProxy::MaxTriangles);
    CHECK(proxy.faces.size() * 18 <= 65504u);
    CHECK(proxy.source.size() <= 3 * proxy.faces.size());
    CHECK(std::any_of(proxy.source.begin(), proxy.source.end(), [](int i) { return i > 65535; }));

    double area[2] = {};
    for (size_t n = 0; n < proxy.faces.size(); ++n) {
        const Face &f = proxy.faces[n], &g = again.faces.at(n);
        CHECK(f.I == g.I && f.J == g.J && f.K == g.K);
        const auto &a = vertices.at(proxy.source.at(f.I));
        const auto &b = vertices.at(proxy.source.at(f.J));
        const auto &c = vertices.at(proxy.source.at(f.K));
        CHECK(a.Z == b.Z && b.Z == c.Z);
        const double twice = (b.X-a.X)*(c.Y-a.Y) - (b.Y-a.Y)*(c.X-a.X);
        CHECK(twice * a.Z > 0);
        area[a.Z < 0] += std::abs(twice) * 0.5;
    }
    CHECK_EQ(area[0], double(size * size));
    CHECK_EQ(area[1], double(size * size));

    // A light below this wing sees only the lower sheet. Follow the same
    // compact IDs through adjacency, edge extrusion and the source pose lookup.
    struct Neighbor {
        short myIndex;
        struct { short neighborIndex, neighborEdgeIndex[2]; } neighbor[3];
    };
    std::vector<Neighbor> neighbors(proxy.faces.size());
    ShadowVolumeAdjacency::build(neighbors.data(), int(proxy.faces.size()),
        [&](int face, short *out) {
            const auto &f = proxy.faces.at(face);
            out[0] = short(f.I); out[1] = short(f.J); out[2] = short(f.K);
        }, [](int, int) { return 1.0f; });
    std::vector<short> edges;
    for (const auto &n : neighbors) {
        const auto &f = proxy.faces.at(n.myIndex);
        if (vertices.at(proxy.source.at(f.I)).Z > 0) continue;
        const int v[] = {f.I, f.J, f.K};
        for (int i = 0; i < 3; ++i) {
            const int a = v[i], b = v[(i + 1) % 3];
            const auto sharesEdge = [&](const auto &link) {
                const short *pair = link.neighborEdgeIndex;
                return link.neighborIndex >= 0 && ((a == pair[0] && b == pair[1]) ||
                    (a == pair[1] && b == pair[0]));
            };
            if (!std::any_of(n.neighbor, n.neighbor + 3, sharesEdge)) {
                edges.push_back(short(a));
                edges.push_back(short(b));
            }
        }
    }
    ShadowVolumeAdjacency::Extrusion volume;
    CHECK(volume.build(edges, int(proxy.source.size())));
    CHECK_EQ(volume.indices.size(), edges.size() * 3);
    CHECK_EQ(volume.origins.size(), edges.size() / 2);
    bool usesLargeId = false;
    double perimeter = 0;
    for (size_t i = 0; i < volume.indices.size(); i += 6) {
        const int a = proxy.source.at(volume.origins.at(volume.indices[i] / 2));
        const int b = proxy.source.at(volume.origins.at(volume.indices[i+2] / 2));
        usesLargeId |= a > 65535 || b > 65535;
        const Vertex &p = vertices.at(a), &q = vertices.at(b);
        CHECK(p.Z < 0 && q.Z < 0);
        perimeter += std::hypot(p.X - q.X, p.Y - q.Y);
    }
    CHECK(usesLargeId);
    CHECK_EQ(perimeter, 4.0 * size);
}

TEST(shadow_volume_proxy_welds_seams_preserves_two_sides_and_ignores_unused_extremes)
{
    const std::vector<Vertex> vertices = {
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 1, 0}, {0.5f, 0, 0}, {1e10f, 1e10f, 1e10f}
    };
    Proxy proxy;
    CHECK(proxy.build(vertices, {{0, 1, 2}, {1, 3, 0}, {3, 1, 0}, {2, 2, 1}, {0, 4, 1}}));
    CHECK_EQ(proxy.source.size(), 3u);
    CHECK_EQ(proxy.faces.size(), 2u);
    CHECK_EQ(proxy.faces.at(0).I, proxy.faces.at(1).I);
    CHECK_EQ(proxy.faces.at(0).J, proxy.faces.at(1).K);
    CHECK_EQ(proxy.faces.at(0).K, proxy.faces.at(1).J);
}

TEST(shadow_volume_proxy_coincident_skin_surfaces_keep_their_bones)
{
    const Vertex vertices[] = {
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0},
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 1, 0}
    };
    const unsigned short bones[] = {0, 0, 0, 65535, 65535, 65535, 65535};
    // The last face joins the two surfaces. Two of its coordinates coincide
    // until the second bone moves, while the third face duplicates the second.
    const Face input[] = {{0, 1, 2}, {3, 4, 5}, {4, 6, 3}, {0, 3, 2}};
    Proxy proxy;
    CHECK(ShadowVolumeProxy::simplify(vertices, 7, input, 4, proxy.source, proxy.faces, bones));
    CHECK_EQ(proxy.source.size(), 6u);
    CHECK_EQ(proxy.faces.size(), 3u);
    for (int n = 0; n < 2; ++n) {
        const auto &f = proxy.faces.at(n);
        for (int i : {f.I, f.J, f.K}) CHECK_EQ(bones[proxy.source.at(i)], bones[3*n]);
    }
    const auto &bridge = proxy.faces.at(2);
    CHECK_EQ(proxy.source.at(bridge.I), 0);
    CHECK_EQ(proxy.source.at(bridge.J), 3);
    CHECK_EQ(proxy.source.at(bridge.K), 2);
}

TEST(shadow_volume_proxy_cannot_exceed_budget_by_splitting_bones)
{
    std::vector<Vertex> vertices;
    std::vector<unsigned short> bones;
    std::vector<Face> input;
    for (int n = 0; n <= ShadowVolumeProxy::MaxTriangles; ++n) {
        vertices.insert(vertices.end(), {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
        bones.insert(bones.end(), 3, static_cast<unsigned short>(n));
        input.push_back({3*n, 3*n+1, 3*n+2});
    }
    Proxy proxy;
    CHECK(!ShadowVolumeProxy::simplify(vertices.data(), int(vertices.size()), input.data(), int(input.size()),
        proxy.source, proxy.faces, bones.data()));
    CHECK(proxy.source.empty() && proxy.faces.empty());
}

TEST(shadow_volume_proxy_closed_building_joins_independently_authored_sides)
{
    std::vector<Vertex> vertices;
    std::vector<Face> input;
    constexpr int size = 128;
    for (int axis = 0; axis < 3; ++axis) {
        for (int side : {0, size}) {
            for (int y = 0; y <= size; ++y) {
                for (int x = 0; x <= size; ++x) {
                    float p[3];
                    p[axis] = float(side);
                    p[(axis+1)%3] = float(x);
                    p[(axis+2)%3] = float(y);
                    const int i = int(vertices.size());
                    vertices.push_back({p[0], p[1], p[2]});
                    if (x == size || y == size) continue;
                    const int j = i + 1, k = i + size + 1;
                    input.push_back(side ? Face{i, j, k} : Face{i, k, j});
                    input.push_back(side ? Face{j, k+1, k} : Face{j, k, k+1});
                }
            }
        }
    }

    Proxy proxy;
    CHECK(proxy.build(vertices, input));
    CHECK(!proxy.faces.empty() && proxy.faces.size() <= ShadowVolumeProxy::MaxTriangles);
    std::map<std::pair<int, int>, int> edges;
    for (const auto &f : proxy.faces) {
        ++edges[{f.I, f.J}];
        ++edges[{f.J, f.K}];
        ++edges[{f.K, f.I}];
    }
    CHECK_EQ(edges.size(), proxy.faces.size() * 3);
    bool closed = true;
    for (const auto &edge : edges)
        closed &= edges.count({edge.first.second, edge.first.first}) == 1;
    CHECK(closed);
}

TEST(shadow_volume_proxy_invalid_and_collapsed_meshes_leave_no_partial_geometry)
{
    std::vector<Vertex> vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    Proxy proxy;
    CHECK(proxy.build(vertices, {{0, 1, 2}}));
    CHECK(!proxy.build(vertices, {{0, 1, 2}, {0, 1, 3}}));
    CHECK(proxy.source.empty() && proxy.faces.empty());
    CHECK(!proxy.build(vertices, {{-1, 1, 2}}));
    CHECK(!proxy.build({}, {{0, 1, 2}}));
    CHECK(!proxy.build(vertices, {}));
    vertices[2].Y = std::numeric_limits<float>::quiet_NaN();
    CHECK(!proxy.build(vertices, {{0, 1, 2}}));
    vertices[2] = {2, 0, 0};
    CHECK(!proxy.build(vertices, {{0, 1, 2}}));
    CHECK(proxy.source.empty() && proxy.faces.empty());
}
