// Device-free sorting and billboard batching regressions shared by Windows and POSIX.
#include "test_harness.h"
#include "sortingrenderer.h"
#include "pointgr.h"
#include <algorithm>
#include <cstdint>
#include <vector>

#if !defined(_WIN32)
#include "Lib/BaseType.h"
#include "Platform/RenderTypes.h"

// The POSIX renderer/engine archives expect these executable-owned names, as in
// test_road_buffer. No game, window or device is initialized by these CPU tests.
static char noAppPrefix[] = "";
const Char *g_strFile = "data\\Generals.str";
const Char *g_csfFile = "data\\%s\\Generals.csf";
char *gAppPrefix = noAppPrefix;
RenderWindow ApplicationHWnd = nullptr;
Bool ApplicationIsBorderless = false;
#endif

static void set_sort_tiles(SortingRendererClass::SortTiles &tiles,
    unsigned x0, unsigned x1, unsigned y0, unsigned y1)
{
    tiles.x0 = static_cast<unsigned char>(x0);
    tiles.x1 = static_cast<unsigned char>(x1);
    tiles.y0 = static_cast<unsigned char>(y0);
    tiles.y1 = static_cast<unsigned char>(y1);
}

TEST(smooth_streak_sorts_each_particle_segment_at_its_own_depth)
{
    using Sort = SortingRendererClass;
    CHECK_EQ(Sort::_Streak_Steps(8,10,0),0u);
    CHECK_EQ(Sort::_Streak_Steps(8,10,3),0u);
    CHECK_EQ(Sort::_Streak_Steps(8,9,4),0u);
    CHECK_EQ(Sort::_Streak_Steps(10,12,5),0u);
    for (unsigned steps = 1; steps <= Sort::MAX_STREAK_STEPS; ++steps) {
        const unsigned count = 4 * steps;
        CHECK_EQ(Sort::_Streak_Steps(count,count+2,steps),steps);
        unsigned short indices[12*Sort::MAX_STREAK_STEPS];
        Sort::_Write_Streak_Indices(indices,0,steps*2);
        for (unsigned i=0;i<count;++i) {
            CHECK_EQ(indices[i*3],i);
            CHECK_EQ(indices[i*3+1],i+1+(i&1));
            CHECK_EQ(indices[i*3+2],i+2-(i&1));
        }
        for (unsigned first : {0u, 2*steps}) {
            const auto depth=[&](unsigned i,unsigned j,unsigned k) {
                CHECK_EQ(indices[i*3+1],j);
                CHECK_EQ(indices[i*3+2],k);
                return float(i);
            };
            CHECK_EQ(Sort::_Streak_Depth(first,steps,depth),first+steps-.5f);
            unsigned short copy[6*Sort::MAX_STREAK_STEPS];
            const unsigned base=65535-(2*steps+2);
            Sort::_Write_Streak_Indices(copy,base,steps);
            for (unsigned i=0;i<6*steps;++i) CHECK_EQ(copy[i],base+indices[first*3+i]-first);
        }
    }
}

TEST(sorting_wide_runs_preserve_narrow_order_and_fixed_barriers)
{
    unsigned seed = 20261130u;
    for (unsigned pool = 0; pool < 200; ++pool) {
        const unsigned count = 1 + (seed % 511);
        std::vector<unsigned short> narrow(count);
        std::vector<unsigned> wide(count), narrow_order(count), wide_order(count);
        std::vector<SortingRendererClass::SortTiles> tiles(count);
        for (unsigned e = 0; e < count; ++e) {
            seed = seed * 1664525u + 1013904223u;
            const unsigned state = (seed >> 8) % 17;
            const bool fixed = state == 16;
            narrow[e] = static_cast<unsigned short>(state | (fixed ? SortingRendererClass::SORT_STATE_FIXED : 0));
            // Distinct large identities exercise the same equivalence relations without narrowing.
            wide[e] = state * 65537u | (fixed ? SortingRendererClass::SORT_WIDE_STATE_FIXED : 0u);
            const unsigned edge = SortingRendererClass::SORT_TILE_GRID - 1;
            const unsigned x = (seed >> 12) & edge, y = (seed >> 20) & edge;
            set_sort_tiles(tiles[e], x, (std::min)(edge, x + 3), y, (std::min)(edge, y + 3));
        }
        CHECK_EQ(SortingRendererClass::_Group_Runs(narrow.data(), tiles.data(), count, narrow_order.data()),
            SortingRendererClass::_Group_Runs(wide.data(), tiles.data(), count, wide_order.data()));
        CHECK(narrow_order == wide_order);
        // The order at every shared tile must match the input, including when a
        // state has several open runs. Fixed entries cannot move at all.
        std::vector<unsigned> position(count);
        for (unsigned i = 0; i < count; ++i) position[wide_order[i]] = i;
        for (unsigned i = 0; i < count; ++i) {
            if (wide[i] & SortingRendererClass::SORT_WIDE_STATE_FIXED) CHECK_EQ(position[i], i);
            for (unsigned j = i + 1; j < count; ++j) {
                const auto &a = tiles[i], &b = tiles[j];
                if (a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1)
                    CHECK(position[i] < position[j]);
            }
        }
    }
}

