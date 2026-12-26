#include "test_harness.h"
#include "Platform/WaterInteractions.h"
#include "Platform/FireSmokePolicy.h"
#include "Vegetation/VegetationEvents.h"

#include <limits>

using namespace WaterInteractions;

namespace {
std::vector<uint8_t> coast() {
    std::vector<uint8_t> cells(64*64);
    for(int y=0;y<64;++y) for(int x=0;x<32;++x) cells[y*64+x]=1;
    return cells;
}
constexpr veg::Vec offshore{315,335,0}, beach{335,335,0}, tree{375,335,0};
constexpr float rates[]={7.5f,15.f,20.f,24.f,30.f,36.f,45.f,60.f,90.f,120.f};
}

TEST(offshore_pressure_and_fallout_clip_to_the_bank) {
    for(float fps:rates) {
        veg::Battlefield land(64,64,0,coast(),1);
        land.advance(100,1,fps);
        land.fallbackBlast(offshore,110);
        land.finish();
        CHECK(land.surface.sample(offshore)==veg::Surface::Neutral);
        CHECK(land.surface.sample(beach)!=veg::Surface::Neutral);
        CHECK(land.surface.fallout(offshore,200));
        CHECK(land.surface.burnAt(beach)>.98f);
        const float edge=land.surface.burnAt({322.5f,335,0});
        CHECK(edge>0 && edge<.5f);
        for(float x=2.5f;x<320;x+=5.f) for(float y=2.5f;y<630;y+=5.f)
            CHECK(land.surface.burnAt({x,y,0})==0);
        int arrival=0;
        veg::Vec direction{};
        land.advance(100+land.clock.ticks(15),1,fps);
        CHECK(land.treeHit(tree,100,arrival,direction));
        CHECK(direction.x>0);
        CHECK(!land.treeHit({565,335,0},100,arrival,direction));
    }
}

TEST(shore_trees_use_the_fields_clock_across_skipped_pictures) {
    for(float fps:rates) {
        veg::Battlefield land(64,64,0,coast(),1);
        land.advance(100,1,fps);
        const auto initial=land.surface.ashVersion;
        land.advance(109,1,fps);
        land.beginRadiation();
        CHECK(land.radiation(11,offshore,200,101,300));
        CHECK(land.surface.consumesTree(tree));
        const int expected=101+land.clock.ticks(180);
        CHECK(land.treeConsumptionTick(tree,initial)==expected);
        CHECK(land.treeConsumptionTick({580,335,0},initial)==109+land.clock.ticks(180));
        const auto painted=land.surface.ashVersion;
        land.advance(112,1,fps);
        CHECK(land.treeConsumptionTick(tree,initial)==expected);
        // A later weapon mark must never inherit an old zone's start.
        CHECK(land.treeConsumptionTick(tree,painted)==112+land.clock.ticks(180));
    }
}

TEST(open_water_does_not_spend_grass_pages_or_history) {
    veg::Battlefield land(64,64,0,coast(),1);
    land.advance(100,1);
    const veg::Vec deep{65,335,0};
    std::vector<WeaponMark> marks;
    VegetationEffects::Hit hit{VegetationEffects::Effect::Heavy,95,78,133};
    CHECK(!land.surface.fallout(deep,200));
    CHECK(!land.strike(deep,hit,marks));
    land.finish();
    CHECK(marks.empty() && land.surface.ash.empty() && land.shocks.empty());
    CHECK(land.surface.occupied==0 && land.surface.cacheBytes==0);
    // Shock reaches land even though the permanent core and temporary
    // imprint do not. The centre being wet cannot suppress the wave.
    CHECK(!land.strike({228,335,0},hit,marks));
    land.finish();
    CHECK(land.shocks.size()==1 && marks.empty() && land.surface.occupied==0);
    CHECK(land.strike(offshore,hit,marks));
    CHECK(marks.size()==1);
    veg::Battlefield loaded(64,64,0,coast(),1);
    loaded.restore(marks.front(),0,101,30);
    CHECK(loaded.shocks.empty() && loaded.surface.burnAt(offshore)==0);
    CHECK(land.surface.burnAt(beach)==loaded.surface.burnAt(beach));
}

