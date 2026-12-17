#include "test_harness.h"
#include "Platform/WaterFord.h"
#include "Platform/WaterRiverFlow.h"
#include "Platform/WaterOpticalModel.h"
#include <limits>
#include <initializer_list>
#include <cstring>

TEST(water_fords_only_use_invisible_routes_and_known_reflection_planes)
{
    using namespace WaterFord;
    for (auto name : {"InvisibleBridge", "InvisibleBridge1x", "InvisibleBridge12x"})
        CHECK(InvisibleBridge(name));
    for (auto name : {"", "Bridge", "WoodBridge", "InvisibleBridge0x", "InvisibleBridge1",
                      "InvisibleBridgeTower", "InvisibleBridge1xDamaged", "InvisibleBridge-1x", "InvisibleBridge13x"})
        CHECK(!InvisibleBridge(name));
    CHECK_EQ(ReflectionSize("WTR4096"), 4096);
    CHECK_EQ(ReflectionSize("WTR256_DOV"), 256);
    CHECK_EQ(ReflectionSize("WTR8192_SF"), 8192);
    for (auto name : {"", "WTR", "WTR0", "WTR8193", "WTR4096_ROCK", "WTR512x", "WaterBox4096"})
        CHECK_EQ(ReflectionSize(name), 0);
    for (auto name : {"WaterBox4096", "WaterPlane256", "WaterPlane768_StarFields", "WaterPlane8192_DarkOvercast"})
        CHECK(EnhancedWaterHelper(name));
    for (auto name : {"WaterBox", "WaterBox4096_Rock", "WaterPlane0512", "WaterPlane1024_Building", "WaterTower"})
        CHECK(!EnhancedWaterHelper(name));
}

TEST(connected_river_phases_follow_the_authored_banks_through_bends)
{
    struct Point { int x,y,z; };
    struct Strip { std::vector<Point> points; int riverStart=0; bool river=true; float riverAlong=0; };
    const Point a{0,0,2}, b{0,10,2}, c{20,10,2}, d{20,0,2};
    const Point e{40,10,2}, f{40,0,2}, g{50,40,2}, h{60,40,2};
    std::vector<Strip> strips{
        {{h,g,{50,50,2},{60,50,2}}},
        {{f,e,g,h}},
        {{c,e,f,d,a,b},4}, // two rows, start points wrap around the array
        {{e,f,h,g}},        // reversed across the channel
        {{{40,0,7},{40,10,7},{45,10,7},{45,0,7}}},
        {{a,b,c,d},0,false}
    };
    WaterRiverFlow::Link(strips);
    CHECK_EQ(strips[2].riverAlong,0.f);
    CHECK_EQ(strips[1].riverAlong,4.f);
    CHECK_EQ(strips[0].riverAlong,WaterRiverFlow::EndPhase(strips[1]));
    CHECK_EQ(strips[3].riverAlong,0.f);
    CHECK_EQ(strips[4].riverAlong,0.f);
    CHECK_EQ(strips[5].riverAlong,0.f);
    strips[2].river=false;
    WaterRiverFlow::Link(strips);
    CHECK_EQ(strips[1].riverAlong,0.f);
}

TEST(water_fords_follow_the_bridge_corners_and_sloping_deck_with_a_map_border)
{
    using namespace WaterFord;
    struct Point { float x, y, z; };
    Deck d;
    CHECK(MakeDeck(Point{0,40,40}, Point{0,0,40}, Point{80,40,45}, d));
    std::vector<uint32_t> field;
    Rasterize({d}, 8, 20, 20, .625f, field);
    CHECK_EQ(field.size(), 64u);
    for (int y=0; y<8; ++y) for (int x=0; x<8; ++x) {
        // Flow is towards -Y, height follows the grade, other shallows get no coverage.
        const bool inside = x>=1 && x<=4 && y>=1 && y<=2;
        const uint32_t expected = inside ? 0xff800100u + (63 + 2*x) : 0;
        CHECK_EQ(field[y*8+x], expected);
    }
    Rasterize({}, 8, 20, 20, .625f, field);
    CHECK(field.empty());
}

TEST(water_fords_reject_bad_decks_and_exclude_cells_outside_a_rotated_bridge)
{
    using namespace WaterFord;
    struct Point { float x, y, z; };
    const Point p = {0,40,42}, q = {40,0,42}, r = {80,120,42};
    Deck d;
    CHECK(!MakeDeck(p, q, p, d));
    CHECK(!MakeDeck(p, p, r, d));
    CHECK(!MakeDeck(p, q, Point{0,0,std::numeric_limits<float>::infinity()}, d));
    CHECK(MakeDeck(p, q, r, d));
    std::vector<uint32_t> field;
    Rasterize({d}, 6, 20, 0, .625f, field);
    CHECK_EQ(field[0], 0u);
    CHECK_EQ(field[5], 0u);
    CHECK_EQ(field[35], 0u);
    CHECK_EQ(field[30], 0u);
    CHECK_EQ(field[2*6+2], 0xffda2643u);
    CHECK_EQ(field[3*6+3], 0xffda2643u);
}

