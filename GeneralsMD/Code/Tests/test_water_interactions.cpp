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
