#include "test_harness.h"
#include "W3DDevice/GameClient/ShadowVolumeAdjacency.h"

namespace {

struct Neighbor {
    short myIndex;
    struct {
        short neighborIndex;
        short neighborEdgeIndex[2];
    } neighbor[3];
};

} // namespace

TEST(shadow_adjacency_preserves_legacy_face_and_endpoint_order)
{
    const short faces[][3] = {{11, 7, 2}, {2, 7, 3}, {11, 2, 3}, {7, 11, 3}};
    Neighbor result[4];
    ShadowVolumeAdjacency::build(result, 4,
        [&](int i, short *out) { std::copy_n(faces[i], 3, out); },
        [](int, int) { return -1.0f / 3.0f; });
    for (int i = 0; i < 4; ++i) {
        CHECK_EQ(result[i].myIndex, i);
        for (int j = 0; j < 3; ++j)
            CHECK_EQ(result[i].neighbor[j].neighborIndex, j < i ? j : j + 1);
    }
    const short expected[][2] = {{7, 2}, {11, 2}, {11, 7}};
    for (int j = 0; j < 3; ++j)
        CHECK_MEM(result[0].neighbor[j].neighborEdgeIndex, expected[j], sizeof(expected[j]));
}

TEST(shadow_adjacency_excludes_bad_winding_duplicates_backfaces_and_collapsed_edges)
{
    const short faces[][3] = {
        {1, 2, 3}, {1, 2, 4}, {5, 6, 7}, {7, 6, 5},
        {8, 9, 10}, {9, 8, 11}, {12, 13, 14}, {13, 12, 12}
    };
    Neighbor result[8];
    ShadowVolumeAdjacency::build(result, 8,
        [&](int i, short *out) { std::copy_n(faces[i], 3, out); },
        [](int a, int b) { return a == 4 && b == 5 ? -0.995f : 1.0f; });
    for (auto &face : result)
        for (auto &edge : face.neighbor) CHECK_EQ(edge.neighborIndex, -1);
}

TEST(shadow_adjacency_bounded_work_and_reciprocal_links_on_overlapping_shells)
{
    const int count = 30000;
    std::vector<Neighbor> result(count);
    int reads = 0, checks = 0;
    ShadowVolumeAdjacency::build(result.data(), count, [&](int i, short *out) {
        ++reads;
        out[0] = i % 2;
        out[1] = 1 - out[0];
        out[2] = short(i + 2);
    }, [&](int a, int) {
        ++checks;
        return a < count / 2 ? -1.0f : 1.0f;
    });
    CHECK_EQ(reads, count);
    CHECK(checks <= 32 * count);
    for (int i = 0; i < count; ++i) {
        CHECK_EQ(result[i].neighbor[0].neighborIndex, i < count / 2 ? -1 : (i ^ 1));
        CHECK_EQ(result[i].neighbor[1].neighborIndex, -1);
        CHECK_EQ(result[i].neighbor[2].neighborIndex, -1);
    }
}

TEST(shadow_extrusion_reuses_shared_endpoints_in_first_encounter_order)
{
    ShadowVolumeAdjacency::Extrusion volume;
    CHECK(volume.build({4, 1, 3, 4, 1, 3}, 5));
    CHECK(volume.origins == std::vector<short>({4, 1, 3}));
    CHECK(volume.indices == std::vector<unsigned short>({
        0, 1, 2, 2, 1, 3, 4, 5, 0, 0, 5, 1, 2, 3, 4, 4, 3, 5
    }));
    CHECK(volume.build({3, 1}, 4));
    CHECK(volume.origins == std::vector<short>({3, 1}));
    CHECK(volume.indices == std::vector<unsigned short>({0, 1, 2, 2, 1, 3}));
    CHECK(volume.build({}, 0));
    CHECK(volume.origins.empty());
    CHECK(volume.indices.empty());
}

TEST(shadow_extrusion_rejects_invalid_edges_without_retaining_partial_geometry)
{
    ShadowVolumeAdjacency::Extrusion volume;
    CHECK(volume.build({0, 1}, 2));
    CHECK(!volume.build({0, 1, 3, 4}, 4));
    CHECK(volume.origins.empty());
    CHECK(volume.indices.empty());
    CHECK(!volume.build({0, -1}, 4));
    CHECK(!volume.build({1, 2, 3}, 4));
    CHECK(!volume.build({}, -1));
    CHECK(!volume.build({0, 1}, 32769));
}

TEST(shadow_extrusion_sizes_animated_hd_casters_from_the_current_silhouette)
{
    // The 1.2.1 estimate of five entries per welded vertex overflowed a
    // signed short at 6554. Include both failures from Zero Hour HD's menu.
    const int cases[][2] = {
        {6553, 4}, {6554, 4},
        {7875, 3183}, // UITRST_SKN, skinned infantry
        {9701, 1990}, // NVMIG, rotating aircraft
    };
    ShadowVolumeAdjacency::Extrusion volume;
    for (const auto &[welded, edgeCount] : cases) {
        // A synthetic loop touching the highest vertex ID, then a smaller pose.
        std::vector<short> edges;
        const int first = welded - edgeCount;
        for (int i = first; i < welded; ++i) {
            edges.push_back(short(i));
            edges.push_back(short(i + 1 == welded ? first : i + 1));
        }
        CHECK(volume.build(edges, welded));
        CHECK_EQ(volume.origins.size(), size_t(edgeCount));
        CHECK_EQ(volume.indices.size(), 6u * edgeCount);
        CHECK_EQ(volume.origins.at(edgeCount - 1), welded - 1);

        const short last = short(welded - 1);
        CHECK(volume.build({0, 1, 1, last, last, 0}, welded));
        CHECK_EQ(volume.origins.size(), 3u);
        CHECK_EQ(volume.indices.size(), 18u);
    }
}

TEST(shadow_extrusion_large_volume_can_address_last_extruded_vertex)
{
    std::vector<short> edges;
    for (int i = 0; i < 32768; ++i) edges.push_back(short(i));
    ShadowVolumeAdjacency::Extrusion volume;
    CHECK(volume.build(edges, 32768));
    CHECK_EQ(volume.origins.size(), 32768u);
    CHECK_EQ(volume.indices.size(), 98304u);
    CHECK_EQ(volume.indices.back(), 65535u);
}
