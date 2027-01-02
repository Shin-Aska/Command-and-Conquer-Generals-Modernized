#include "test_harness.h"
#include "Platform/WaterInteractions.h"
#include "Platform/WaterImpact.h"
#include "Platform/WaterFlood.h"
#include "Platform/WaterFloodDrift.h"
#include "Platform/NavalDestruction.h"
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
VesselLoss ship(unsigned id) {
    VesselLoss v;
    v.ship=id;
    v.at={125,260,10};
    v.start=100;
    v.size(85,20,40);
    return v;
}
}

TEST(water_projectile_impact_layers_leave_muzzles_wakes_and_land_materials_alone) {
    for(const char *part:{"TankShellImpactWaterWave","SmallArmsImpactWaterBlast",
            "JetAtGMissileImpactWaterSplash","GrenadeExplosionWaterSplashFoam",
            "TacticalMissileImpactWaterSplashParticles"})
        CHECK(impactLayer(part));
    for(const char *other:{"","Water","WaterSplashRing","WaterSplashThrow","TankMuzzleWaterSplash",
            "InfantryOverWaterWave","VehicleOverWaterSplash","GenericInfantryFreefallHitWaterSplash",
            "TankShellImpactDirtBlast","TankShellImpactWaterSplashSmoke","MissileImpactWater"})
        CHECK(!impactLayer(other));
}

TEST(water_ford_hits_require_an_invisible_crossing_near_the_surface) {
    CHECK(atFord("InvisibleBridge",27.72f,27.f));
    CHECK(atFord("InvisibleBridge1x",42.57f,42.f));
    CHECK(atFord("InvisibleBridge12x",41.99f,42.f));
    CHECK(!atFord("BridgeKandaharWide4x",42.f,42.f));
    CHECK(!atFord("InvisibleBridge",47.f,42.f));
    CHECK(!atFord("InvisibleBridge1x",37.f,42.f));
    CHECK(!atFord("InvisibleBridge",std::numeric_limits<float>::quiet_NaN(),42.f));
    CHECK(!atFord("InvisibleBridgeTower",42.f,42.f));
    for(const char *name:{"TankShellImpactDirtBlast","TankShellImpactDirtCloudUpward",
          "SmallArmsImpactDirtSpray","GrenadeExplosionDirtDebris"}) CHECK(dirtImpactLayer(name));
    for(const char *name:{"","TankShellImpactWaterWave","VehicleOverWaterSplash","TankShellExplosionSmoke",
          "InfantryOverWaterWave","ImpactDirtTrack","TankShellImpactFierySparks"}) CHECK(!dirtImpactLayer(name));
}

TEST(water_ford_blast_allows_only_the_deck_lift_at_the_matching_contact) {
    const Point entry{100.f,190.f,42.f},blast{103.f,194.f,44.5f};
    CHECK(!sameImpact(entry,blast,5.f,.1f));
    CHECK(sameFordImpact(entry,blast,5.f,.1f,42.f,42.5f));
    CHECK(!sameFordImpact(entry,blast,5.f,.1f,42.f,42.f));
    CHECK(!sameFordImpact(entry,blast,5.f,.1f,40.f,42.5f));
    CHECK(!sameFordImpact(entry,blast,4.f,.1f,42.f,42.5f));
    CHECK(!sameFordImpact(entry,blast,5.f,.46f,42.f,42.5f));
    CHECK(!sameFordImpact(entry,blast,5.f,-.01f,42.f,42.5f));
}

TEST(water_movement_selects_only_the_known_waves_and_splash_on_the_ford) {
    for(const char *name:{"InfantryOverWaterWave","InfantryOverWaterSplash","VehicleOverWaterWave",
                         "VehicleOverWaterSplash"}) CHECK(wakeLayer(name));
    for(const char *name:{"VehicleOverWaterSplashSmoke","BoatOverWaterWave","RunOnWater",
                         "TankShellImpactWaterWave","WaterSplashThrow"}) CHECK(!wakeLayer(name));
    WaterFord::Deck d{100.f,230.f,42.f,42.f,1.f,0.f,120.f,60.f};
    Point mid{};
    CHECK(fordLane(d,{150,190,42},mid));
    CHECK(mid.x==160 && mid.y==190 && mid.z==42);
    CHECK(fordLane(d,{90,205,41},mid));
    CHECK(!fordLane(d,{65,205,42},mid));
    CHECK(!fordLane(d,{150,240,42},mid));
    CHECK(!fordLane(d,{150,195,51},mid));
    CHECK(fordLane(d,{240,190,42},mid));
    CHECK(!fordLane(d,{241,190,42},mid));
    WaterFord::Deck rotated{100.f,230.f,40.f,44.f,0.f,-1.f,120.f,60.f};
    CHECK(fordLane(rotated,{55,130,42},mid));
    CHECK(mid.x==55 && mid.y==170 && mid.z==42);
    CHECK(!fordLane(rotated,{39,130,42},mid));
}

TEST(naval_losses_follow_their_own_replacement_only) {
    VesselLosses losses;
    CHECK(losses.add(ship(11)) && losses.add(ship(12)));
    CHECK(!losses.add(ship(12)));
    CHECK(!losses.link(13,40,101));
    CHECK(losses.link(12,40,101) && losses.link(11,41,101));
    CHECK(!losses.link(11,42,102)); // another piece of debris
    CHECK(losses.items[0].hull==41 && losses.items[1].hull==40);
    CHECK(losses.link(40,43,105)); // a second stage of the same wreck
    CHECK(losses.items[1].hull==43 && losses.items[1].hullStart==105);
    for(unsigned i=losses.count;i<losses.items.size();++i) CHECK(losses.add(ship(100+i)));
    CHECK(!losses.add(ship(500)));
    losses.items[0].gone=110;
    CHECK(!losses.link(41,42,111));
    auto later=ship(500);
    later.start=120;
    CHECK(losses.add(later) && losses.items[0].ship==500 && losses.items[1].hull==43);
}

TEST(naval_reload_does_not_restart_expired_model_effects) {
    VesselLosses losses;
    CHECK(losses.add(ship(11)));
    CHECK(!losses.link(11,40,99));
    CHECK(losses.link(11,40,152));
    auto &v=losses.items[0];
    CHECK(!v.valid(151) && v.valid(152));
    v.restoredDrawable=37;
    CHECK(!losses.takeEmitterAge(40,639)); // object and drawable IDs are distinct
    const unsigned age=losses.takeEmitterAge(37,639);
    CHECK(age==487 && !losses.takeEmitterAge(37,640));
    WreckEmitterTime smoke{100,450};
    smoke.elapse(45);
    CHECK(smoke.delay==55 && smoke.life==450);
    smoke.elapse(age-45);
    CHECK(!smoke.delay && smoke.life==63);
    smoke.elapse(300);
    CHECK(!smoke.delay && !smoke.life);
    WreckEmitterTime flames{85,480};
    flames.elapse(565);
    CHECK(!flames.delay && !flames.life);
    v.restoredDrawable=37;
    CHECK(losses.link(40,41,800) && !losses.takeEmitterAge(37,810));
}

TEST(naval_destruction_uses_game_seconds_for_immediate_and_animated_deaths) {
    for(float rate:rates) {
        auto fast=ship(3);
        const int end=fast.start+int(std::ceil(.85f*rate));
        CHECK(!fast.advance(end-1,rate,false,0));
        CHECK(fast.advance(end,rate,false,0));
        CHECK(!fast.advance(end+1,rate,false,0));
        CHECK(fast.gone==end);
        CHECK(fast.alive(end,rate));
        CHECK(!fast.alive(end+int(std::ceil(fast.lifetime()*rate)),rate));
        auto animated=ship(4);
        const int last=animated.start+int(std::ceil(5.f*rate));
        CHECK(!animated.advance(last-1,rate,true,0));
        Frame frame;
        animated.draw(frame,last-1,rate,.65f);
        CHECK(!frame.listFor(animated.ship)); // leave the authored roll alone
        CHECK(animated.advance(last,rate,false,0));
        CHECK(!ship(5).alive(100+int(60*rate),rate));
    }
}

TEST(naval_reload_retains_resting_draft_and_submerges_once) {
    for(float rate:rates) {
        auto live=ship(5);
        live.hull=19;
        CHECK(live.descent(0,false)==0 && live.draft==10);
        CHECK(live.descent(0,true)==0); // hulk origin at bed, not surface
        const float halfway=live.descent(-.5f*live.freeboard,true);
        CHECK(std::abs(halfway-.5f)<.0001f);
        const int now=live.start+int(14*rate);
        CHECK(!live.advance(now,rate,true,halfway));
        Frame frame;
        live.draw(frame,now,rate,halfway);
        CHECK(frame.listFor(19) && frame.listFor(19)->roll>0 && frame.listFor(19)->pitch>0);
        CHECK(frame.events[0].kind==Wreck && frame.events[0].hull.after<0);
        auto restored=live;
        const int last=now+int(10*rate);
        CHECK(restored.advance(last,rate,true,restored.descent(-live.freeboard-.01f,true)));
        CHECK(!restored.advance(last+1,rate,false,0));
        const auto after=restored;
        Frame residue;
        after.draw(residue,last+1,rate,2);
        CHECK(residue.listCount==0 && residue.count==1);
        CHECK(residue.events[0].hull.after==1.f/rate && residue.events[0].hull.immersion==1);
    }
}