float displayedBed(float bed,float scatter,float transmission)
{
	return std::pow(std::pow(bed,2.2f)*transmission+scatter*(1.0f-transmission),1.0f/2.2f);
}
float displayedBedContrast(float transmission,float scatter)
{
	return (displayedBed(0.65f,scatter,transmission)-displayedBed(0.25f,scatter,transmission))/0.4f;
}
TEST(water_material_clarity_restores_shallow_scenery_without_losing_depth_absorption)
{
    using namespace WaterOpticalModel;
    // SW's original floor is ~1.875 units below Z=5; the angled view has a longer ray.
    // Test material contrast, not just a coefficient: stonework must remain distinguishable.
    const RGB opaque=Transmission(3.2f,0,1,3,1);
    const RGB clear=Transmission(3.2f,0,1,3,1,.9f);
    const RGB source=ScatteringSource(0,1,1,.5f);
    CHECK(displayedBedContrast(clear.g,source.g)>.45f);
    CHECK(displayedBedContrast(clear.g,source.g)>5*displayedBedContrast(opaque.g,source.g));
    for(float clarity:{0.f,.5f,.9f,1.f}) {
        RGB previous=Transmission(0,0,1,3,1,clarity);
        for(float distance:{.25f,1.f,3.2f,10.f,50.f,500.f}) {
            const RGB current=Transmission(distance,0,1,3,1,clarity);
            CHECK(current.r<=previous.r && current.g<=previous.g && current.b<=previous.b);
            previous=current;
        }
        CHECK(previous.b<1e-9f);
    }
    const RGB natural=Transmission(12,0,0,3,1),maximum=Transmission(12,0,1,3,1,1);
    CHECK(memcmp(&natural,&maximum,sizeof(RGB))==0);
    for(float invalid:{-1.f,std::numeric_limits<float>::quiet_NaN()}) {
        const RGB unchanged=Transmission(3.2f,0,1,3,1,invalid);
        CHECK(memcmp(&opaque,&unchanged,sizeof(RGB))==0);
    }
}

TEST(water_clarity_geography_preserves_shelves_but_rejects_flat_offshore_basins)
{
    using namespace WaterOpticalModel;
    // Terrain samples from the two ruins locations: a raised bed surrounded by
    // lower wet terrain. The central shelf is fully eligible; the southern ledge fades.
    CHECK_EQ(ClarityEligibility(1.875f,5.0f,1),1.0f);
    const float southern=ClarityEligibility(3.275f,5.0f,1);
    CHECK(southern>.8f && southern<.9f);
    CHECK_EQ(ClarityEligibility(1.875f,1.875f,1),0.0f); // uniformly shallow open sea
    CHECK_EQ(ClarityEligibility(1.875f,2.375f,1),0.0f); // tiny height noise is not a shelf
    CHECK_EQ(ClarityEligibility(1.875f,1.875f,0),1.0f); // enclosed/nearshore shallow pool
    CHECK_EQ(ClarityEligibility(1.875f,1.875f,.25f),.75f);
    for (float offshore:{0.f,.5f,1.f}) for (float terrainDepth:{ClarityMaximumDepth,6.f,7.f,50.f}) {
        CHECK_EQ(ClarityEligibility(terrainDepth,terrainDepth+.625f,offshore),0.0f);
        CHECK_EQ(ClarityEligibility(terrainDepth,terrainDepth+100.f,offshore),0.0f);
    }
    // A short ray may hit a hull in deep water. Classification still uses the
    // terrain underneath it, leaving authored opacity intact for every hit distance.
    const float basin=ClarityEligibility(6.375f,7.f,1);
    for (float sceneRay:{.1f,.5f,3.2f,10.f}) {
        const RGB baseline=Transmission(sceneRay,0,1,3,1);
        const RGB classified=Transmission(sceneRay,0,1,3,1,.9f*basin);
        CHECK(memcmp(&baseline,&classified,sizeof(RGB))==0);
    }
    const float invalids[]={std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()};
    for (float invalid:invalids) {
        CHECK_EQ(ClarityEligibility(invalid,5,1),0.0f);
        CHECK_EQ(ClarityEligibility(2,invalid,1),0.0f);
        CHECK_EQ(ClarityEligibility(2,5,invalid),0.0f);
    }
}

TEST(water_clarity_geography_blends_continuously_across_depth_relief_and_offshore)
{
    using namespace WaterOpticalModel;
    float previousDepth=1,previousRelief=0,previousOffshore=1;
    for (int i=0;i<=400;++i) {
        const float t=i/400.f;
        const float depth=ClarityEligibility(2.5f+3*t,4.5f+3*t,1);
        const float relief=ClarityEligibility(2,2+.5f+t,1);
        const float offshore=ClarityEligibility(2,2,t);
        CHECK(depth>=0 && depth<=previousDepth && previousDepth-depth<.004f);
        CHECK(relief>=previousRelief && relief<=1 && relief-previousRelief<.004f);
        CHECK(offshore>=0 && offshore<=previousOffshore && previousOffshore-offshore<.004f);
        previousDepth=depth;previousRelief=relief;previousOffshore=offshore;
    }
    CHECK_EQ(previousDepth,0.0f);
    CHECK_EQ(previousRelief,1.0f);
    CHECK_EQ(previousOffshore,0.0f);
    // Moving either input through a threshold cannot introduce a visible step.
    const float epsilon=.0001f;
    for (float depth:{ClarityShallowDepth,ClarityMaximumDepth})
        CHECK_NEAR(ClarityEligibility(depth-epsilon,depth+2,1),ClarityEligibility(depth+epsilon,depth+2,1),.00001f);
    for (float relief:{ClarityReliefStart,ClarityReliefFull})
        CHECK_NEAR(ClarityEligibility(2,2+relief-epsilon,1),ClarityEligibility(2,2+relief+epsilon,1),.00001f);
}