TEST(water_pulses_merge_and_expire_in_game_seconds) {
    for(float fps:rates) {
        History h;
        h.advance(75,0,fps);
        CHECK(h.add({{4,5,6},1,75,Pressure,true},fps));
        CHECK(h.add({{4,5,6},12,75,Pressure,true},fps));
        CHECK(h.add({{4,5,6},100,75,Pressure},fps));
        CHECK(!h.add({{4,5,6},175,75,Pressure,true},fps));
        CHECK(h.count==1 && h.pulses[0].radius==100);
        h.pulses[0].emitted=true;
        const int life=int(std::ceil(h.pulses[0].lifetime()*fps));
        h.advance(75+life-1,0,fps);
        CHECK(h.count==1 && h.pulses[0].emitted);
        History loaded=h;
        loaded.advance(75+life,0,fps);
        CHECK(loaded.count==0);
        h.advance(75+life-1,1,fps);
        CHECK(!h.count);
    }
}
TEST(water_effect_overrides_and_bounded_history) {
    History h;
    h.advance(200,2,30);
    CHECK(h.add({{1,1,1},10,200,Disabled},30));
    CHECK(!h.add({{1,1,1},10,200,Pressure,true},30));
    CHECK(h.count==1 && h.pulses[0].kind==Disabled);
    CHECK(!h.add({{0,0,0},std::numeric_limits<float>::quiet_NaN(),200,Heat},30));
    CHECK(h.add({{20,20,1},160,200,Pressure},30));
    for(unsigned i=0;i<200;++i) h.add({{float(i)*17,100,0},3,200,Pressure},30);
    CHECK(h.count==History::Capacity);
    CHECK(std::any_of(h.pulses.begin(),h.pulses.end(),[](auto p){return p.radius==160;}));
    h.advance(199,2,30);
    CHECK(h.count==0);
}

TEST(pressure_lifts_the_water_and_preserves_aircraft_payload) {
    Frame frame;
    frame.add({{250,350,4},200,1.3f,1.f,4.f,Pressure});
    frame.prepareCrests();
    CHECK(frame.crestCount==1);
    const auto &c=frame.crests.front();
    CHECK(frame.intersects(4,250,300,380,500));
    CHECK(!frame.intersects(7,250,300,380,500));
    CHECK(!frame.intersects(4,600,300,680,500));
    CHECK(frame.height(250+c.front,350,4)>1);
    CHECK(frame.height(250+c.front-2.35f*c.width,350,4)<0);
    CHECK(frame.height(250+c.front,350,7)==0);
    CHECK(frame.height(250,620,4)==0);
    float packet[WaterAircraftRipple::Registers][4]={};
    packet[1][0]=-160;packet[1][2]=30;
    packet[2][0]=-65;packet[4][0]=2;
    for(int i=0;i<60;++i) frame.add({{250,float(i),4},28,.5f,1,0,Poison});
    CHECK(frame.append(packet,1)==WaterAircraftRipple::MaxEvents);
    CHECK(packet[2][0]==-65 && packet[4][0]==2);
    CHECK(packet[1][0]==-160 && packet[1][2]==450);
    CHECK(packet[5][0]==250 && packet[7][0]==Pressure);
    CHECK(packet[6][0]==c.front && packet[6][1]==c.width);
    CHECK(WaterAircraftRipple::HasAnalyticEvents(packet,3,0));
    CHECK(frame.append(packet,WaterAircraftRipple::MaxEvents)==WaterAircraftRipple::MaxEvents);
}

TEST(heat_merges_before_limiting_the_shared_packet) {
    Frame frame;
    frame.add({{250,350,4},20,1,1,0,Beta});
    frame.add({{150,250,4},12,1,1,0,Heat});
    frame.add({{151,249,4},40,1,1,0,Heat});
    frame.add({{150,250,4},16,1,1,0,Heat});
    frame.add({{150,250,9},16,1,1,0,Heat});
    frame.add({{300,250,4},300,1,1,0,Disabled});
    CHECK(frame.count==3 && frame.events[0].radius==40);
    CHECK(frame.events[1].kind==Beta && frame.events[2].at.z==9);
    frame.prepareCrests();
    CHECK(!frame.crestCount);
    float packet[WaterAircraftRipple::Registers][4]={};
    CHECK(frame.append(packet,0)==3);
    CHECK(packet[0][0]==3 && packet[4][0]==Heat && packet[7][0]==Beta);
    CHECK(packet[3][0]==0 && packet[3][1]==0);
}

TEST(beam_and_steam_keep_their_water_level) {
    CHECK(FireSmokePolicy::dryBeamArt("ParticleUplinkCannon_Magma"));
    CHECK(FireSmokePolicy::dryBeamArt("ParticleUplinkCannon_Fire"));
    CHECK(!FireSmokePolicy::dryBeamArt("ParticleCannonUplink_HitFlare"));
    Frame frame;
    for(int i=0;i<50;++i) frame.vent({float(i%8),2,3},12,.5f);
    CHECK(frame.steamCount==1);
    frame.vent({2,2,8},15,.8f);
    CHECK(frame.steamCount==2);
    for(int i=0;i<150;++i) frame.vent({20.f*i,80,3},14,.8f);
    CHECK(frame.steamCount==frame.steam.size());
}