TEST(sorting_groups_overlapping_smoke_without_crossing_a_trail)
{
    using Sort = SortingRendererClass;
    // A trail through the first smoke plume splits it. A second plume a few
    // pixels away can still join the first draw, including its overlapping quads.
    const unsigned states[] = {1, 2, 1, 1, 1, 2};
    Sort::SortTiles tiles[] = {
        {128,128,128,129}, {128,128,128,129}, {128,128,128,129},
        {130,131,128,129}, {130,131,128,129}, {130,131,128,129}
    };
    unsigned order[6];
    CHECK_EQ(Sort::_Group_Runs(states, tiles, 6, order), 3u);
    const unsigned expected[] = {0, 3, 4, 1, 5, 2};
    for (unsigned i = 0; i < 6; ++i) CHECK_EQ(order[i], expected[i]);
    set_sort_tiles(tiles[1], 0, 255, 0, 255);
    CHECK_EQ(Sort::_Group_Runs(states, tiles, 6, order), 4u);
    for (unsigned i = 0; i < 6; ++i) CHECK_EQ(order[i], i);
}

TEST(sorting_wide_runs_cross_the_old_capacity_and_identity_boundaries)
{
    for (unsigned count : {4095u, 4096u, 4097u, 32769u, 65537u}) {
        std::vector<unsigned> states(count), order(count);
        std::vector<SortingRendererClass::SortTiles> tiles(count);
        for (unsigned e = 0; e < count; ++e) {
            states[e] = e;
            set_sort_tiles(tiles[e], 0, 63, 0, 63);
        }
        // Every overlapping entry has a different state: no truncation, accidental merging,
        // partial-pool flush or entry loss may change their original depth/tie order.
        CHECK_EQ(SortingRendererClass::_Group_Runs(states.data(), tiles.data(), count, order.data()), count);
        for (unsigned e = 0; e < count; ++e)
            CHECK_EQ(order[e], e);
    }
    unsigned states[] = {0u, 32768u, 0u};
    SortingRendererClass::SortTiles tiles[3];
    unsigned order[3];
    set_sort_tiles(tiles[0], 0, 0, 0, 0);
    set_sort_tiles(tiles[1], 63, 63, 63, 63);
    tiles[2] = tiles[0];
    CHECK_EQ(SortingRendererClass::_Group_Runs(states, tiles, 3, order), 2u);
    CHECK_EQ(order[0], 0u);
    CHECK_EQ(order[1], 2u);
    CHECK_EQ(order[2], 1u);
    states[1] |= SortingRendererClass::SORT_WIDE_STATE_FIXED;
    CHECK_EQ(SortingRendererClass::_Group_Runs(states, tiles, 3, order), 3u);
    for (unsigned e = 0; e < 3; ++e)
        CHECK_EQ(order[e], e);
}