TEST(naval_fall_uses_only_the_end_of_an_unfinished_impact_timer) {
    for(float rate:rates) {
        auto v=ship(14);
        const int end=v.start+int(15.f*rate);
        const int late=end-int(rate);
        CHECK(v.pendingFall(v.start,rate,end)==0);
        CHECK(v.pendingFall(late,rate,0)==0);
        const float fall=v.pendingFall(late,rate,end);
        CHECK(fall>0 && fall<1 && v.pendingFall(late+1,rate,end)>fall);
        Frame frame;
        v.draw(frame,late,rate,0,fall);
        CHECK(frame.listFor(v.ship) && frame.listFor(v.ship)->drop>0);
        CHECK(frame.events[0].hull.immersion==fall && frame.events[0].hull.after<0);
        CHECK(!v.advance(late,rate,true,0) && v.advance(end,rate,false,0));
        CHECK(v.pendingFall(end,rate,end)==0);
        v=ship(14);
        v.hull=19;
        CHECK(v.pendingFall(late,rate,end)==0);
    }
}

TEST(naval_packet_preserves_aircraft_and_keeps_surface_residue_off_the_bed) {
    using namespace WaterAircraftRipple;
    auto v=ship(7);
    v.heading=1.57079633f;
    v.hull=87;
    v.submerged=true;
    Frame frame;
    v.draw(frame,130,30,.6f);
    CHECK(frame.listCount==0 && frame.count==1);
    float packet[Registers][4]={};
    packet[2][0]=-321;
    CHECK(frame.append(packet,1)==2 && packet[0][1]==0);
    const unsigned j=HeaderRegisters+EventRegisters;
    CHECK(packet[2][0]==-321 && packet[j][0]==v.at.x && packet[j][2]==v.at.z);
    CHECK(std::abs(packet[j+1][0])<.0001f && packet[j+1][1]==1 && packet[j+1][3]==1);
    CHECK(packet[j+2][0]==SubmergedWreck && packet[j+2][1]==.6f && packet[j+2][2]==20);
    frame.add({{825,415,10},40,.5f,1,2,Pressure});
    CHECK(frame.append(packet,1)==3);
    CHECK(packet[0][1]<10.f && packet[0][2]==825 && packet[0][3]==415);
    frame.prepareCrests();
    CHECK(frame.crestCount==0);
}

