#include "Artwork.h"
#include "Tour.h"
#include <stdexcept>
#include <cstdio>

namespace veg {
void verifyInteractions() {
    auto require=[](bool ok,const char* why) {
        if(!ok) throw std::runtime_error(std::string("Interaction check failed: ")+why);
    };
    // At distant LODs the leaf and shadow filters reach into the top
    // and bottom of the unused tile. Its white border must survive.
    {
        const auto atlas=artwork::atlas();
        using namespace artwork;
        for(int y=1;y<Side-1;++y) for(int x=1;x<Side-1;++x) {
            if(std::min({x,y,Side-1-x,Side-1-y})>=Guard) continue;
            int index=(FilterPad/Across*Side+y)*AtlasSize+FilterPad%Across*Side+x;
            require(atlas[index]==0xffffffffu,"leaf filter border");
        }
    }
    // The preview must draw the 1.2.1 shoot mesh and separate leaf pairs.
    // A distance change may drop whole leaves, never half a folded blade.
    {
        using namespace artwork;
        const auto pixels=shrubAtlas();
        require(pixels.size()==ShrubWidth*ShrubHeight,"shrub atlas size");
        for(unsigned cell=0;cell<2*ShrubColumns;++cell) {
            int opaque=0;
            for(unsigned y=0;y<ShrubCell;++y) for(unsigned x=0;x<ShrubCell;++x) {
                const Pixel p=pixels[((cell/ShrubColumns)*ShrubCell+y)*ShrubWidth+(cell%ShrubColumns)*ShrubCell+x];
                opaque+=unsigned(p>>24)>127;
                for(int shift:{0,8,16}) require(((p>>shift)&255)<=(p>>24),"shrub atlas alpha");
            }
            if(cell<FirstPattern || cutout(Pattern(cell-FirstPattern)))
                require(opaque>2000 && opaque<62000,"empty or solid shrub cutout");
            else require(opaque==ShrubCell*ShrubCell,"gap in a solid plant texture");
        }
        for(int type=Bush;type<=Fern;++type) {
            unsigned body=0;
            auto mesh=type==Fern?fern():shrub(Model(type),body);
            require(!mesh.indices.empty() && !mesh.vertices.empty(),"missing undergrowth mesh");
            for(auto index:mesh.indices) require(index<mesh.vertices.size(),"undergrowth index");
            for(const auto& v:mesh.vertices)
                require(v.u>=0 && v.u<=1 && v.v>=0 && v.v<=1 &&
                        std::isfinite(dot(v.position,v.position)),"shrub leaf bounds");
            // The paired-leaf detail rule belongs to the original shoots only.
            if(type>=SeaOats) continue;
            const unsigned total=unsigned(mesh.indices.size());
            require(body && total>body && shrubIndices(body,total,35)==total &&
                    shrubIndices(body,total,500)==body && (shrubIndices(body,total,250)-body)%12==0,
                    "shrub detail selection");
        }
    }
    Scene s("");
    s.trees.clear();
    for(auto& c:s.cells) {c.height=2;c.grass=true;}
    for(float x:{-25.f,-5.f,15.f,35.f,55.f,75.f}) s.trees.push_back({x,5,0,0});
    // The stream divides two patches of equally flammable ground.
    for(int y=0;y<s.height;++y) {
        Cell& c=s.cells[y*s.width+s.cell(45)];c.water=true;c.grass=false;
    }
    const Vec origin{5,5,2},water{45,5,2};
    const View view({5,5,140,22,38},2,16.f/9);
    Vec point;
    require(s.pick(view,0,0,point) && distance2(point,origin)<.01f,"terrain picking");
    Interactions w(s);
    require(!w.blast(water) && !w.ignite(water) && !w.build(water) && !w.vehicle(water,origin),"submerged event");
    require(w.blast(origin,44),"blast start");
    w.advance(60);
    require(!w.activeContacts() && !w.burning && w.flames.empty(),"shockwave ignited foliage");
    require(w.totals.knocked==4 && !w.burning,"blast radius");
    for(const Tree& t:w.trees) if(t.landed)
        require(dot(t.dir,t.root-origin)>0 && t.angle>1.1f && t.angle<1.6f,"outward fall");
    require(w.surface.sample(origin)!=Surface::Neutral && w.surface.sample(water)==Surface::Neutral,"blast mask");
    w.advance(80*Hertz);
    require(!w.surface.occupied && w.trees[1].growth==1 && !w.trees[1].landed,"blast recovery");

    w.reset();
    require(w.blast(origin,44,Impulse::Pressure),"pressure wave");
    artwork::Frame wave;
    for(int i=0;i<3*Hertz;++i) {
        w.advance();
        wave.compose(w,view);
        require(wave.emitters.empty() && !w.activeContacts() && !w.burning && w.flames.empty(),
                "pressure wave left fire");
        for(const auto& q:wave.sprites)
            require(q.tile==artwork::Shadow || q.tile==artwork::Dust,"hot shockwave particle");
        wave.compose(w,view,1,true);
        require(wave.emitters.empty(),"snow pressure wave left heat or smoke");
        int clumps=0;
        for(const auto& q:wave.sprites) {
            if(q.tile==artwork::Streak) ++clumps;
            else require(q.tile==artwork::Shadow || q.tile==artwork::Dust,"hot snow particle");
        }
        if(i==10) require(clumps>0 && clumps<=118,"missing or excessive snow spray");
        if(i>=2*Hertz) require(clumps==0,"airborne snow did not settle");
        if(i==2) require(w.surface.sample({25,5,2})==Surface::Neutral,"grass bent ahead of wave");
        if(i==10) {
            Pixel gust=w.surface.sample(origin);
            require(gust!=Surface::Neutral && !(gust>>16),"pressure wave scorched grass");
            require(w.surface.sample({25,5,2})!=Surface::Neutral,"missing pressure front");
        }
    }
    require(w.totals.knocked==4 && w.trees[1].landed,"missing pressure knockdown");

    w.reset();
    require(w.ignite(origin,3),"grass fire");
    require(w.flames.size()==1 && !w.burning,"single grass source");
    const int spread=14+int(fp::hash(w.flames.front().cell,0,301)%16);
    w.advance(spread-1);
    require(w.totals.ignitions==1 && !w.burning,"early spread");
    // Freeze a fire and orbit it. It must occupy the same volume even at
    // the pitch limits. Nothing should turn to follow the viewer.
    artwork::Frame frame;
    frame.compose(w,view,2);
    const auto frozen=frame.emitters;
    require(!frozen.empty(),"missing volume");
    for(float pitch:{20.f,37.5f,85.f}) for(int yaw=0;yaw<360;yaw+=30) {
        const View camera({5,5,140,float(yaw),pitch},2,16.f/9);
        frame.compose(w,camera,2);
        require(frame.emitters.size()==frozen.size(),"volume size changed with camera");
        unsigned count=0;
        for(size_t i=0;i<frozen.size();++i) {
            const auto &e=frame.emitters[i],&ref=frozen[i];
            Vec delta=e.center-ref.center,r=e.radius-ref.radius;
            require(dot(delta,delta)==0 && dot(r,r)==0 && e.strength==ref.strength &&
                    e.shear==ref.shear,"volume rotated with camera");
            require(e.radius.x>0 && e.radius.y>0 && e.radius.z>0,"flat fire volume");
            if(e.strength>0) {
                require(e.center.z-e.radius.z<=s.elevation(e.center.x,e.center.y),"unanchored fire");
                ++count;
            }
        }
        require(count>0,"missing ground fire");
        for(const auto& q:frame.sprites)
            require(q.tile==artwork::Spark || q.tile==artwork::Cinders || q.tile==artwork::Shadow,
                    "flat fire particle");
    }
    w.advance();
    require(w.burning==2 && w.trees[1].burning && w.trees[2].burning,"missed spread tick");
    unsigned peak=0;
    for(int i=spread;i<460;++i) {
        w.advance();
        peak=std::max(peak,unsigned(w.flames.size()));
        for(const auto& f:w.flames) require(f.center.x<40,"fire crossed water");
        require(w.burning<=w.MaxBurning && w.flames.size()<=w.MaxFire,"propagation limits");
    }
    require(w.totals.ignitions>1 && w.totals.treeIgnitions>=3 &&
            !w.trees[4].charred && !w.trees[5].charred && !w.burning,"grass to tree spread and burnout");

    // Compare incremental heat, cooling, and fade to a fresh composite of
    // the same marks. Cross page boundaries and compare the gutters too.
    Surface live(s),fresh(s);
    const Vec edge{-20,-20,2};
    auto event=[&](Surface& surface,int time) {
        auto add=[&](Surface::Kind kind,Vec at,float radius,float length=0) {
            require(surface.add({kind,at,{1,0,0},radius,length,time}),"overlapping mark");
        };
        switch(time) {
            case 0:add(Surface::Burn,edge,12);break;
            case 13:add(Surface::Burn,{-12,-18,2},12);break;
            case 33:add(Surface::Track,edge,3,17);break;
            case 49:surface.cool(edge,4,time);break;
            case 61:add(Surface::Foundation,{-12,-22,2},PadX,PadY);break;
            case 78:add(Surface::Blast,edge,32);break;
            case 95:surface.remove({-12,-22,2},time);break;
        }
    };
    for(int time:{0,13,33,41,42,45,49,55,61,78,95,112,113,183,335,339,403,453,1038,1093}) {
        event(live,time);
        live.update(time);
        fresh.reset();
        for(int birth:{0,13,33,49,61,78,95}) if(birth<=time) event(fresh,birth);
        fresh.update(time);
        require(fresh.occupied==live.occupied,"mark expiry");
        for(const auto& page:live.pages) if(page.index>=0) {
            const auto& pages=fresh.pages;
            auto it=std::find_if(pages.begin(),pages.end(),[&](const auto& p){return p.index==page.index;});
            require(it!=pages.end() && it->pixels==page.pixels,"incremental fire composite");
        }
    }
    require(!live.occupied && !live.cacheBytes,"overlapping marks cleaned up");
    event(live,61);
    live.update(61);
    const auto baseBytes=live.cacheBytes;
    event(live,78);
    live.update(1200);
    require(live.cacheBytes==baseBytes && live.sample(edge)>>24==255,"seek past a covered blast");
    for(auto* surface:{&live,&fresh}) {
        surface->reset();
        event(*surface,0);
        surface->update(0);
        surface->cool(edge,4,1);
        if(surface==&fresh) surface->update(1);
        surface->update(380);
    }
    require(live.sample(edge)==fresh.sample(edge),"seek immediately after extinguishing");

    // Recompose a paused burn at different wind strengths without moving
    // the simulation. The airborne trail should travel downwind.
    w.reset();
    require(w.ignite(origin,14),"canopy fire");
    w.advance(20);
    auto smokeX=[&](float wind) {
        frame.compose(w,view,wind);
        float total=0;
        unsigned count=0;
        for(const auto& q:frame.emitters) if(q.strength<0) {
            total+=q.center.x;
            ++count;
        }
        require(count && w.burning && w.tick==20,"smoke emission");
        return total/count;
    };
    float calm=smokeX(0);
    require(smokeX(2)>calm && smokeX(0)==calm,"smoke drift and pause");
    require(w.clear(origin),"put out visible fire");
    frame.compose(w,view);
    require(frame.emitters.empty(),"extinguished volume still present");
    for(const auto& q:frame.sprites)
        require(q.tile!=artwork::Spark && q.tile!=artwork::Cinders,
                "extinguished fire still visible");

    auto emitsHeat=[&]() {
        frame.compose(w,view);
        return std::any_of(frame.emitters.begin(),frame.emitters.end(),
                           [](const auto& e){return e.strength>0;});
    };
    w.reset();
    // A motionless hold must survive both the four-second flame and
    // the longer scorch lifetime, even without any mouse motion events.
    require(w.paint(origin) && w.hot(origin) && emitsHeat(),"brush did not start on press");
    for(int second=0;second<60;++second) {
        w.advance(Hertz);
        require(w.contacts.size()==1 && w.contacts[0].birth==0 && w.hot(origin) &&
                w.contacts[0].end==w.tick+WallTicks && !w.surface.rejected,"stationary hold stacked or went out");
        for(const auto& page:w.surface.pages) require(page.stamps.size()<=7,"stationary stamp growth");
    }
    w.stopPainting();
    w.advance(WallTicks-1);
    require(w.hot(origin) && emitsHeat(),"held patch ended early");
    w.advance();
    require(!w.hot(origin) && !emitsHeat() && frame.emitters.empty() && w.surface.sample(origin)!=Surface::Neutral &&
            !w.totals.ignitions && !w.totals.treeIgnitions,"held fire left heat or spread");
    w.advance(25*Hertz);
    require(!w.surface.occupied,"held fire residue never recovered");
    w.reset();
    require(w.paint({-95,5,2}) && w.paint(origin),"quick stroke");
    for(float x=-95;x<=5;++x) require(w.hot({x,5,2}),"gap between mouse events");
    unsigned painted=w.activeContacts();
    for(int i=0;i<1000;++i) require(w.paint(origin),"repeated mouse event");
    require(w.activeContacts()==painted && painted>=10 && painted<=12 && !w.tick,"motion rate changed fire");
    w.advance(Hertz);
    w.stopPainting();
    w.advance(WallTicks-Hertz);
    require(!w.hot({-95,5,2}) && w.hot(origin) && w.activeContacts()==1,"stroke expiry order");
    w.advance(Hertz);
    require(!w.activeContacts() && !emitsHeat(),"stopped stroke renewed");
    w.reset();
    require(w.paint(origin) && !w.paint(water) && w.paint({95,5,2}) && w.activeContacts()==2 &&
            !w.hot({25,5,2}) && !w.hot(water),"stroke crossed invalid ground");
    w.reset();
    w.advance(Hertz);
    require(!w.activeContacts() && w.build(origin) && !w.paint(origin),"reset or depot left active brush");
    w.reset();
    require(w.contact(origin,ContactRadius,3) && w.paint(origin),"painting over scripted contact");
    w.advance(3);
    require(w.contacts.size()==1 && w.contacts.front().brushStamp>=0,"brush extended a scripted effect");
    require(w.clear(origin) && w.contacts.empty(),"clear painted fire");
    w.advance();
    require(!w.hot(origin) && !emitsHeat(),"cleared brush reignited without input");
    w.reset();
    // A full contact pool must still accept refreshes at the brush tip.
    require(w.paint(origin),"start capacity check");
    for(unsigned i=1;i<Interactions::MaxFire;++i)
        require(w.contact({-95,5,2},ContactRadius,3),"fill contact pool");
    w.advance();
    require(w.paint(origin) && !w.paint({95,5,2}) && w.contacts.size()==Interactions::MaxFire,
            "brush exceeded capacity or lost the existing patch");
    w.advance(2);
    require(w.paint({95,5,2}) && w.activeContacts()==2,"saturated brush failed to resume");
    w.reset();
    require(!w.contact(water,10,30) && !w.contact(origin,10,0),"invalid fire contact");
    require(w.contact(origin,ContactRadius,1,{},Residue::ScorchAndSmoke) && emitsHeat(),"missing impact flash");
    w.advance();
    require(!emitsHeat() && !w.activeContacts() && !w.burning && w.flames.empty(),
            "impact left a fire");
    w.advance(8);
    require(!emitsHeat() && !frame.emitters.empty() && !(w.surface.sample(origin)>>24),
            "smoke should be cold");
    w.reset();
    require(w.contact(origin,ContactRadius,WallTicks,{0,8,0}),"moving contact");
    for(int tick=0;tick<WallTicks;++tick) {
        require(w.activeContacts()==1 && emitsHeat() && w.flames.empty() && !w.burning,
                "active patch lost or spread");
        for(const auto& e:frame.emitters) if(e.strength>0)
            require(distance2(e.center,w.contacts.front().center)<=ContactRadius*ContactRadius,
                    "moving contact left burning ground");
        w.advance();
    }
    require(w.contacts.empty() && !emitsHeat() && frame.emitters.empty(),"wall residue emitted smoke");
    // A hand-placed patch keeps its own expiry even beside the reference effect.
    require(w.contact(origin,ContactRadius,3,{},Residue::ScorchAndSmoke) &&
            w.contact(origin,ContactRadius,3),"mixed residues");
    w.advance(3);
    require(w.contacts.size()==1 && w.contacts.front().residue==Residue::ScorchAndSmoke &&
            !emitsHeat() && !frame.emitters.empty(),"wrong smoke tail");
    w.advance(SmokeTicks);
    require(w.contacts.empty() && !emitsHeat() && frame.emitters.empty() &&
            w.surface.occupied && !(w.surface.sample(origin)>>24),"cool scorch trail");
    w.advance(30*Hertz);
    require(!w.surface.occupied,"scorch recovery");
    w.reset();
    require(w.contact(origin,10,WallTicks) && w.clear(origin) && !emitsHeat(),"early removal");
    require(w.contact(origin,10,WallTicks) && w.build(origin) && !emitsHeat(),"fire under depot");

    // Equal live footprints share one damage pulse. Neither scorched grass
    // nor a scorched crown becomes another source of damage.
    w.reset();
    for(int i=0;i<2;++i) require(w.contact(origin,10,4),"overlapping sources");
    require(w.vehicle(origin,origin+Vec{3,0,0}) && w.hot(origin),"damage probe");
    w.advance(3);
    require(w.activeContacts()==2 && w.totals.contactDamage==WallDamage && emitsHeat(),"stacked hit");
    w.advance();
    require(!w.hot(origin) && !emitsHeat() && !w.burning && w.flames.empty(),"lingering hazard");
    w.advance(26);
    require(w.vehicles.front().hp==100-WallDamage && !w.hot(water) && !w.hot({5,35,2}),"damage after expiry");
    w.reset();
    require(w.contact(origin,10,Hertz*2) && w.vehicle(origin,origin+Vec{3,0,0}),"sustained hit");
    w.advance(Hertz);
    require(w.totals.contactDamage==HitsPerSecond*WallDamage && w.totals.scorchedTrees &&
            !w.totals.ignitions && !w.totals.treeIgnitions,"damage cadence or ignition");
    require(w.clear(origin) && !w.hot(origin) && !emitsHeat(),"early quench");
    w.advance(Hertz);
    require(w.totals.contactDamage==HitsPerSecond*WallDamage && !(w.surface.sample(origin)>>24),
            "damage after quench");
    w.reset();
    require(w.ignite(origin,14) && w.clear(origin) && !w.burning && w.flames.empty(),"manual extinguishing");
    require(w.build(origin) && !w.build(origin) && !w.build(water) && w.trees[1].hidden,"footprint occupancy");
    w.refresh();
    require(w.surface.sample(origin)>>24==255 && !w.ignite(origin) && !w.blast(origin),"footprint protection");
    require(w.vehicle({-80,5,2},origin),"vehicle start");
    w.advance(79);
    require(w.totals.blocked==1 && w.totals.tracks && w.totals.crushed &&
            !w.trees[1].landed && w.trees[1].hidden,"vehicle collision");
    require(w.clear(origin) && !w.trees[1].hidden,"demolition");
    w.refresh();
    require((w.surface.sample(origin)>>24)!=255,"paused footprint refresh");
    w.advance(70*Hertz);
    require(!w.surface.occupied && w.vehicles.empty() && w.trees[1].growth==1,"regrowth on cleared site");

    w.reset();
    require(w.vehicle({-82,-42,2},{80,-42,2}),"track route");
    w.advance(100);
    require(w.totals.blocked==1 && w.vehicles[0].position.x<40,"water stops vehicle");
    require(w.surface.sample({-30,-46,2})!=Surface::Neutral &&
            w.surface.sample({-30,-38,2})!=Surface::Neutral &&
            w.surface.sample({-30,-42,2})==Surface::Neutral,"parallel tracks");

    // A multi-tick catch-up must produce the same visible state, including
    // the edge of each page, as drawing at every tick.
    w.reset(Scenario::Stress,origin);
    Interactions replay(s);
    replay.reset(Scenario::Stress,origin);
    for(int i=0;i<248;++i) w.advance();
    replay.advance(248);
    require(w.surface.occupied==replay.surface.occupied && w.totals.knocked==replay.totals.knocked &&
        w.burning==replay.burning && w.flames.size()==replay.flames.size(),"catch-up");
    for(int j=-120;j<160;j+=2) for(int i=-180;i<160;i+=2) {
        Vec p{float(i),float(j),0};
        require(w.surface.sample(p)==replay.surface.sample(p),"fixed-tick mask replay");
    }
    w.advance(90*Hertz);
    require(!w.surface.occupied && !w.burning && w.flames.empty() && w.bursts.empty() &&
            w.vehicles.empty() && w.buildings.empty() && !w.surface.cacheBytes,"complete cleanup");

    std::vector<uint8_t> sight(s.cells.size());
    for(int j=0;j<s.height;++j) for(int i=0;i<s.cell(10);++i) sight[j*s.width+i]=1;
    w.observer(std::move(sight));
    Vec hidden{15,5,2};
    require(!w.contact(hidden,10,1) && !w.ignite(hidden) && !w.blast(hidden) && !w.build(hidden) && !w.vehicle(hidden,origin) &&
            !w.surface.occupied && !w.trees[2].hidden,"hidden event created a visible response");
    require(w.contact(origin,15,1) && !w.hot(hidden) &&
            !w.trees[2].burning,"contact reached a hidden cell");
    w.reset();
    require(w.blast(origin) && w.ignite(origin),"visible response");
    w.advance(80);
    require(!w.trees[2].burning && w.trees[2].fall<0 && w.surface.sample(hidden)==Surface::Neutral,
            "hidden tree or cell changed");
    for(auto& f:w.flames) require(f.center.x<10,"fire spread beyond observer");
    w.reset(Scenario::Nuclear,hidden);
    w.advance(Fallout::Impact);
    require(!w.fallout.active(w.tick) && w.fallout.fires.empty() && !w.surface.occupied,
            "unobserved strike");
    w.reset(Scenario::Nuclear,origin);
    w.advance(Fallout::Impact);
    require(w.fallout.active(w.tick) && !w.fallout.fires.empty(),"observable strike");
    for(const auto& site:w.fallout.fires) require(w.exposed(site.root),"fire beyond observer");
    require(w.surface.sample(hidden)==Surface::Neutral && !w.trees[2].scorch,
            "strike crossed observer boundary");
    w.observer({});
    require(!w.fallout.active(w.tick) && w.fallout.fires.empty(),"inherited fallout");
    require(w.flames.empty() && !w.surface.occupied && !w.trees[1].landed && w.build(hidden),
            "observer switch");

    w.reset(Scenario::Nuclear,water);
    w.advance(Fallout::Impact);
    require(!w.fallout.active(w.tick) && w.fallout.fires.empty(),"underwater strike");
    w.reset(Scenario::Nuclear,origin);
    w.advance(Fallout::Impact);
    for(const auto& site:w.fallout.fires)
        require(!s.cells[s.index(site.root)].water,"ground fire on water");
    require(w.surface.sample(water)==Surface::Neutral,"strike burned through water");

    // Restore the dry crossing and run the three scripted variants on the
    // same ground. Compare a single seek against stepped playback.
    for(int y=0;y<s.height;++y) {
        auto& cell=s.cells[y*s.width+s.cell(45)];cell.water=false;cell.grass=true;
    }
    int liveHp=0;
    for(auto mode:{Scenario::Tank,Scenario::Timed,Scenario::Quench}) {
        w.reset(mode,origin);
        w.advance(SweepStart);
        require(w.tank.firing && w.activeContacts()==1 && emitsHeat(),"tank sweep start");
        w.advance(SweepEnd-SweepStart+1);
        require(!w.tank.firing && w.activeContacts()==19 && emitsHeat(),"tank sweep end");
        artwork::Frame winter;
        winter.compose(w,view,1,true);
        require(winter.emitters.size()>frame.emitters.size() &&
            std::count_if(winter.emitters.begin(),winter.emitters.end(),[](const auto& e){return e.strength>0;})==19*4,
            "steam changed the heat footprint");
        w.advance(QuenchTick-w.tick);
        if(mode==Scenario::Quench)
            require(w.totals.extinguished==19 && !emitsHeat() && frame.emitters.empty(),"quench");
        int hp=w.tank.probeHp;
        w.advance(WallEnd-w.tick);
        winter.compose(w,view,1,true);
        require(!w.activeContacts() && !emitsHeat() && frame.emitters.empty() && winter.emitters.empty() &&
                w.flames.empty() && !w.burning && !w.totals.ignitions && !w.totals.treeIgnitions &&
                w.totals.scorchedTrees && w.surface.occupied && !w.hot(origin),"wall residue");
        int after=w.tank.probeHp;
        w.advance(16*Hertz-w.tick);
        replay.reset(mode,origin);replay.advance(w.tick);
        require(w.tank.probeHp==replay.tank.probeHp && w.totals.contactDamage==replay.totals.contactDamage &&
                !w.activeContacts() && !emitsHeat() && frame.emitters.empty() && !w.surface.rejected &&
                int(w.totals.contactDamage)==100-w.tank.probeHp,"crossing replay");
        if(mode==Scenario::Timed) require(w.tank.probeHp==100 && after<0,"late vehicle damage");
        if(mode==Scenario::Tank) {
            liveHp=after;
            require(liveHp==w.tank.probeHp && liveHp<hp && hp<100,"live vehicle damage");
        }
        if(mode==Scenario::Quench)
            require(hp==after && after==w.tank.probeHp && hp<100 && hp>liveHp,"quench damage");
    }

    // Radiation is one timed hazard. Removing all its decorative fires
    // must not change the simulated dose, even in the gaps between sites.
    {
        Interactions field(s),control(s);
        const auto stop=Fallout::Impact+Fallout::Duration;
        const View wide({5,5,320,18,43},2,16.f/9);
        field.reset(Scenario::Nuclear,origin);
        field.advance(Fallout::Impact-1);
        require(!field.fallout.active(field.tick) && !field.cleanFallout() &&
                !field.surface.occupied && !field.totals.radiationDamage,"premature fallout");
        field.advance();
        const auto& zone=field.fallout;
        auto checkScar=[&] {
            unsigned interior=0,blackened=0,edge=0,singed=0;
            for(int j=-21;j<=21;++j) for(int i=-21;i<=21;++i) {
                Vec p=origin+Vec{10.f*i,10.f*j,0};
                const float d=sqrtf(distance2(p,origin))/Fallout::Radius;
                const unsigned soot=(field.surface.sample(p)>>16)&255;
                if(d<=.8f) {++interior;blackened+=soot>=48;}
                if(d<=.9f) {++edge;singed+=soot>0;}
            }
            require(blackened*100>=97*interior && singed*100>=97*edge,"holes across nuclear scar");
            require(!field.surface.rejected && field.surface.occupied<=144,"strike page budget");
            require(!field.hot(origin) && !field.activeContacts(),"scar became a heat source");
        };
        checkScar();
        require(field.surface.sample(origin+Vec{206,0,0})==Surface::Neutral,"scar outside the field");
        require(zone.active(field.tick) && zone.end==stop && !zone.fires.empty() &&
                field.bursts.size()==2 && field.totals.knocked,"strike onset");
        for(const auto& site:zone.fires) {
            const float limit=Fallout::Radius-site.radius;
            require(distance2(site.root,origin)<=limit*limit && field.allowed(Tool::Fire,site.root),
                    "fire outside radiation field");
        }
        control.reset(Scenario::Nuclear,origin);
        const Vec foundation=origin+Vec{-88,44,0};
        require(control.build(foundation),"test structure placement");
        control.advance(Fallout::Impact);
        require(control.surface.sample(foundation)==0xff008080,"strike overwrote a foundation");
        for(const auto& site:control.fallout.fires)
            require(!control.covered(site.root,site.radius),"fire crossed a building");
        control.reset(Scenario::Nuclear,origin);
        control.advance(Fallout::Impact);
        control.fallout.fires.clear();
        for(;control.tick<10*Hertz;) control.advance();
        field.advance(control.tick-field.tick);
        frame.compose(field,wide);
        require(frame.groundFires && !frame.emitters.empty() && !field.burning &&
                field.flames.empty() && !field.activeContacts(),"radiation ignited an independent source");
        frame.compose(field,wide,1,false,false);
        require(!frame.groundFires && frame.emitters.empty(),"haze-only control");
        const int hp=field.tank.probeHp;
        require(hp>0 && hp<100 && hp==control.tank.probeHp &&
                int(field.totals.radiationDamage)==100-hp && !field.totals.contactDamage,
                "dose changed with fire count");
        const Vec scar=zone.fires.front().root;
        checkScar();
        require(field.clear(origin) && !field.cleanFallout() && !zone.active(field.tick) &&
                zone.fires.empty() && !field.tank.exposed,"early cleanup");
        frame.compose(field,wide);
        require(frame.emitters.empty() && field.surface.sample(scar)!=Surface::Neutral,
                "cleanup left heat or removed residual marks");
        field.advance(4*Hertz);
        require(field.tank.probeHp==hp && !zone.active(field.tick),"damage after cleanup");
        field.reset(Scenario::Nuclear,origin);
        field.advance(stop-1);
        require(zone.active(field.tick) && !zone.fires.empty(),"early expiry");
        field.advance();
        frame.compose(field,wide);
        require(!zone.active(field.tick) && zone.fires.empty() && frame.emitters.empty() &&
                field.surface.sample(scar)!=Surface::Neutral && !field.surface.rejected,"expiry");
        checkScar();
        const auto damage=field.totals.radiationDamage;
        field.advance(90*Hertz);
        require(field.totals.radiationDamage==damage && !field.surface.occupied &&
                !field.surface.cacheBytes,"fallout recovery");
    }

    // The same retained track lies over a different material when snow
    // is switched on. Existing scorch must never be erased by that track.
    w.reset();
    require(w.surface.add({Surface::Track,origin,{1,0,0},3,12,0}),"track on powder");
    w.refresh();
    Pixel dry=w.surface.sample(origin);
    w.surface.setSnow(true,0);
    Pixel packed=w.surface.sample(origin);
    require((packed&65535)==(dry&65535) && ((packed>>16)&255)<((dry>>16)&255),"compressed snow");
    w.surface.setSnow(false,0);
    require(w.surface.sample(origin)==dry,"track after thaw");
    w.surface.setSnow(true,0);
    require(w.contact(origin,10,1),"melt source");
    w.advance(1);
    Pixel wet=w.surface.sample(origin);
    require((wet>>16)>(packed>>16) && !(wet>>24),"cooled melt");
    require(w.surface.add({Surface::Track,origin,{1,0,0},3,12,1}),"track on wet earth");
    w.refresh();
    require((w.surface.sample(origin)>>16)==(wet>>16),"snow restored by track");
    w.surface.setSnow(false,w.tick);

    // Compare frame-by-frame playback to a direct seek into every chapter.
    // The pause for the haze comparison and the jump to expiry must be stable.
    {
        Tour loop;
        Interactions live(s),seek(s);
        Camera camera;
        Options o;
        for(int tick=0;tick<=Tour::length;++tick) {
            loop.show(tick,live,camera,o);
            const int shot=loop.chapter;
            if(shot==Tour::Strike && tick>=22*Hertz && tick<=25*Hertz)
                require(live.tick==8*Hertz && o.falloutFires==(tick>=24*Hertz),"tour field comparison");
            if(tick==Tour::length)
                require(shot==Tour::Grass && !live.surface.occupied && !live.tick,"tour wraparound");
            if(tick!=Tour::start[shot+1]*Hertz-1) continue;
            Tour direct;
            Camera other;
            Options quality;
            direct.show(tick,seek,other,quality);
            require(loop.jump(1)==Tour::start[(shot+1)%Tour::Count]*Hertz &&
                    loop.jump(-1)==Tour::start[(shot+Tour::Count-1)%Tour::Count]*Hertz &&
                    seek.tick==live.tick && quality.snow==o.snow && quality.foliage==o.foliage &&
                    other.x==camera.x && other.y==camera.y && other.yaw==camera.yaw &&
                    seek.surface.occupied==live.surface.occupied && seek.tank.probeHp==live.tank.probeHp &&
                    seek.fallout.end==live.fallout.end && seek.activeContacts()==live.activeContacts() &&
                    seek.totals.radiationDamage==live.totals.radiationDamage,"tour chapter seek");
            if(shot==Tour::Expiry || shot==Tour::Winter)
                require(!live.fallout.active(live.tick) && live.fallout.fires.empty(),"tour cleanup");
            for(auto& page:live.surface.pages) if(page.index>=0) {
                const auto& pages=seek.surface.pages;
                auto match=std::find_if(pages.begin(),pages.end(),
                    [&](const auto& candidate){return candidate.index==page.index;});
                require(match!=pages.end() && page.pixels==match->pixels,"tour seek marks");
            }
        }
    }
    s.trees.assign(120,{-5,5,2,0});
    Interactions dense(s);
    require(dense.ignite(origin,90) && dense.burning==dense.MaxBurning && dense.flames.size()==dense.MaxFire,
            "saturation");
    dense.reset();
    require(!dense.burning && !dense.surface.occupied && !dense.totals.ignitions && !dense.tick,"restart");
    auto& mask=dense.surface;
    auto stamp=[](Vec at,float r) {return Surface::Stamp{Surface::Blast,at,{1,0,0},r,0,1};};
    for(unsigned j=0;j<Surface::MaxPages;++j) {
        Vec at{s.world((j%32)*4+2),s.world((j/32)*4+2),2};
        require(mask.add(stamp(at,3)),"page allocation");
    }
    mask.update(1);
    require(!mask.add(stamp({810,810,2},3)) && mask.occupied==Surface::MaxPages,"page cap");
    mask.update(1200);
    require(!mask.occupied && !mask.cacheBytes && mask.add(stamp(origin,4)),"page recycling");
    mask.reset();
    for(unsigned i=0;i<Surface::MaxStamps;++i) require(mask.add(stamp(origin,42)),"stamp allocation");
    mask.update(1);
    require(!mask.add(stamp(origin,42)) && mask.cacheBytes<=4*1024*1024 &&
            mask.sample(origin)!=Surface::Neutral,"stamp and cache limits");
    mask.update(1200);
    require(!mask.occupied && !mask.cacheBytes,"bounded cache cleanup");
    std::printf("Interactions: impact, fire (peak %u), water, tracks, structures, observer, "
                "brush, tank, live damage, snow, quench, fallout, tour, recovery and replay passed.\n",peak);
}
} // namespace veg