TEST(pointgroup_adjacent_billboards_require_exact_written_ranges_and_draw_keys)
{
    using Span = PointGroupClass::SortingBillboardSpan;
    std::vector<VertexFormatXYZNDUV2> vertices(4096);
    Span first;
    first.Array = reinterpret_cast<VertexBufferClass *>(std::uintptr_t(1));
    first.Texture = reinterpret_cast<TextureClass *>(std::uintptr_t(2));
    first.Vertices = vertices.data();
    first.Offset = 0;
    first.Quads = 3;
    first.Shader = 17;
    first.Flags = 7;
    Span next = first;
    next.Offset = 12;
    next.Vertices += 12;
    next.Quads = 2;
    CHECK(first.Can_Append(next));

    // The end is based on written quads, not unused reserved capacity.
    auto changed = next;
    changed.Offset += 4;
    changed.Vertices += 4;
    CHECK(!first.Can_Append(changed));
    changed = next;
    changed.Vertices += 4;
    CHECK(!first.Can_Append(changed));
    changed = next;
    changed.Array = reinterpret_cast<VertexBufferClass *>(std::uintptr_t(3));
    CHECK(!first.Can_Append(changed));
    changed = next;
    changed.Texture = nullptr;
    CHECK(!first.Can_Append(changed));
    changed = next;
    ++changed.Shader;
    CHECK(!first.Can_Append(changed));
    for (unsigned flag : {unsigned(Span::GLOW), unsigned(Span::FIRE), unsigned(Span::EMISSIVE),
            unsigned(Span::HARD_EDGE), unsigned(Span::PRESERVE_WIDTH)}) {
        changed = next;
        changed.Flags ^= flag;
        CHECK(!first.Can_Append(changed));
    }
    changed = next;
    changed.Quads = 0;
    CHECK(!first.Can_Append(changed));

    first.Quads = 510;
    next = first;
    next.Offset = 2040;
    next.Vertices = vertices.data() + 2040;
    next.Quads = 2;
    CHECK(first.Can_Append(next));
    next.Quads = 3;
    CHECK(!first.Can_Append(next));
    first.Offset = 65528;
    first.Quads = 1;
    next = first;
    next.Offset = 65532;
    next.Vertices += 4;
    CHECK(!first.Can_Append(next)); // A combined source end cannot exceed the 16-bit buffer.
    first.Quads = 0;
    CHECK(!first.Can_Append(next));
}

TEST(pointgroup_adjacent_billboards_expand_to_original_order_across_partial_and_zero_fills)
{
    using Span = PointGroupClass::SortingBillboardSpan;
    std::vector<VertexFormatXYZNDUV2> a(4096), b(4096);
    const auto span = [&](bool second, unsigned offset, unsigned quads, unsigned flags = 0) {
        Span s;
        s.Array = reinterpret_cast<VertexBufferClass *>(std::uintptr_t(second ? 2 : 1));
        s.Vertices = (second ? b.data() : a.data()) + offset;
        s.Offset = offset;
        s.Quads = quads;
        s.Flags = flags;
        s.Shader = 3;
        return s;
    };
    const std::vector<Span> inputs = {
        span(false, 0, 1), span(false, 4, 3), span(false, 16, 0), span(false, 20, 2),
        span(true, 0, 1), span(true, 4, 511), span(true, 2048, 1),
        span(true, 2052, 1, 16), span(true, 2056, 1, 16)
    };
    std::vector<const VertexFormatXYZNDUV2 *> expected, actual;
    std::vector<Span> groups;
    for (size_t i = 0; i < inputs.size(); ++i) {
        const auto &next = inputs[i];
        for (unsigned v = 0; v < next.Quads * 4; ++v)
            expected.push_back(next.Vertices + v);
        if (!next.Quads) continue;
        // An immediate/legacy draw is an absolute insertion-order barrier.
        if (i != 8 && !groups.empty() && groups.back().Can_Append(next))
            groups.back().Quads += next.Quads;
        else
            groups.push_back(next);
    }
    for (const auto &group : groups) {
        CHECK(group.Quads <= 512);
        for (unsigned v = 0; v < group.Quads * 4; ++v)
            actual.push_back(group.Vertices + v);
    }
    CHECK_EQ(groups.size(), size_t(6));
    CHECK(actual == expected);
    CHECK_EQ(groups[0].Quads, 4u);
    CHECK_EQ(groups[2].Quads, 512u);
}