TEST(naval_snapshot_rejects_bad_ids_sizes_and_timestamps) {
    auto v=ship(9);
    CHECK(v.valid(100) && !v.valid(99));
    CHECK(!ship(0).valid(100) && !ship(~0u).valid(100));
    v.gone=101;
    CHECK(!v.valid(100) && v.valid(101));
    v.gone=98;
    CHECK(!v.valid(101));
    v=ship(9); v.at.z=std::numeric_limits<float>::quiet_NaN();
    CHECK(!v.valid(110));
    v=ship(9); v.heading=std::numeric_limits<float>::infinity();
    CHECK(!v.valid(110));
    v=ship(9); v.halfBeam=-5;
    CHECK(!v.valid(110));
    v=ship(9); v.draft=12345;
    CHECK(!v.valid(110));
    v=ship(9); v.size(10000,5000,800);
    CHECK(v.valid(110) && v.halfLength==160 && v.wave(false)<=115);
    const float large=v.wave(true);
    v.size(0,0,0);
    CHECK(v.valid(110) && v.wave(true)<large);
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

TEST(dam_current_tracks_the_upstream_level_and_the_flood_grid_only) {
    Breach dam{200,300,0,90,35,100};
    float upper=85.f,lower=3.f;
    auto levels=[&](float x,float y,float &z) {
        CHECK(std::abs(x-200)<.001f && std::abs(std::abs(y-300)-35)<.001f);
        z=y>300 ? upper : lower;
        return true;
    };
    for(float rate:rates) {
        const auto f=dam.sample(100+int(2*rate),rate,levels);
        CHECK(f.at.z==upper && f.pool==lower && f.strength==1 && f.age==2 && f.dy<-.99f);
    }
    // Same wall placed the other way round, then the reservoir drains.
    dam.heading=3.14159265f;
    const Breach saved=dam;
    upper=75;
    Frame frame;
    frame.flow=saved.sample(400,30,levels);
    CHECK(frame.flow.at.z==75 && frame.flow.dy<-.99f && frame.flow.age==10);
    float packet[WaterAircraftRipple::Registers][4]={};
    CHECK(frame.append(packet,0)==0);
    CHECK(frame.append(packet,0,&lower)==0);
    CHECK(frame.append(packet,0,&upper)==1 && packet[0][1]==0);
    CHECK(packet[2][2]==upper && packet[3][1]<-.99f && packet[3][3]==10);
    CHECK(packet[4][0]==DamRelease && packet[4][1]==90 && packet[4][2]==0);
    CHECK(frame.append(packet,0,&upper,false,.015625f)==1 && packet[3][3]==9.984375f);
    CHECK(frame.flow.age==10 && frame.flow.presented(12).age==0);
    packet[2][0]=42;
    CHECK(frame.append(packet,1,&lower,true)==2 && packet[2][0]==42);
    CHECK(packet[7][0]==DamRelease && packet[7][2]==1 && packet[7][3]==lower);
    CHECK(frame.append(packet,WaterAircraftRipple::MaxEvents,&upper)==WaterAircraftRipple::MaxEvents);
    lower=upper;
    CHECK(dam.sample(400,30,levels).strength==0);
    CHECK(dam.sample(400,30,[](float,float,float &){return false;}).strength==0);
    CHECK(!dam.valid(99));
    dam.heading=NAN;
    CHECK(!dam.valid(400));
}

TEST(dam_swells_follow_the_flood_and_leave_unraised_cells_alone) {
    const Breach::Flow f{{10,20,124},1,0,150,3,1};
    CHECK(f.lift(144,20,0,11)==0 && f.lift(144,20,-1,11)==0);
    CHECK(f.lift(0,20,37,11)==0 && f.lift(144,940,37,11)==0);
    CHECK(f.lift(3030,20,37,11)==0 && Breach::Flow{}.lift(144,20,37,11)==0);
    const float h=f.lift(144,20,37,11);
    CHECK(std::abs(h)<2 && std::abs(h-f.presented(.02f).lift(144,20,37,11))>.001f);
    Breach::Flow rotated{{10,20,124},0,1,150,3,1};
    CHECK(std::abs(h-rotated.lift(10,154,37,11))<.0001f);
    rotated.age=100;
    CHECK(std::abs(rotated.lift(10,154,37,11))<1.f);
}

TEST(dam_spray_follows_the_lake_only_at_the_breach) {
    Breach::Flow f{{10,20,124},1,0,150,3,1};
    CHECK(f.sprayLift({-2,68,92})==32);
    CHECK(f.sprayLift({-2,26,69})==55);
    CHECK(f.sprayLift({-2,26,128})==0);
    CHECK(f.spraySource({-2,26,128}));
    CHECK(!f.spraySource({-2,26,160}));
    CHECK(f.sprayLift({-2,180,69})==0);
    CHECK(f.sprayLift({-50,26,69})==0);
    f.at.z=110;
    CHECK(f.sprayLift({-2,26,69})==41);
    f.outlet=true;
    CHECK(f.sprayLift({-2,26,69})==0);
    CHECK(!f.spraySource({-2,26,69}));
}

TEST(flood_course_follows_a_bend_and_the_deeper_side_of_a_straight_guide) {
    using namespace WaterFlood;
    const Flow flow{{0,0,110},1,0,50,5,1};
    Channel path;
    path.trace(flow,{{0,0},{225,0},{225,250}},38,[](Vec){return 0.f;});
    const auto first=path.project({100,12}),after=path.project({213,150});
    CHECK(std::abs(first.run-100)<.1f && std::abs(first.lateral-12)<.1f);
    CHECK(after.run>370 && after.run<380 && after.tangent.y>.98f);
    CHECK(std::abs(after.lateral-12)<.1f);
    path.trace(flow,{},38,[](Vec p){return p.y>0 && p.y<90 ? 0.f : 50.f;});
    CHECK(path.project({210,0}).lateral< -15);
    CHECK(std::abs(path.project({0,0}).lateral)<.01f);
    CHECK(path.nodes.size()<100);
}

TEST(flood_route_acceleration_preserves_nearest_segment_through_a_hairpin) {
    using namespace WaterFlood;
    Channel path;
    const Flow flow{{0,0,110},1,0,90,4,1};
    path.trace(flow,{{413,0},{413,137},{-101,137},{-101,400},{210,402}},37,
               [](Vec p){return 21.f+16.f*std::cos(.019f*p.x+.012f*p.y);});
    CHECK(path.reaches.size()>4);
    auto linear=path;
    linear.reaches={{{-2000,-2000},{2000,2000},1,linear.nodes.size()}};
    for(int y=-59;y<=437;y+=13) for(int x=-208;x<=547;x+=17) {
        const Vec p{float(x),float(y)};
        const auto a=path.project(p),b=linear.project(p);
        CHECK(a.run==b.run && a.lateral==b.lateral);
        CHECK(std::abs(a.tangent.norm2()-1)<.001f);
    }
}

TEST(flood_opens_from_the_wall_before_spreading_to_the_sides) {
    using namespace WaterFlood;
    const Grid grid{61,81,{-300,0},{1,0},10,3};
    Flow flow{{0,0,120},0,1,150,1.3f,1};
    Field field;
    int probes=0;
    auto ground=[&](Vec){++probes;return 0.f;};
    auto peak=[](int,int){return 70.f;};
    CHECK(field.update(grid,flow,0,false,peak,ground,false));
    CHECK(probes==0 && field.sample(30,8,0).offset==0);
    CHECK(field.fall(0,0,peak).z>=120.f);
    CHECK(field.update(grid,flow,37,false,peak,ground));
    const int first=probes;
    CHECK(first>grid.w*grid.h);
    const auto middle=field.sample(30,8,70,4),side=field.sample(12,8,70,4);
    CHECK(middle.offset> -13 && side.offset< -46);
    flow.age=6;
    CHECK(field.update(grid,flow,37,false,peak,ground));
    CHECK(probes==first && field.sample(12,8,70,4).offset>side.offset);
    flow.age=3600;
    CHECK(field.update(grid,flow,37,false,peak,ground));
    CHECK(probes==first && std::abs(field.sample(30,8,37).offset)<2);
}

TEST(flood_foam_advects_fades_and_stops_at_dry_ground) {
    WaterFlood::Transport foam;
    foam.resize(9,3);
    for(auto &c:foam.cells) c={{12,0},0,1};
    foam.cells[10].source=1;
    foam.advance(0);
    foam.advance(.09f);
    CHECK(foam.density[10]==1 && foam.density[11]==0);
    foam.cells[10].source=0;
    foam.advance(.17f);
    CHECK(foam.density[10]==0 && foam.density[11]>.9f && foam.density[11]<1);
    CHECK(foam.sample(2,1,2.5f/12.f)>.4f && foam.sample(2,1,2.5f/12.f)<.5f);
    foam.cells[12].wet=0;
    foam.advance(.34f);
    CHECK(foam.density[12]==0 && foam.density[13]==0);
    foam.cells[10].source=1;
    foam.advance(7200);
    CHECK(foam.density[10]==1 && foam.density[11]>.9f && foam.density[13]==0);
    foam.advance(0);
    CHECK(foam.density[10]==0 && foam.density[11]==0);
}

TEST(flood_render_copy_tapers_exposed_banks_and_reconstructs_a_settled_pool) {
    using namespace WaterFlood;
    Grid g{21,41,{100,0},{0,1},10,3};
    Flow flow{{100,100,120},-1,0,110,60,1};
    const auto wet=[](int,int){return 37.f;};
    const auto bed=[](Vec){return 6.f;};
    const Vec point=g.world(3,14);
    CHECK(point.x== -40 && point.y==30);
    CHECK(g.local(point).x==3 && g.local(point).y==14);
    Field field;
    CHECK(field.update(g,flow,37,true,wet,bed));
    CHECK(field.encodeSlope(0x00123456,0,0)==0x80803456u);
    CHECK(field.encodeSlope(0x00123456,20,-20)==0xbfbf3456u);
    const auto core=field.sample(10,8,37);
    CHECK(core.foam>.15f && core.foam<=1 && std::abs(core.offset)<3);
    CHECK(field.sample(0,8,37).offset< -33 && field.sample(20,8,37).offset< -33);
    CHECK(field.sample(1,8,37).offset>field.sample(0,8,37).offset);
    CHECK(field.sample(10,8,0).offset==0 && field.sample(10,8,0).foam==0);
    const auto lip=field.fall(0,0,wet),landing=field.fall(0,1,wet);
    CHECK(lip.z>=120 && landing.z<40 && landing.z>35 && lip.xy.x>landing.xy.x);
    CHECK(field.fall(0,1,[](int,int){return 51.f;}).z>landing.z+13.9f);
    Field reload;
    CHECK(reload.update(g,flow,37,true,wet,bed));
    CHECK(reload.sample(10,8,37).foam==core.foam && reload.sample(10,8,37).offset==core.offset);
    flow.age+=.035f;
    CHECK(field.update(g,flow,37,false,wet,bed));
    CHECK(field.sample(10,8,37).offset!=core.offset);
    flow.outlet=true;
    CHECK(!field.update(g,flow,37,true,wet,bed));
    flow.outlet=false;
    g.cell=0;
    CHECK(!field.update(g,flow,37,true,wet,bed));
}

TEST(flood_collapse_tracks_the_crest_across_each_face_once) {
    for(float fps:rates) {
        FloodCollapse c{{100,200,10},40,20,1.57079633f,13};
        int count=0,centers=0;
        float front=160,level=22;
        const auto water=[&](float,float y,float &z){z=level;return y<=front;};
        const auto spray=[&](Point p,bool center) {
            CHECK(p.y<=front && p.z==level);
            ++count;
            if(center) ++centers;
        };
        CHECK(c.step(13,fps,water,spray) && !count && c.contact<0);
        front=170;
        level=10;
        CHECK(c.step(14,fps,water,spray) && !count);
        level=15;
        CHECK(c.step(15,fps,water,spray) && count==1 && !centers && c.contact==15);
        CHECK(c.foamAt.y==168.f && c.foam(15,fps)==1.f);
        CHECK(c.step(15,fps,water,spray) && count==1);
        front=201;
        CHECK(c.step(16,fps,water,spray) && count==4 && centers==1);
        CHECK(c.foamAt.y==200.f);
        front=240;
        CHECK(c.step(17,fps,water,spray) && count==5 && centers==1);
        CHECK(!c.step(16+int(2*fps),fps,water,spray) && count==5);
    }
}

TEST(flood_collapse_waits_for_delayed_water_and_expires_if_the_bank_stays_dry) {
    FloodCollapse c{{0,0,10},20,10,0,0,22};
    const auto bank=[](float x,float,float &z){z=16;return x>0;};
    const auto raised=[](float,float,float &z){z=24;return true;};
    int count=0;
    const auto spray=[&](Point,bool){++count;};
    CHECK(!c.debrisSource(0,30));
    CHECK(c.step(1,30,bank,spray) && count==1 && c.debrisSource(1,30)==22);
    CHECK(c.step(90,30,bank,spray) && c.foam(90,30)==0 && count==1);
    auto dry=c;
    CHECK(!dry.step(151,30,raised,spray) && count==1);
    CHECK(c.step(103,30,raised,spray) && count==5 && c.foam(103,30)==1.f);
    CHECK(!c.debrisSource(103,30));
    CHECK(!c.step(152,30,raised,spray) && count==5);
}

TEST(flood_foliage_follows_rotated_currents_and_respects_dry_ground_and_shroud) {
    using namespace WaterFlood;
    const Grid grid{49,241,{100,0},{0,1},10,3};
    const Flow flow{{100,240,120},-1,0,110,6,1};
    struct Node { float height,velocity; };
    std::vector<Node> mesh((grid.w+2)*(grid.h+2),{37,0});
    Field field;
    CHECK(!field.foliageGrid().width);
    CHECK(field.update(grid,flow,37,false,[](int,int){return 37.f;},[](Vec){return 6.f;}));
    const auto map=field.foliageGrid();
    CHECK(map.height==128 && map.width>2 && map.width<grid.w);
    const int x=map.width/2,y=15,pitch=map.width+3;
    const Vec p=grid.world(48.f*x/(map.width-1),240.f*y/(map.height-1));
    const auto uv=[&](int i){const auto &row=map.rows[i];return p.x*row[0]+p.y*row[1]+row[2];};
    CHECK(std::abs(uv(0)*(map.width-1)-x)<.001f && std::abs(uv(1)*(map.height-1)-y)<.001f);
    CHECK(map.rows[0][3]==1.f/map.width && map.rows[1][3]==1.f/map.height);
    std::vector<unsigned> pixels(pitch*map.height,0xabababab);
    const auto sample=[&](bool clear) {
        field.foliage(mesh.data(),pixels.data(),pitch,[=](Vec){return clear;});
        CHECK(pixels[y*pitch+map.width]==0xabababab);
        return pixels[y*pitch+x];
    };
    const auto packed=sample(true);
    CHECK(((packed>>16)&255)<15 && std::abs(int((packed>>8)&255)-128)<45);
    const float level=(((packed&255)<<8)+(packed>>24))/64.f-512.f;
    CHECK(std::abs(level-field.current(p,mesh.data()).z)<.5f);
    CHECK((sample(false)&0xffff00)==0x808000);
    for(auto &node:mesh) node.height=0;
    CHECK((sample(true)&0xffff00)==0x808000);
    Field::Current still{{2,0},30,10,16};
    CHECK(still.bend().norm2()==0);
    still.velocity={12,0};
    CHECK(still.bend().x>0 && still.bend().x<1);
    still.rise=0;
    CHECK(still.bend().norm2()==0);
}

TEST(flood_drift_reads_rotated_reduced_currents_and_rejects_standing_water) {
    using namespace WaterFlood;
    const Grid grid{49,241,{100,0},{0,1},10,3};
    Flow flow{{100,240,120},-1,0,110,6,1};
    struct Node { float height,velocity; };
    std::vector<Node> mesh((grid.w+2)*(grid.h+2),{37,0});
    Field field;
    const auto wet=[](int,int){return 37.f;};
    const auto bed=[](Vec){return 6.f;};
    const Vec point=grid.world(24,28);
    CHECK(!field.current(point,mesh.data()).wet());
    CHECK(field.update(grid,flow,37,false,wet,bed));
    const auto water=field.current(point,mesh.data());
    CHECK(water.wet() && water.z>36 && water.z<44);
    CHECK(water.velocity.x< -44 && std::abs(water.velocity.y)<15);
    CHECK(Drift::catches(water,9,Cargo::Tree));
    CHECK(!Drift::catches(water,water.z-1,Cargo::Tree));
    CHECK(!Drift::catches({{},40,37,37},10,Cargo::Vehicle));
    CHECK(!field.current(grid.world(-1,28),mesh.data()).wet());
    CHECK(!field.current(grid.world(24,241),mesh.data()).wet());
    // Contact foam belongs only to the current render. It must not steer
    // the next model, alter wave height, or contaminate foam transport.
    const auto base=field.sample(24,28,37);
    field.contact(point,water.velocity,16,.85f);
    CHECK(field.sample(24,28,37).foam>base.foam);
    const auto withContact=field.current(point,mesh.data());
    CHECK(withContact.z==water.z && (withContact.velocity-water.velocity).norm2()==0);
    CHECK(field.update(grid,flow,37,false,wet,bed));
    CHECK(field.sample(24,28,37).foam==base.foam);
    // Heights move between transport steps. Never follow stale foam over dry land.
    for(auto &node:mesh) node.height=0;
    const auto dry=field.current(point,mesh.data());
    CHECK(!dry.wet() && dry.velocity.norm2()==0);
}

TEST(flood_drift_follows_the_current_and_stays_in_the_flood_at_any_tick_rate) {
    using namespace WaterFlood;
    const auto river=[](Vec p){
        if(p.x>140 || p.y>80) return Field::Current{};
        return Field::Current{p.x<54 ? Vec{60,0} : Vec{0,55},40,24,37};
    };
    for(const auto kind:{Cargo::Tree,Cargo::Infantry,Cargo::Vehicle}) {
        Vec reference;
        for(int hz:{30,15,20,24,45,60}) {
            Drift d;
            d.kind=kind;
            d.extent=kind==Cargo::Tree ? 25 : 11;
            d.release(river(d.at),317);
            d.advance(0.f,river);
            CHECK(d.at.norm2()==0 && d.age==0);
            // Eddies can carry a floating trunk back across x=54 after
            // the turn. Check its path, bank contact and rate consistency.
            float farthest=0;
            for(int i=0;i<hz*3;++i) {
                d.advance(1.f/hz,river);
                farthest=(std::max)(farthest,d.at.x);
                CHECK(river(d.at).wet());
            }
            CHECK(d.valid() && farthest>60 && d.at.y>50 && d.at.y<=80);
            if(hz==30) reference=d.at;
            else CHECK((d.at-reference).norm2()<4.f);
            CHECK(std::abs(d.z-40)<.01f);
            Drift restored=d;
            for(int i=0;i<hz*10;++i) {
                d.advance(1.f/hz,river);
                restored.advance(1.f/hz,river);
                CHECK(d.at.y<=80 && (d.at-restored.at).norm2()==0 && d.heading==restored.heading);
            }
            CHECK(d.done() && d.sink()==1.f);
        }
    }
}

TEST(flood_collapse_keeps_two_distinct_authored_chunks_and_leaves_light_slots_free) {
    CollapseArt art;
    CHECK(!art.forSlot(1) && !art.forSlot(2));
    art.add(2);
    art.add(2);
    CHECK(art.forSlot(1)==2 && !art.forSlot(2));
    art.add(1);
    art.add(3);
    CHECK(art.forSlot(1)==2 && art.forSlot(2)==1);
    CHECK(!art.forSlot(0) && !art.forSlot(3));
}

TEST(flood_fragments_require_moving_raised_water_at_each_release_site) {
    using namespace WaterFlood;
    CHECK(Fragment::count(5)==1 && Fragment::count(25)==2 && Fragment::count(40)==3);
    CHECK(Fragment::count(85)==Fragment::MaxSlots);
    for(unsigned slot=0;slot<Fragment::MaxSlots;++slot) {
        const Fragment f{317,slot};
        const Vec centre{100,200},at=f.site(centre,38.f);
        CHECK((at-centre).norm2()<38.f*38.f && (at-f.site(centre,38.f)).norm2()==0);
        for(unsigned j=0;j<slot;++j) {
            const Fragment other{317,j};
            CHECK((at-other.site(centre,38.f)).norm2()>25.f);
        }
        Drift d;
        CHECK(!f.launch(d,at,10,{{40,0},24,0,12}));
        CHECK(!f.launch(d,at,10,{{40,0},24,14,0}));
        CHECK(!f.launch(d,at,10,{{0,4},24,14,12}));
        CHECK(!f.launch(d,at,10,{{40,0},10,14,12}));
        CHECK(f.launch(d,at,10,{{40,0},24,14,12}));
        CHECK(d.debris() && d.valid() && d.z<24 && d.lifetime()>2.5f);
    }
}

TEST(flood_timber_floats_farther_than_rubble_and_both_sink) {
    using namespace WaterFlood;
    const auto river=[](Vec p) {return p.y< -145 ? Field::Current{} : Field::Current{{0,-46},18,11,14};};
    for(float fps:rates) {
        const Fragment beam{93,0},wall{93,1};
        Drift wood,stone;
        CHECK(beam.launch(wood,{},5,river({})) && wall.launch(stone,{},5,river({})));
        const float heading=wood.heading;
        wood.advance(0,river);
        CHECK(wood.age==0 && wood.at.norm2()==0 && wood.heading==heading);
        for(int i=0;i<5*fps;++i) {
            wood.advance(1.f/fps,river);
            stone.advance(1.f/fps,river);
            CHECK(river(wood.at).wet() && river(stone.at).wet());
        }
        CHECK(wood.heading!=heading && wood.at.y<stone.at.y && stone.at.y< -50);
        CHECK(stone.done() && stone.sink()==1.f && !wood.done());
        wood.advance(4.f,river);
        CHECK(wood.done() && wood.sink()==1.f);
    }
}

TEST(flood_drift_deflects_only_touching_wrecks_and_moves_the_lighter_one_more) {
    using namespace WaterFlood;
    const auto river=[](Vec){return Field::Current{{56,0},40,25,37};};
    Drift light;
    light.kind=Cargo::Vehicle;
    light.extent=10;
    light.z=40;
    light.release(river({}),52);
    Drift heavy=light;
    heavy.extent=18;
    heavy.at.y=32;
    const float dt=1.f/30.f;
    light.deflect(heavy,dt);
    CHECK(heavy.velocity.y==0 && light.velocity.y==0);
    heavy.at.y=17;
    heavy.kind=Cargo::Infantry;
    light.deflect(heavy,dt);
    CHECK(heavy.velocity.y==0 && light.velocity.y==0);
    heavy.kind=Cargo::Vehicle;
    light.deflect(heavy,dt);
    CHECK(heavy.velocity.y>0 && -light.velocity.y>heavy.velocity.y);
    CHECK(heavy.at.y==17 && light.at.y==0);
    for(int tick=0;tick<30;++tick) {
        light.advance(dt,river);
        heavy.advance(dt,river);
        light.deflect(heavy,dt);
    }
    CHECK((heavy.at-light.at).norm2()>26.f*26.f);
    CHECK(heavy.valid() && light.valid());
}

TEST(flood_drift_heavy_wrecks_sink_sooner_and_travel_less_than_light_ones) {
    using namespace WaterFlood;
    const auto river=[](Vec){return Field::Current{{56,0},40,25,37};};
    Drift light;
    light.kind=Cargo::Vehicle;
    light.extent=6;
    light.release(river({}),52);
    Drift heavy=light;
    heavy.extent=20;
    light.advance(3.75f,river);
    for(int i=0;i<75;++i) heavy.advance(.05f,river);
    CHECK(heavy.done() && !light.done() && heavy.at.x<light.at.x);
    heavy.heading=std::numeric_limits<float>::quiet_NaN();
    CHECK(!heavy.valid());
    light.kind=static_cast<Cargo>(255);
    CHECK(!light.valid());
}

TEST(dam_spillway_stays_local_to_the_outlet_before_the_break) {
    Frame f;
    f.flow={{210,300,3},0,-1,75,7,1,true};
    float packet[WaterAircraftRipple::Registers][4]={};
    const float top=124,base=3;
    CHECK(f.append(packet,0,&top)==0 && f.append(packet,0,&top,true)==0);
    CHECK(f.append(packet,0,&base,true)==1 && packet[0][1]==0);
    CHECK(packet[2][3]==210 && packet[3][1]==-1 && packet[4][2]==-1);
    CHECK(f.flow.lift(200,190,20,11)==0);
}

TEST(falling_debris_emits_one_surface_wave_per_splash_without_blast_silt) {
    History h;
    h.advance(100,0,30);
    Pulse p{{110,100,8},46,100,Debris,false,true};
    CHECK(h.add(p,30) && h.add(p,30) && h.count==1);
    CHECK(h.add({p.at,28,100,Pressure},30) && h.count==2);
    p.at.x+=42;
    CHECK(h.add(p,30) && h.count==3);
    const float single=h.visualStrength(0,30);
    h.advance(130,0,30);
    CHECK(h.count==3 && h.visualStrength(0,30)<single && h.pulses[0].emitted);
    Frame f;
    for(unsigned i:{0u,2u})
        f.add({h.pulses[i].at,p.reach(),h.visualStrength(i,30),1,p.lifetime(),Debris});
    f.prepareCrests();
    CHECK(f.crestCount==2 && f.intersects(8,110,100,152,100));
    float packet[WaterAircraftRipple::Registers][4]={};
    CHECK(f.append(packet,0)==2 && packet[0][1]==0);
    CHECK(packet[4][0]==Debris && packet[7][0]==Debris);
    CHECK(packet[3][0]==f.crests[0].front && packet[3][1]==f.crests[0].width);
    CHECK(f.append(packet,0,nullptr,false,.015625f)==2);
    CHECK(packet[3][3]==.984375f && packet[3][0]<f.crests[0].front && f.events[0].seconds==1);
    h.advance(100+int(std::ceil(30*p.lifetime())),0,30);
    CHECK(!h.count);
}

TEST(water_entries_require_a_real_descending_segment) {
    const auto sea=[](float,float,float &z) { z=37; return true; };
    Point p;
    CHECK(!waterCrossing({10,10,180},{10,10,101},sea,p)); // airburst
    CHECK(!waterCrossing({10,10,12},{10,10,39},sea,p)); // surfacing
    CHECK(!waterCrossing({10,10,37},{10,10,10},sea,p)); // already in the water
    CHECK(!waterCrossing({10,10,37},{20,10,37},sea,p));
    CHECK(waterCrossing({10,10,42},{20,12,37},sea,p));
    CHECK(p.x==20 && p.y==12 && p.z==37);
    CHECK(waterCrossing({10,10,42},{50,26,22},sea,p));
    CHECK(p.x==20 && p.y==14 && p.z==37);
    CHECK(!waterCrossing({10,10,42},{std::numeric_limits<float>::quiet_NaN(),26,22},sea,p));
    CHECK(!waterCrossing({10,10,std::numeric_limits<float>::infinity()},{10,26,22},sea,p));
}

TEST(water_entry_checks_the_intersection_even_when_both_endpoints_are_dry) {
    Point p;
    const auto river=[](float x,float,float &z) { z=20; return x>35 && x<65; };
    CHECK(waterCrossing({0,10,40},{100,10,0},river,p));
    CHECK(p.x==50 && p.y==10 && p.z==20);
    CHECK(!waterCrossing({0,10,21},{50,10,0},river,p)); // dry bank at water height
    CHECK(!waterCrossing({0,10,40},{100,10,19},river,p)); // cleared the far bank
    CHECK(!waterCrossing({0,10,40},{100,10,0},[](float,float,float &){ return false; },p));
}

TEST(airburst_pressure_stops_at_the_edge_of_the_blast) {
    CHECK(projectedRadius(50,30)==40);
    CHECK(projectedRadius(50,50)==0);
    CHECK(projectedRadius(50,100)==0);
    CHECK(projectedRadius(50,0)==50);
    CHECK(projectedRadius(50,-25)==50);
}

TEST(nuclear_airburst_projects_one_front_without_a_missile_entry) {
    const auto water=[](float,float,float &z) { z=37; return true; };
    Point entry;
    for(float altitude:{126.91f,98.30f}) {
        CHECK(!waterCrossing({640,640,160},{640,640,altitude},water,entry));
        const float radius=projectedRadius(150,altitude-37);
        CHECK(radius>120 && radius<138);
        History h;
        h.advance(173,0,30);
        CHECK(h.add({{640,640,37},radius,173,Pressure,true},30));
        h.pulses[0].emitted=true;
        CHECK(!h.add({{640,640,37},radius,173,Pressure,true},30));
        CHECK(h.count==1 && h.pulses[0].emitted);
    }
}

TEST(scud_storm_death_weapon_reinforces_each_missile_at_the_surface) {
    const auto carrier=impactProfile(310,96,0,500,7,1,1);
    const auto armed=impactProfile(310,96,0,500,200,1,1);
    CHECK(armed.height>carrier.height && armed.height<=151);
    CHECK(armed.waveRadius>carrier.waveRadius && armed.waveRadius<=armed.spread);
    History h;
    for(int i=0;i<9;++i) {
        const int tick=306+12*i;
        const Point entry{560.f+70*(i%3),580.f+70*(i/3),37};
        const Point blast{entry.x+7,entry.y+1,5};
        h.advance(tick,0,30);
        CHECK(h.add({entry,armed.waveRadius,tick,Pressure,true,true},30));
        h.advance(tick+2,0,30);
        Pulse hit{blast,surfacePressure(60.75f,32),tick+2,Pressure};
        CHECK(anchorPressure(hit,entry,blast,tick+2,armed.waveRadius));
        CHECK(h.add(hit,30));
        CHECK(h.count==unsigned(i+1));
        CHECK(h.pulses[i].start==tick && h.pulses[i].emitted);
        CHECK(h.pulses[i].radius==armed.waveRadius && distance2(h.pulses[i].at,entry)==0);
    }
}

TEST(submerged_pressure_weakens_with_depth_relative_to_the_blast) {
    constexpr float radius=52.5f;
    CHECK(surfacePressure(0,0)==0);
    CHECK(surfacePressure(radius,-5)==radius);
    CHECK(surfacePressure(radius,0)==radius);
    const float deep=surfacePressure(radius,32);
    CHECK(deep>0 && deep<radius*.5f);
    CHECK(surfacePressure(radius,2)>deep);
    CHECK(surfacePressure(radius*2,32)>deep*2);
    CHECK(surfacePressure(radius*2,64)==deep*2);
}

TEST(barrage_entry_and_submerged_detonation_share_one_surface_wave) {
    const Point entry{611,620,37},blast{618,629,5};
    const auto shape=impactProfile(241,85,0,1,50,1,depthFraction(entry.z-blast.z));
    const float radius=shape.waveRadius;
    CHECK(radius>impactProfile(241,85,0,1,50,1).waveRadius);
    for(float fps:rates) {
        History h;
        h.advance(100,0,fps);
        CHECK(h.add({entry,radius,100,Pressure,true,true},fps));
        const int tick=100+int(std::round(.14f*fps));
        h.advance(tick,0,fps);
        Pulse damage{blast,surfacePressure(52.5f,entry.z-blast.z),tick,Pressure};
        CHECK(!anchorPressure(damage,entry,blast,tick-1,radius));
        CHECK(!anchorPressure(damage,entry,{618.5f,629,5},tick,radius));
        CHECK(!anchorPressure(damage,entry,{618,629,6},tick,radius));
        CHECK(damage.radius<radius);
        CHECK(anchorPressure(damage,entry,blast,tick,radius));
        CHECK(h.add(damage,fps));
        CHECK(h.count==1);
        const auto &wave=h.pulses.front();
        CHECK(wave.start==100 && wave.emitted && !wave.fallback);
        CHECK(distance2(wave.at,entry)==0 && wave.at.z==entry.z);
        CHECK(wave.radius==radius && wave.reach()>140 && wave.reach()<160);
        CHECK(wave.lifetime()>3.7f && wave.lifetime()<4.1f);
        h.advance(100+int(3*fps),0,fps);
        CHECK(h.count==1);
        h.advance(100+int(std::ceil(4.1f*fps)),0,fps);
        CHECK(h.count==0);
    }
}

TEST(ballistic_landing_damage_and_late_fx_reinforce_the_water_entry) {
    const Point entry{525.8f,640,37},blast{540,640,5};
    const auto shape=impactProfile(305,145,105,.01f,60,1,1);
    History h;
    h.advance(186,0,30);
    CHECK(h.add({entry,shape.waveRadius,186,Pressure,true,true},30));
    h.advance(189,0,30);
    auto hit=[&](float radius,bool fallback) {
        Pulse p{blast,surfacePressure(radius,entry.z-blast.z),189,Pressure,fallback,true};
        CHECK(anchorPressure(p,entry,blast,189,shape.waveRadius));
        return h.add(p,30);
    };
    CHECK(!hit(1,true));   // body landing
    CHECK(hit(56,false));  // weapon damage
    CHECK(!hit(70,true));  // delayed drawable FX
    CHECK(h.count==1 && h.pulses[0].start==186 && h.pulses[0].emitted);
    CHECK(h.pulses[0].radius==shape.waveRadius);
    CHECK(distance2(h.pulses[0].at,entry)==0 && h.pulses[0].at.z==entry.z);
}

TEST(merging_pressure_cannot_restart_spray_or_suppress_steam) {
    History h;
    const Point at{100,50,10};
    h.advance(22,0,30);
    CHECK(h.add({at,5,22,Pressure,true},30));
    CHECK(h.add({at,22,22,Pressure,true,true},30));
    CHECK(h.count==1 && h.pulses[0].emitted);
    CHECK(h.add({at,55,22,Pressure,false},30));
    CHECK(h.count==1 && h.pulses[0].emitted);
    CHECK(h.add({at,12,22,Heat,false},30));
    CHECK(h.count==1 && !h.pulses[0].emitted && h.pulses[0].kind==Heat);
}

TEST(water_visuals_keep_only_the_local_blast_and_its_new_field) {
    const Point entry{10,30,37},blast{10,18,10};
    CHECK(sameImpact(entry,blast,30,.10f));
    CHECK(sameImpact(entry,entry,30,0));
    CHECK(!sameImpact(entry,{10,18,40},30,.1f)); // above the surface
    CHECK(!sameImpact(entry,{45,18,10},30,.1f)); // moved beyond the splash
    CHECK(!sameImpact(entry,blast,30,.6f));
    CHECK(!sameImpact(entry,blast,30,-.1f));
    CHECK(sameField(7,7,blast,{10,18,11},.04f));
    CHECK(!sameField(7,8,blast,{10,18,11},.04f)); // simultaneous, different producer
    CHECK(!sameField(7,7,blast,{12,18,11},.04f));
    CHECK(!sameField(7,7,blast,{10,18,14},.04f));
    CHECK(!sameField(7,7,blast,blast,.3f));
}

TEST(impact_silt_fades_out_before_deep_water) {
    for(float depth:{-1.f,0.f,12.f,16.f,32.f,std::numeric_limits<float>::quiet_NaN()})
        CHECK(shallowSilt(depthFraction(depth))==0);
    CHECK(shallowSilt(depthFraction(3.25f))==1);
    CHECK(shallowSilt(depthFraction(4.f))==1);
    CHECK(shallowSilt(depthFraction(8.f))==.5f);
}

TEST(water_fire_hands_off_to_steam_once_in_game_time) {
    for(float depth:{-1.f,0.f,std::numeric_limits<float>::quiet_NaN()}) {
        const auto dry=quench(depth,1.f);
        CHECK(dry.flame==1 && dry.steam==0);
    }
    CHECK(quench(27.f,.2f).flame==1);
    CHECK(quench(27.f,.55f).steam>.9f && quench(27.f,.55f).flame>0);
    CHECK(quench(27.f,.8f).flame==0 && quench(27.f,.8f).steam>.9f);
    CHECK(quench(3.25f,.8f).flame>.9f);
    CHECK(quench(3.25f,1.5f).flame>quench(10.f,1.5f).flame);
    CHECK(quench(27.f,2.1f).steam==0);
    for(float rate:rates) {
        float previous=1;
        for(int tick=0;tick<=5*rate;++tick) {
            const float age=tick/rate;
            const auto response=quench(27.f,age);
            CHECK(response.flame>=0 && response.flame<=previous);
            CHECK(response.steam>=0 && response.steam<=1);
            if(age>=.8f) CHECK(response.flame==0);
            previous=response.flame;
        }
    }
}

TEST(water_radiation_settles_without_erasing_the_hazard) {
    const auto dry=radiationMist(0,1,30,.35f,.7f);
    CHECK(dry.height==1 && dry.density==.35f && dry.release==.7f);
    const auto plume=radiationMist(27,.35f,30,.1f,1.f);
    CHECK(plume.height==1 && plume.density>0 && plume.release==1);
    const auto shallow=radiationMist(3.25f,4,30,1,0);
    const auto deep=radiationMist(27,4,30,1,0);
    CHECK(deep.height<shallow.height && shallow.height<1 && deep.height>.2f);
    CHECK(deep.density<shallow.density && shallow.density<1 && deep.density>.4f);
    CHECK(deep.release==0);
    CHECK(radiationMist(27,28,30,1,0).height==deep.height);
    for(float lifetime:{.25f,2.5f,30.f}) {
        const auto mist=radiationMist(27,.7f*lifetime,lifetime,1,0);
        CHECK(mist.height==deep.height && mist.density==deep.density);
    }
}

TEST(water_spray_fades_through_haze_along_the_actual_view_ray) {
    SprayHaze haze{{0,0,10},.05f,.1f,1.f};
    const Point eye{0,-80,10};
    CHECK(haze.coverage({0,-25,10},eye)==0);
    CHECK(haze.coverage({0,25,10},eye)>.99f);
    CHECK(haze.coverage({0,25,10},{0,80,10})==0);
    CHECK(haze.coverage({0,25,32},{0,-80,60})==0);
    CHECK(haze.coverage({0,0,10},eye)>.49f && haze.coverage({0,0,10},eye)<.51f);
    CHECK(haze.coverage(eye,eye)==0);
    haze.density=.25f;
    CHECK(haze.coverage({0,25,10},eye)>.24f && haze.coverage({0,25,10},eye)<=.25f);
    haze.density=0;
    CHECK(haze.coverage({0,25,10},eye)==0);
    CHECK(sprayVisibility(0,0)==1);
    CHECK(sprayVisibility(0,.6f)<sprayVisibility(0,.1f));
    CHECK(sprayVisibility(.8f,.6f)<sprayVisibility(0,.6f));
    CHECK(sprayVisibility(1,100.f)>0);
}

TEST(water_spray_uses_measured_speed_drop_and_inertia_with_bounded_mod_inputs) {
    const auto low=impactProfile(125,55,20,.01f,10,1);
    const auto high=impactProfile(125,55,140,.01f,10,1);
    const auto fast=impactProfile(300,55,140,.01f,10,1);
    const auto heavy=impactProfile(300,55,140,4,10,1);
    const auto broad=impactProfile(300,55,140,4,50,1);
    CHECK(low.height<high.height && high.height<fast.height && fast.height<heavy.height);
    CHECK(heavy.height<broad.height && heavy.spread<broad.spread);
    CHECK(low.carry>fast.carry);
    CHECK(impactProfile(300,0,120,1,15,1).carry==0);
    CHECK(impactProfile(50,400,5,1,15,1).height<impactProfile(400,50,5,1,15,1).height);
    const auto huge=impactProfile(1.e8f,1.e8f,1.e8f,1.e8f,1.e8f,8,1);
    CHECK(huge.height<155 && huge.spread<90 && huge.duration<2.5f);
}

TEST(deep_water_lifts_heavy_warhead_spray_and_bounds_the_wave_by_its_spread) {
    for(float radius:{60.f,100.f}) {
        const auto shallow=impactProfile(182,107,0,1,radius,1);
        const auto deep=impactProfile(182,107,0,1,radius,1,1);
        CHECK(deep.height>shallow.height && deep.height<=151);
        CHECK(deep.duration>shallow.duration && std::abs(deep.gravity()-shallow.gravity())<.01f);
        CHECK(deep.spread==shallow.spread && deep.carry==shallow.carry);
        CHECK(deep.waveRadius>shallow.waveRadius && deep.waveRadius<=deep.spread);
    }
    const auto shell=impactProfile(241,85,0,1,50,1);
    const auto deep=impactProfile(241,85,0,1,50,1,1);
    CHECK(deep.height==shell.height && deep.duration==shell.duration);
}

TEST(artillery_spray_keeps_normal_flight_time_at_double_speed) {
    const auto barrage=[](float speed) { return impactProfile(240,88,0,1,50,speed); };
    const float normal=barrage(1).duration;
    CHECK(barrage(.5f).duration==normal);
    CHECK(std::abs(barrage(1.25f).duration-normal*1.08f)<1.e-5f);
    CHECK(std::abs(barrage(1.5f).duration-normal*1.16f)<1.e-5f);
    CHECK(barrage(2).duration*.5f==normal);
    CHECK(impactProfile(450,120,100,1,100,2,1).duration<=2.4f);
}

TEST(spray_arc_returns_to_the_water_and_stays_readable_at_double_speed) {
    const auto normal=impactProfile(270,140,65,1,25,1);
    const auto fast=impactProfile(270,140,65,1,25,2);
    CHECK(normal.height==fast.height && normal.spread==fast.spread && normal.carry==fast.carry);
    CHECK(normal.waveRadius==fast.waveRadius);
    CHECK(fast.duration*.5f==normal.duration);
    for(float fps:rates) for(const auto &shot:{normal,fast}) {
        float z=0,peak=0,velocity=shot.launch(fps)/fps;
        int ticks=0;
        do {
            velocity+=shot.gravity()/(fps*fps);
            z+=velocity;
            peak=(std::max)(peak,z);
            ++ticks;
        } while(z>0 && ticks<4*fps);
        CHECK(std::abs(peak-shot.height)<.02f*shot.height);
        CHECK(std::abs(ticks-shot.duration*fps)<=1.001f);
        CHECK(z<=0 && velocity<0);
    }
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
    CHECK(packet[0][2]-packet[0][1]>0); // The rotor does not disturb the bed.
    CHECK(packet[0][3]+packet[0][1]<450); // The wave outruns its silt.
    CHECK(packet[2][0]==-65 && packet[4][0]==2);
    CHECK(packet[1][0]==-160 && packet[1][2]==450);
    CHECK(packet[5][0]==250 && packet[7][0]==Pressure);
    CHECK(packet[6][0]==c.front && packet[6][1]==c.width);
    CHECK(WaterAircraftRipple::HasAnalyticEvents(packet,3,0));
    packet[0][0]=0;
    CHECK(frame.append(packet,WaterAircraftRipple::MaxEvents)==WaterAircraftRipple::MaxEvents);
    CHECK(packet[0][0]==WaterAircraftRipple::MaxEvents && packet[0][1]==0 && packet[2][0]==-65);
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
    CHECK(packet[0][1]>=80.5f && packet[0][1]<81);
    CHECK(packet[0][2]==190.5f && packet[0][3]==289.5f);
    CHECK(packet[0][0]==3 && packet[4][0]==Heat && packet[7][0]==Beta);
    CHECK(packet[3][0]==0 && packet[3][1]==0);
    CHECK(Frame{}.append(packet,0)==0 && packet[0][1]==0);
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

TEST(nuclear_pigment_reaches_shallows_without_igniting_them) {
    using veg::Surface;
    CHECK(Surface::seabed(0)==255);
    CHECK(Surface::seabed(40)==1);
    CHECK(Surface::seabed(std::numeric_limits<float>::quiet_NaN())==1);
    const auto shallow=Surface::seabed(3), mid=Surface::seabed(18);
    CHECK(1<mid && mid<shallow);
    auto cells=coast();
    for(auto &c:cells) if(c) c=shallow;
    Surface shore(64,64,0,cells);
    CHECK(shore.fallout(offshore,200));
    CHECK(shore.burnAt({322.5f,335,0})>.98f);
    CHECK(shore.consumesTree(beach) && !shore.consumesTree(offshore));
    CHECK(!shore.fallout(offshore,200));

    // Paint a fully submerged strike at two depths. Only the sparse
    // permanent atlas changes, never the active heat or tree mask.
    unsigned previous=0;
    for(uint8_t depth:{mid,shallow}) {
        Surface bed(64,64,0,std::vector<uint8_t>(64*64,depth));
        CHECK(!bed.touchesLand(offshore,200));
        bed.setVisibility(std::vector<uint8_t>(64*64,0));
        CHECK(!bed.fallout(offshore,200));
        bed.setVisibility({});
        CHECK(bed.fallout(offshore,200));
        unsigned stain=0;
        for(const auto &tile:bed.ash) for(auto pixel:tile.pixels)
            stain=(std::max)(stain,(pixel>>16)&255u);
        CHECK(stain>previous);
        previous=stain;
        CHECK(bed.sample(offshore)==Surface::Neutral && !bed.consumesTree(offshore));
        CHECK(!bed.occupied && !bed.cacheBytes);
        Surface loaded(64,64,0,std::vector<uint8_t>(64*64,depth));
        CHECK(loaded.fallout(offshore,200));
        CHECK(loaded.ash.size()==bed.ash.size() && loaded.directory==bed.directory);
        for(unsigned i=0;i<loaded.ash.size() && i<bed.ash.size();++i)
            CHECK(loaded.ash[i].pixels==bed.ash[i].pixels);
    }
}

TEST(visible_weapon_scars_replay_cold_on_the_seabed) {
    using veg::Surface;
    using VegetationEffects::Effect;
    for(auto kind:{WeaponMark::Scud,WeaponMark::Beta,WeaponMark::Gamma,WeaponMark::Demolition,
                   WeaponMark::Beam,WeaponMark::Heavy,WeaponMark::Heat}) {
        std::vector<uint8_t> cells(64*64,Surface::seabed(6));
        veg::Battlefield live(64,64,0,cells,1), loaded(64,64,0,cells,1);
        std::vector<WeaponMark> marks;
        live.advance(100,1);
        const VegetationEffects::Hit hit{kind==WeaponMark::Heat ? Effect::Flame : Effect::Heavy,70,42,90,kind};
        if(kind==WeaponMark::Beam) live.impact({315,335,18,kind,21},77,true,marks);
        else CHECK(live.strike(offshore,hit,marks));
        live.finish();
        CHECK(marks.size()==1 && marks[0].kind==kind);
        CHECK(!live.surface.ash.empty() && live.surface.burnAt(offshore)==0);
        CHECK(live.surface.sample(offshore)==Surface::Neutral && live.surface.occupied==0);
        CHECK(live.contacts.empty() && live.shocks.empty() && live.scorches==0 && live.blasts==0);
        CHECK(live.flameAt(offshore)==Effect::Off);
        if(marks.empty()) continue;
        loaded.restore(marks[0],0,101,30);
        CHECK(loaded.surface.directory==live.surface.directory);
        CHECK(loaded.surface.ash.size()==live.surface.ash.size());
        for(size_t i=0;i<loaded.surface.ash.size() && i<live.surface.ash.size();++i)
            CHECK(loaded.surface.ash[i].pixels==live.surface.ash[i].pixels);
        CHECK(loaded.shocks.empty() && loaded.contacts.empty() && loaded.fires.empty());
        for(const auto &pulse:loaded.beamPulses) CHECK(!pulse.visible);
    }
}

TEST(seabed_uses_the_impact_tick_between_draws) {
    using VegetationEffects::Effect;
    const std::vector<uint8_t> cells(64*64,veg::Surface::seabed(6));
    for(float fps:rates) {
        veg::Battlefield live(64,64,0,cells,1), loaded(64,64,0,cells,1);
        std::vector<WeaponMark> marks;
        live.advance(100,1,fps);
        CHECK(live.strike(offshore,{Effect::Heavy,70,26,90,WeaponMark::Heavy},marks,104));
        live.impact({215,335,18,WeaponMark::Beam,21},77,true,marks,105);
        CHECK(live.tick==100);
        CHECK(marks.size()==2);
        if(marks.size()!=2) continue;
        CHECK(marks[0].tick==104 && marks[1].tick==105);
        auto saved=marks;
        loaded.restore(saved[0],0,106,fps);
        loaded.restore(saved[1],1,106,fps);
        // A later band of the same blast arrives at the merge boundary.
        const int frame=104+live.clock.ticks(9);
        const VegetationEffects::Hit band{Effect::Heavy,70,42,90,WeaponMark::Heavy};
        live.advance(frame,1,fps);
        loaded.advance(frame,1,fps);
        CHECK(live.strike(offshore,band,marks,frame));
        CHECK(loaded.strike(offshore,band,saved,frame));
        CHECK(marks.size()==2 && saved.size()==2);
        CHECK(marks[0].radius==42 && saved[0].radius==42);
        CHECK(marks[0].tick==104 && saved[0].tick==104);
    }
}

TEST(temporary_blast_marks_cross_the_bank_and_fade_after_reload) {
    using veg::Surface;
    using VegetationEffects::Effect;
    auto cells=coast();
    for(auto &c:cells) if(c) c=Surface::seabed(4);
    // The Hurricane scatters small charges on both sides of the beach.
    const auto charge=VegetationEffects::resolve({Effect::Blast,15,20},"ClusterCharge");
    const veg::Vec sand{325,335,0}, submerged{265,335,0};
    for(float fps:rates) {
        veg::Battlefield live(64,64,0,cells,1), restored(64,64,0,cells,1);
        std::vector<WeaponMark> permanent;
        live.advance(100,1,fps);
        CHECK(!live.strike(sand,charge,permanent));
        CHECK(!live.strike(submerged,charge,permanent));
        live.finish();
        CHECK(live.shocks.size()==1 && live.blasts==2);
        CHECK(permanent.empty() && live.surface.ash.empty() && live.contacts.empty());
        CHECK(live.surface.sample(sand)!=Surface::Neutral);
        const int quiet=100+live.clock.ticks(120);
        live.advance(quiet,1,fps);
        live.finish();
        veg::Motion saved;
        live.capture(saved);
        CHECK(saved.stamps.size()==2 && saved.waves.empty());
        CHECK(restored.resume(saved,quiet,fps));
        restored.advance(quiet,1,fps);
        restored.finish();
        for(auto p:{offshore,submerged}) {
            const auto ink=live.surface.sample(p);
            CHECK(((ink>>16)&255)>0);
            CHECK((ink&0xff00ffffu)==Surface::Neutral); // No heat or flattened plants.
            CHECK(live.surface.burnAt(p)==0 && !live.surface.consumesTree(p));
            CHECK(restored.surface.sample(p)==ink);
        }
        CHECK(restored.surface.sample({295,335,0})==Surface::Neutral);
        CHECK(restored.shocks.empty() && restored.contacts.empty());
        restored.advance(100+live.clock.ticks(30*22),1,fps);
        restored.finish();
        const auto faded=restored.surface.sample(submerged);
        CHECK(faded>Surface::Neutral && faded<live.surface.sample(submerged));
        restored.advance(100+live.clock.ticks(30*33),1,fps);
        restored.finish();
        CHECK(restored.surface.occupied==0 && restored.surface.cacheBytes==0);
    }
}

TEST(only_blast_pigment_reaches_visible_shallows) {
    using veg::Surface;
    const veg::Vec center{265,335,0};
    auto pigment=[&](uint8_t depth) {
        Surface bed(64,64,0,std::vector<uint8_t>(64*64,depth));
        CHECK(!bed.impact(Surface::Scorch,center,20,1));
        bed.impact(Surface::Blast,center,20,1);
        bed.update(1);
        if(depth==1) CHECK(bed.occupied==0);
        return (bed.sample(center)>>16)&255;
    };
    const auto shallow=pigment(Surface::seabed(3)), deeper=pigment(Surface::seabed(22));
    CHECK(shallow>deeper && deeper>0);
    CHECK(pigment(Surface::seabed(45))==0);
    CHECK(pigment(1)==0); // Water without Modern bed marks.
}

TEST(recoverable_heavy_blast_respects_the_brush_limit_and_water_setting) {
    using veg::Surface;
    using VegetationEffects::Effect;
    std::vector<uint8_t> cells(64*64,Surface::seabed(6));
    veg::Battlefield live(64,64,0,cells,1);
    std::vector<WeaponMark> permanent;
    // A mod can opt a large warhead out of permanent damage.
    const auto hit=VegetationEffects::resolve({Effect::Blast,500,110},"Bomb",{Effect::Heavy,0,0});
    live.advance(100,1);
    CHECK(!live.strike(offshore,hit,permanent));
    live.finish();
    CHECK(live.surface.sample(offshore)!=Surface::Neutral && permanent.empty());
    CHECK(live.surface.sample({380,335,0})==Surface::Neutral);
    CHECK(live.shocks.empty() && live.surface.ash.empty());
    veg::Motion saved;
    live.capture(saved);
    CHECK(saved.stamps.size()==1);
    veg::Battlefield disabled(64,64,0,std::vector<uint8_t>(64*64,1),1);
    CHECK(disabled.resume(saved,101,30));
    disabled.advance(101,1);
    disabled.finish();
    CHECK(disabled.surface.occupied==0 && disabled.surface.cacheBytes==0);
}

TEST(seabed_ignores_hidden_deep_and_heat_only_contacts) {
    using veg::Surface;
    using VegetationEffects::Effect;
    const VegetationEffects::Hit heavy{Effect::Heavy,90,24,150};
    std::vector<WeaponMark> marks;
    auto cells=std::vector<uint8_t>(64*64,Surface::seabed(48));
    // The pressure front can reach this shelf, but the scar cannot.
    for(int y=0;y<64;++y) for(int x=38;x<64;++x) cells[y*64+x]=Surface::seabed(4);
    veg::Battlefield field(64,64,0,cells,1);
    field.advance(100,1);
    CHECK(!field.strike(offshore,heavy,marks));
    field.impact({315,335,18,WeaponMark::Beam,21},77,true,marks);
    const veg::Vec shelf{435,335,0};
    CHECK(!field.strike(shelf,{Effect::Flame,30},marks));
    field.finish();
    CHECK(marks.empty() && field.surface.ash.empty() && field.surface.occupied==0);
    field.surface.setVisibility(std::vector<uint8_t>(64*64,0));
    CHECK(!field.strike(shelf,{Effect::Blast,50,0,52.5f},marks));
    CHECK(!field.strike(shelf,heavy,marks));
    field.impact({435,335,18,WeaponMark::Beam,21},77,true,marks);
    field.finish();
    CHECK(marks.empty() && field.surface.ash.empty() && field.surface.occupied==0);
}

TEST(barrage_foam_follows_game_time_and_nearby_pressure_only) {
    for(float fps:rates) {
        History h;
        h.advance(100,0,fps);
        CHECK(h.add({{20,55,3},52.5f,100,Pressure},fps));
        const auto wave=h.pulses.front();
        CHECK(wave.lifetime()>3.8f && wave.reach()>150.f);
        const float single=h.visualStrength(0,fps);
        CHECK(h.add({{30,55,8},52.5f,100,Pressure},fps));
        CHECK(h.add({{900,55,3},52.5f,100,Pressure},fps));
        CHECK(h.add({{30,55,3},32,100,Heat},fps));
        const int time=100+int(std::ceil(.4f*fps));
        h.advance(time,0,fps);
        CHECK(h.visualStrength(0,fps)==single);
        CHECK(h.add({{40,55,3},52.5f,time,Pressure},fps));
        CHECK(h.visualStrength(0,fps)==single);
        h.advance(time+int(std::ceil(.3f*fps)),0,fps);
        const float reduced=h.visualStrength(0,fps);
        CHECK(reduced>.7f*single && reduced<.9f*single);
        History loaded=h;
        loaded.advance(h.tick,0,fps);
        CHECK(loaded.visualStrength(0,fps)==reduced);
        loaded.advance(100+int(std::ceil(wave.lifetime()*fps)),0,fps);
        CHECK(loaded.count==1 && loaded.visualStrength(0,fps)==single);
    }
}

TEST(barrage_packet_keeps_both_centres_ages_and_bounds) {
    using namespace WaterAircraftRipple;
    for(unsigned waves:{24u,32u}) {
        Frame f;
        for(unsigned i=0;i<waves;++i)
            f.add({{float(i)*100,27,6},120.f-i,1.f-i*.01f,i*.1f,4.f,Pressure});
        float packet[Registers][4]={};
        CHECK(f.append(packet,0)==MaxEvents);
        CHECK(packet[1][0]==-120 && packet[1][2]==100*(waves-1)+120-(waves-1));
        CHECK(packet[0][2]-packet[0][1]>-40 && packet[0][3]==27);
        for(unsigned i=0;i<waves;++i)
            CHECK(std::abs(f.events[i].at.x-packet[0][2])+f.events[i].bedRadius()<=packet[0][1]);
        unsigned n=0;
        for(unsigned i=0;i<MaxEvents;++i) {
            const unsigned j=HeaderRegisters+i*EventRegisters;
            auto a=packet[j], b=packet[j+1], c=packet[j+2];
            const auto &p=f.events[n++];
            CHECK(a[0]==p.at.x && a[2]==6 && a[3]==p.radius && c[0]==Pressure);
            if(c[3]>0) {
                const auto &q=f.events[n++];
                CHECK(c[1]==p.progress() && c[2]==p.strength && c[3]==q.strength);
                CHECK(b[0]==q.at.x && b[1]==q.at.y && b[2]==q.radius && b[3]==q.progress());
            } else {
                CHECK(b[0]==p.front() && b[1]==p.width() && b[2]==p.strength && b[3]==p.seconds);
            }
        }
        CHECK(n==waves);
    }
}

TEST(barrage_shares_slots_only_on_the_same_water_level) {
    using namespace WaterAircraftRipple;
    Frame f;
    f.add({{20,30,6},200,1,.1f,4,Pressure});
    f.add({{50,20,9},150,1,.2f,4,Pressure});
    f.add({{90,50,6},125,1,.3f,4,Pressure});
    f.add({{35,70,6},60,.7f,1,6,Radiation});
    float packet[Registers][4]={};
    const unsigned used=MaxEvents-3, j=HeaderRegisters+EventRegisters*used;
    packet[2][0]=-501; packet[4][3]=1;
    CHECK(f.append(packet,used)==MaxEvents);
    CHECK(packet[2][0]==-501 && packet[4][3]==1);
    CHECK(packet[j][2]==6 && packet[j+1][0]==90 && packet[j+2][3]==1);
    CHECK(packet[j+3][2]==9 && packet[j+5][3]==0);
    CHECK(packet[j+8][0]==Radiation && packet[j+8][3]==0);
}

TEST(offshore_nuclear_scars_do_not_reserve_ground_fire_slots) {
    auto cells=coast();
    for(auto &c:cells) if(c) c=veg::Surface::seabed(6);
    veg::Battlefield land(64,64,0,cells,1);
    land.advance(100,1);
    land.beginRadiation();
    for(unsigned i=1;i<=veg::MaxRadiationZones;++i)
        CHECK(!land.radiation(i,{140,300,0},125,100,1000));
    CHECK(!land.surface.ash.empty() && land.radiationZones.empty());
    CHECK(land.contacts.empty() && land.scorches==0);
    const auto revision=land.surface.ashVersion;
    land.advance(190,1);
    land.beginRadiation();
    CHECK(!land.radiation(1,{140,300,0},125,100,1000));
    CHECK(land.surface.ashVersion==revision && land.contacts.empty());
    CHECK(land.radiation(98,offshore,200,190,1100));
    CHECK(land.radiationZones.size()==1 && land.contacts.size()==1);
}
