#include "Interactions.h"
#include <climits>

namespace veg {
namespace {
template<class T,class Test> void eraseIf(std::vector<T>& v,Test test) {
    v.erase(std::remove_if(v.begin(),v.end(),test),v.end());
}
float jitter(const Tree& t,unsigned salt) {return fp::unit(fp::hash(int(t.seed),67,salt));}
}

Camera Interactions::grove(const Scene& scene) {
    // Fixed bookmarks make successive builds and both adapters comparable.
    Camera c=scene.start;
    if(scene.name=="Green Pastures") {c.x=350;c.y=2860;}
    else if(scene.name=="Winter Wolf") {c.x=1670;c.y=815;}
    else if(scene.name=="Tournament Desert") {c.x=1700;c.y=750;}
    else if(scene.name!="Meadow" && !scene.trees.empty()) {
        const auto& site=scene.trees[scene.trees.size()/2];
        c.x=site.x;c.y=site.y;
    }
    c.span=154;
    scene.constrain(c);
    return c;
}

Interactions::Interactions(const Scene& s):scene(s),surface(s),first(s.cells.size(),-1) {
    trees.reserve(s.trees.size());
    flames.reserve(MaxFire);vehicles.reserve(MaxVehicles);buildings.reserve(MaxBuildings);bursts.reserve(MaxBursts);
    reset();
}

void Interactions::reset(Scenario mode,Vec origin) {
    stopPainting();
    tick=0;totals={};tank={};fallout={};burning=0;scenario=mode;center=origin;depot={};
    vehicles.clear();buildings.clear();flames.clear();contacts.clear();bursts.clear();trees.clear();
    cooldown.clear();nextFireEvent=INT_MAX;surface.reset();
    std::fill(first.begin(),first.end(),-1);
    for(const auto& site:scene.trees) {
        Tree t{};
        t.root=scene.surface(site.x,site.y);
        t.species=site.species;
        t.seed=fp::hash(int(site.x*10),int(site.y*10),site.species+30);
        t.yaw=art::Tau*jitter(t,1);
        t.height=(20+11*jitter(t,2))*(site.small?.74f:1.f)*(site.species==3?1.18f:1.f);
        t.tint=jitter(t,3);
        auto& head=first[scene.index(t.root)];
        t.next=head;head=int(trees.size());
        trees.push_back(t);
    }
    if(tankDemo(mode)) sweep();
    if(mode==Scenario::Nuclear) fallout.center=origin;
}

void Interactions::observer(std::vector<uint8_t> visibility) {
    surface.setVisibility(std::move(visibility));
    reset(); // Never inherit fires, tracks or cleared footprints from another observer.
}

bool Interactions::exposed(Vec p) const {
    if(!scene.contains(p.x,p.y)) return false;
    const int i=scene.index(p);
    return !scene.cells[i].water && surface.observable(i);
}
bool Interactions::covered(Vec p,float margin) const {
    for(Vec b:buildings) if(inside(p,b,margin)) return true;
    return false;
}

template<typename F> void Interactions::cells(Vec p,float r,F function) {
    const int left=std::max(0,scene.cell(p.x-r)),bottom=std::max(0,scene.cell(p.y-r));
    const int right=std::min(scene.width-2,scene.cell(p.x+r)),top=std::min(scene.height-2,scene.cell(p.y+r));
    for(int y=bottom;y<=top;++y) for(int x=left;x<=right;++x) function(y*scene.width+x);
}

template<typename F> void Interactions::nearby(Vec p,float r,F function) {
    cells(p,r,[&](int i){
        for(int n=first[i];n>=0;n=trees[n].next)
            if(distance2(p,trees[n].root)<=r*r) function(trees[n]);
    });
}

Vec Interactions::cellCenter(int i) const {
    return scene.surface(scene.world(i%scene.width)+CellSize*.5f,scene.world(i/scene.width)+CellSize*.5f);
}

bool Interactions::allowed(Tool tool,Vec p) const {
    if(!exposed(p)) return false;
    if(tool==Tool::Clear || tool==Tool::Pan) return true;
    if(tool==Tool::Vehicle) return !covered(p,7);
    if(tool!=Tool::Build) return !covered(p);
    if(tank.present && inside(tank.hull,p,10)) return false;
    if(buildings.size()>=MaxBuildings || !scene.contains(p.x-PadX,p.y-PadY) ||
       !scene.contains(p.x+PadX,p.y+PadY)) return false;
    for(Vec b:buildings)
        if(fabsf(p.x-b.x)<PadX*2+1 && fabsf(p.y-b.y)<PadY*2+1) return false;
    for(const auto& v:vehicles) if(inside(v.position,p,10)) return false;
    float low=1.e9f,high=-1.e9f;
    for(int j=scene.cell(p.y-PadY);j<=scene.cell(p.y+PadY);++j)
        for(int i=scene.cell(p.x-PadX);i<=scene.cell(p.x+PadX);++i) {
            if(scene.at(i,j).water || scene.at(i,j).blocked || !surface.observable(j*scene.width+i)) return false;
            for(int y=j;y<=j+1;++y) for(int x=i;x<=i+1;++x) {
                float z=scene.at(x,y).height;
                low=std::min(low,z);high=std::max(high,z);
            }
        }
    return high-low<=5;
}

void Interactions::topple(Tree& t,Vec dir,float delay) {
    if(t.hidden || t.fall>=0 || !exposed(t.root)) return;
    t.dir=distance2(dir,{})>.01f?art::normalized(flat(dir)):along(t.yaw);
    t.fall=tick+int(delay*Hertz);
    t.fallTime=.85f+.43f*jitter(t,11);
    // Rotate about the root. Settle against the highest intervening piece
    // of terrain and leave room for branches instead of burying the trunk.
    float grade=-.8f;
    for(int i=2;i<=8;++i) {
        float length=t.height*i/8;
        Vec p=t.root+t.dir*length;
        float clearance=i>5?(1-t.charred)*t.height*.105f:.45f;
        grade=std::max(grade,(scene.elevation(p.x,p.y)+clearance-t.root.z)/length);
    }
    t.rest=art::Tau*.25f-atanf(grade);
    t.regrow=t.fall+Hertz*(34+int(12*jitter(t,5)));
    ++totals.knocked;
}

bool Interactions::blast(Vec p,float radius,Impulse kind) {
    const bool pressure=kind==Impulse::Pressure;
    const float limit=pressure && scenario==Scenario::Nuclear?Fallout::Radius:90.f;
    if(!allowed(Tool::Blast,p) || radius<4 || radius>limit || bursts.size()>=MaxBursts) return false;
    p=scene.surface(p.x,p.y);
    if(!pressure && !surface.add({Surface::Blast,p,{1,0,0},radius,0,tick})) return false;
    bursts.push_back({p,tick,radius,kind});++totals.blasts;
    nearby(p,radius,[&](Tree& t) {
        topple(t,t.root-p,(pressure?WaveTicks/float(Hertz):.19f)*sqrtf(distance2(t.root,p))/radius);
    });
    return true;
}

bool Interactions::contact(Vec p,float radius,int duration,Vec velocity,Residue residue) {
    if(duration<=0 || duration>INT_MAX-tick-SmokeTicks || !(radius>=1 && radius<=90) ||
       !allowed(Tool::Fire,p) || contacts.size()>=MaxFire) return false;
    p=scene.surface(p.x,p.y);
    if(!surface.add({Surface::Scorch,p,{1,0,0},radius,0,tick})) return false;
    contacts.push_back({p,p,flat(velocity),radius,tick,tick+duration,residue});
    return true;
}

// Refresh the nearest painted patch without resetting its plume, stacking
// damage, or extending a scripted effect that happens to pass underneath.
bool Interactions::dab(Vec p) {
    constexpr float spacing=.7f*ContactRadius;
    float nearest=spacing*spacing;
    FlameContact* patch=nullptr;
    for(auto& c:contacts) if(c.brushStamp>=0) {
        float d=distance2(p,c.center);
        if(d<nearest) {patch=&c;nearest=d;}
    }
    if(!patch) {
        if(!contact(p,ContactRadius,WallTicks)) return false;
        patch=&contacts.back();
        patch->brushStamp=tick;
    } else {
        if(!allowed(Tool::Fire,patch->center) || tick>INT_MAX-WallTicks-SmokeTicks) return false;
        patch->end=tick+WallTicks;
        // Scorch has a longer lifetime than a patch. Stamp at most once
        // per wall lifetime so a long hold still leaves dark ground.
        if(tick-patch->brushStamp>=WallTicks) {
            surface.add({Surface::Scorch,patch->center,{1,0,0},patch->radius,0,tick});
            patch->brushStamp=tick;
        }
    }
    // Measure the next gap from actual fuel, not from the most recent
    // sub-pixel movement that happened to refresh this patch.
    tip=patch->center;
    return true;
}

bool Interactions::paint(Vec p) {
    if(!allowed(Tool::Fire,p)) {stopPainting();return false;}
    if(painting) {
        // Fill the distance between pointer samples in world units. Break
        // the stroke across water, hidden cells, depots and camera jumps.
        const Vec from=tip;
        const float length=sqrtf(distance2(from,p));
        if(length<=MaxFire*ContactRadius) {
            for(float d=ContactRadius;d<length;d+=ContactRadius) {
                Vec q=from+(p-from)*(d/length);
                if(!allowed(Tool::Fire,q) || !dab(q)) break;
            }
        }
    }
    painting=dab(p);
    return painting;
}

unsigned Interactions::activeContacts() const {
    return unsigned(std::count_if(contacts.begin(),contacts.end(),[&](const FlameContact& c){
        return c.active(tick);
    }));
}

bool Interactions::hot(Vec p) const {
    if(!exposed(p) || covered(p)) return false;
    for(const auto& c:contacts)
        if(c.active(tick) && distance2(c.center,p)<=c.radius*c.radius) return true;
    return false;
}

void Interactions::contactStep() {
    for(auto& c:contacts) {
        if(!c.active(tick)) continue;
        Vec next=c.start+c.velocity*((tick-c.birth)/float(Hertz));
        c.center=scene.surface(next.x,next.y);
        if(!allowed(Tool::Fire,c.center)) continue;
        const bool moving=dot(c.velocity,c.velocity)>0 && tick>c.birth;
        nearby(c.center,c.radius,[&](Tree& t) {
            if(t.hidden || t.lastContact==tick || !exposed(t.root)) return;
            if(t.lastContact<0) ++totals.scorchedTrees;
            t.lastContact=tick;
            t.scorch=std::min(.64f,t.scorch+.014f);
        });
        // Leave dark ground along the path, never a stationary heat source.
        if(moving && (tick-c.birth)%15==0)
            surface.add({Surface::Scorch,c.center,{1,0,0},c.radius,0,tick});
    }
    eraseIf(contacts,[&](const FlameContact& c) {
        // Only the single hit and the reference wall request a smoke tail.
        const int tail=c.residue==Residue::ScorchAndSmoke?SmokeTicks:0;
        return tick>=c.end+tail || !allowed(Tool::Fire,c.center);
    });
}

bool Interactions::kindle(int i,int hops) {
    if(hops<0 || flames.size()>=MaxFire || !(scene.cells[i].grass || scene.cells[i].steppe || scene.cells[i].bushRadius) ||
       scene.cells[i].water || !surface.observable(i)) return false;
    auto old=cooldown.find(i);
    if(old!=cooldown.end() && old->second>tick) return false;
    const Vec p=cellCenter(i);
    if(covered(p)) return false;
    auto seed=fp::hash(i,1,193);
    if(!surface.add({Surface::Burn,p,along(art::Tau*fp::unit(seed)),10.6f,0,tick})) return false;
    cooldown[i]=tick+36*Hertz;
    const int duration=66+int(seed%35);
    const int spread=hops?tick+14+int(fp::hash(i,0,301)%16):-1;
    flames.push_back({p,tick,hops,i,duration,spread});
    nextFireEvent=std::min(nextFireEvent,hops?spread:tick+duration);
    ++totals.ignitions;
    return true;
}

bool Interactions::light(Tree& t,int hops) {
    if(hops<0 || burning>=MaxBurning || t.hidden || t.burning || t.charred>.05f ||
       t.growth<.9f || !exposed(t.root)) return false;
    t.burning=true;t.ignition=tick;t.hops=hops;
    t.burnTime=115+int(94*jitter(t,6));
    surface.add({Surface::Burn,t.root,along(t.yaw),8,0,tick});
    ++burning;++totals.treeIgnitions;
    return true;
}

bool Interactions::ignite(Vec p,float radius) {
    if(!allowed(Tool::Fire,p) || radius<1 || radius>90) return false;
    bool found=false;
    cells(p,radius,[&](int i) {
        if(distance2(cellCenter(i),p)<=radius*radius) found|=kindle(i,8);
    });
    nearby(p,radius,[&](Tree& t) {found|=light(t,8);});
    return found;
}

void Interactions::putOut(Tree& t) {
    if(!t.burning) return;
    --burning;
    t.burning=false;
    t.regrow=std::max(t.regrow,tick+30*Hertz);
}

bool Interactions::build(Vec p) {
    if(!allowed(Tool::Build,p)) return false;
    p=scene.surface(p.x,p.y);
    if(!surface.add({Surface::Foundation,p,{1,0,0},PadX,PadY,tick})) return false;
    buildings.push_back(p);++totals.placed;
    eraseIf(contacts,[&](const FlameContact& c){return inside(c.center,p);});
    nearby(p,25,[&](Tree& t){
        if(inside(t.root,p)) {
            if(t.burning) surface.cool(t.root,1,tick);
            putOut(t);t.hidden=true;
        }
    });
    eraseIf(flames,[&](const Flame& f){
        if(!inside(f.center,p)) return false;
        surface.cool(f.center,1,tick);
        return true;
    });
    return true;
}

bool Interactions::clear(Vec p) {
    if(!exposed(p)) return false;
    for(auto it=buildings.begin();it!=buildings.end();++it) if(inside(p,*it)) {
        Vec site=*it;
        buildings.erase(it);surface.remove(site,tick);++totals.removed;
        nearby(site,25,[&](Tree& t){
            if(inside(t.root,site)) {t.hidden=false;t.growth=.12f;}
        });
        return true;
    }
    if(fallout.contains(p,tick)) return cleanFallout();
    return extinguish(p,ShockRadius);
}

bool Interactions::cleanFallout() {
    if(!fallout.active(tick)) return false;
    fallout.end=tick;
    fallout.fires.clear();
    tank.exposed=false;
    return true;
}

bool Interactions::extinguish(Vec p,float radius) {
    if(painting && distance2(p,tip)<=radius*radius) stopPainting();
    const size_t before=flames.size()+burning+contacts.size();
    eraseIf(contacts,[&](const FlameContact& c){return distance2(c.center,p)<=radius*radius;});
    eraseIf(flames,[&](const Flame& f){return distance2(f.center,p)<=radius*radius;});
    nearby(p,radius,[&](Tree& t){putOut(t);});
    surface.cool(p,radius,tick);
    const unsigned removed=unsigned(before-flames.size()-burning-contacts.size());
    totals.extinguished+=removed;
    return removed>0;
}

bool Interactions::vehicle(Vec p,Vec to) {
    if(vehicles.size()>=MaxVehicles || !allowed(Tool::Vehicle,p) || !scene.contains(to.x,to.y)) return false;
    const float len=sqrtf(distance2(p,to));
    if(len<2) return false;
    vehicles.push_back({scene.surface(p.x,p.y),flat(to-p)*(1/len),std::min(len,900.f)});
    return true;
}

void Interactions::moveVehicles() {
    for(auto& v:vehicles) {
        if(v.stopped>=0) continue;
        v.speed=std::min({41.f,v.speed+2.8f,sqrtf(150*v.left)});
        float step=std::min(v.left,v.speed/Hertz);
        Vec side={-v.dir.y,v.dir.x,0};
        Vec a=v.position+v.dir*step;
        Vec front=a+v.dir*8;
        if(!exposed(a) || !exposed(front+side*5) || !exposed(front-side*5) || !exposed(front) || covered(a,10) ||
           fabsf(scene.elevation(front.x,front.y)-v.position.z)>6) {
            ++totals.blocked;v.stopped=tick;continue;
        }
        // A pair of continuous capsules, including both end caps, every third
        // tick. Their spacing is independent of interactive rendering speed.
        if(tick%3==0 || step==v.left) {
            const float half=std::max(1.f,v.speed*1.6f/Hertz);
            for(float sign:{-1.f,1.f}) {
                Vec contact=a+side*(4.45f*sign)-v.dir*(4+half);
                if(surface.add({Surface::Track,contact,v.dir,2.05f,half,tick})) ++totals.tracks;
            }
        }
        nearby(front,6.5f,[&](Tree& t) {
            if(!t.hidden && t.fall<0 && exposed(t.root)) {
                float lateral=dot(t.root-front,side);
                topple(t,v.dir+side*(lateral*.19f),0);
                // Clear the cab as the leading blade passes the trunk.
                t.fallTime=.32f;
                ++totals.crushed;
            }
        });
        v.position=scene.surface(a.x,a.y);
        v.left-=step;
        if(v.left<.001f) v.stopped=tick;
    }
    eraseIf(vehicles,[&](const Vehicle& v){return v.stopped>=0 && tick-v.stopped>Hertz*3;});
}

void Interactions::exposureStep() {
    // Sample after motion, expiry and extinguishing. Four pulses a second
    // at 30 Hz, with one hit per vehicle even where several sources overlap.
    const int pulse=(tick-1)/Hertz*HitsPerSecond+(tick-1)%Hertz*HitsPerSecond/Hertz;
    for(auto& v:vehicles) {
        const bool hit=hot(v.position);
        if(v.hp && hit && pulse!=v.lastPulse) {
            const int loss=std::min(WallDamage,v.hp);
            v.hp-=loss;v.lastPulse=pulse;
            totals.contactDamage+=loss;
            if(!v.hp) v.stopped=tick;
        }
        // The radiation zone damages the probe once per pulse anywhere in
        // its footprint. Cosmetic fires are deliberately absent from this test.
        const bool radiation=fallout.contains(v.position,tick) && exposed(v.position) && !covered(v.position);
        if(radiation && v.hp) {
            const int dose=(tick-Fallout::Impact)/23; // 750 ms rounded to a simulation tick
            if(v.lastRadiation!=dose) {
                const int loss=std::min(6,v.hp); // illustrative armoured probe
                v.hp-=loss;v.lastRadiation=dose;totals.radiationDamage+=loss;
                if(!v.hp) v.stopped=tick;
            }
        }
        if(v.probe) {tank.probeHp=v.hp;tank.exposed=hit || radiation;}
    }
}

void Interactions::fireStep() {
    if(tick%(Hertz*4)==0) {
        for(auto it=cooldown.begin();it!=cooldown.end();) {
            if(it->second<=tick) it=cooldown.erase(it);
            else ++it;
        }
    }
    // Each cell gets one spread attempt and one burnout. A manual clear
    // can leave an early wakeup, but cannot delay a later ignition.
    if(tick<nextFireEvent) return;
    nextFireEvent=INT_MAX;
    bool expired=false;
    // Snapshot the count. Children first advance next tick, irrespective of
    // iteration order. Limit both burning cells and propagation depth.
    const size_t active=flames.size();
    for(size_t n=0;n<active;++n) {
        const auto& current=flames[n];
        const int end=current.birth+current.duration;
        if(tick>=end) {expired=true;continue;}
        const int spread=current.spreadTick;
        nextFireEvent=std::min(nextFireEvent,spread>tick?spread:end);
        if(tick!=spread) continue;
        const Flame f=current;
        int x=f.cell%scene.width,y=f.cell/scene.width;
        for(auto d:std::array<std::array<int,2>,4>{{{1,0},{0,1},{0,-1},{-1,0}}}) {
            int i=x+d[0],j=y+d[1];
            if(i<0 || j<0 || i>=scene.width-1 || j>=scene.height-1) continue;
            int next=j*scene.width+i;
            if(art::randomAt(f.cell,next,730)<.76f+.12f*d[0]) kindle(next,f.hops-1);
        }
        nearby(f.center,14,[&](Tree& t) {light(t,f.hops-1);});
    }
    // Keep expiring cells in the capacity count until every parent has
    // attempted to spread, just as in a single-step simulation.
    if(expired) eraseIf(flames,[&](const Flame& f){return tick-f.birth>=f.duration;});
}

void Interactions::treeStep() {
    for(auto& t:trees) {
        if(t.hidden) continue;
        if(t.scorch>0 && tick-t.lastContact>8*Hertz)
            t.scorch=std::max(0.f,t.scorch-1.f/(16*Hertz));
        if(t.burning) {
            int age=tick-t.ignition;
            float progress=float(age)/t.burnTime;
            t.charred=std::max(t.charred,art::smooth(progress*1.3f));
            if(t.hops && age==24+int(18*jitter(t,8))) {
                cells(t.root,16,[&](int i){
                    if(distance2(t.root,cellCenter(i))<=16*16) kindle(i,t.hops-1);
                });
                nearby(t.root,24,[&](Tree& other) {
                    Vec d=other.root-t.root;
                    if(&other!=&t && exposed(t.root+d*.25f) && exposed(t.root+d*.5f) && exposed(t.root+d*.75f) &&
                       !covered(t.root+d*.5f)) light(other,t.hops-1);
                });
            }
            if(progress>.53f+.29f*jitter(t,9) && jitter(t,10)<.68f)
                topple(t,along(t.yaw),0);
            if(age>=t.burnTime) putOut(t);
        }
        if(t.fall>=0 && tick>=t.fall && !t.landed) {
            float age=(tick-t.fall)/float(Hertz);
            float u=age/t.fallTime;
            // Start slowly, accelerate under gravity, then bounce and settle.
            float k=u<1?u*u:1-.12f*fabsf(sinf((u-1)*15))*expf(-7*(u-1));
            if(u>=1.5f) {k=1;t.landed=true;}
            t.angle=t.rest*k;
            if(t.landed) {
                Vec mid=t.root+t.dir*(.45f*t.height);
                surface.add({Surface::Trunk,mid,t.dir,3,.45f*t.height,tick});
            }
        }
        if(t.regrow>=0 && tick>=t.regrow && !t.burning) {
            // Decompose an old snag, then grow a new sapling. Never move or
            // delete the original map placement when its page leaves view.
            t.growth=1-art::smooth((tick-t.regrow)/(3.f*Hertz));
            if(t.growth<=0) {
                t.fall=t.regrow=t.ignition=-1;t.charred=t.angle=0;
                t.landed=false;t.dir={};
            }
        } else if(t.growth<1) t.growth=std::min(1.f,t.growth+1.f/(Hertz*7));
    }
}

void Interactions::sweep() {
    // Identical wall and route. The control starts late, while the quench
    // removes the live footprint during the early crossing.
    auto p=[&](float x,float y){return scene.surface(center.x+x,center.y+y);};
    if(tick==0) {
        tank.hull=p(14,-48);
        tank.present=allowed(Tool::Vehicle,tank.hull);
    }
    float a=std::clamp((tick-SweepStart)/float(SweepEnd-SweepStart),0.f,1.f)*2-1;
    tank.aim=p(51*a,-4-15*a*a);
    tank.firing=tank.present && tick>=SweepStart && tick<=SweepEnd && allowed(Tool::Fire,tank.aim);
    if(tank.firing && (tick-SweepStart)%3==0)
        contact(tank.aim,ContactRadius,WallTicks,{4*a,7-1.7f*a*a,0});
    const int start=scenario==Scenario::Timed?LateStart:CrossingStart;
    if(tick==start && vehicle(p(-96,8),p(96,8))) vehicles.back().probe=true;
    if(scenario==Scenario::Quench && tick==QuenchTick) extinguish(center,96);
}

// The flash burns the whole footprint, including the gaps between fires.
// Use ordinary cold blast imprints so snow, grass, shrubs and terrain all
// read the same surface and observer, water and building exclusions.
void Interactions::burnGround() {
    constexpr float radius=Fallout::Radius;
    surface.impact(Surface::Blast,center,radius,tick);
    // The broad stamp feathers out towards the edge. Overlapping lobes
    // break up the rim and carry the scar to the far side of the canopy.
    const int seed=scene.index(center);
    for(int i=0;i<19;++i) {
        const float r=radius*(.22f+.15f*art::randomAt(seed,i,661));
        const float angle=art::Tau*(i+.37f*art::randomAt(seed,i,662))/19;
        const Vec p=center+along(angle)*(radius*(.97f+.03f*art::randomAt(seed,i,663))-r);
        if(allowed(Tool::Fire,p)) surface.impact(Surface::Blast,p,r,tick);
    }
    nearby(center,radius,[&](Tree& t) {
        if(t.hidden || !exposed(t.root) || covered(t.root)) return;
        if(t.lastContact<0) ++totals.scorchedTrees;
        const float d=sqrtf(distance2(center,t.root))/radius;
        const float burn=1-art::smooth((d-.74f+.07f*jitter(t,701))/.31f);
        t.lastContact=tick;
        t.scorch=std::max(t.scorch,.41f+.59f*burn);
    });
}

void Interactions::nuclearStrike() {
    if(tick<Fallout::Impact) return;
    auto& zone=fallout;
    if(tick==Fallout::Impact) {
        if(!allowed(Tool::Blast,center)) return;
        zone.end=tick+Fallout::Duration;
        blast(center,53);
        blast(center,Fallout::PressureRadius,Impulse::Pressure);
        // Stable clusters and gaps, with a few small satellite tongues.
        // Leave water, buildings and the outside of the field untouched.
        const int seed=scene.index(center);
        for(auto site:falloutPatches(center,Fallout::Radius,seed)) {
            if(!allowed(Tool::Fire,site.root) || covered(site.root,site.radius)) continue;
            site.root=scene.surface(site.root.x,site.root.y);
            zone.fires.push_back(site);
        }
    }
    if(!zone.active(tick)) {zone.fires.clear();return;}
    const int age=tick-Fallout::Impact;
    // Refresh persistent damage at a low cadence, including the last instant
    // before expiry. Clearing a source leaves its marks and no live embers.
    if(age%(5*Hertz)==0 || tick+1==zone.end) {
        burnGround();
    }
    if(age==3*Hertz) {
        // A pass just inside the near rim also crosses clear gaps between fires.
        auto at=[&](float x){return scene.surface(center.x+x,center.y-135);};
        if(vehicle(at(-222),at(222))) vehicles.back().probe=true;
    }
}

void Interactions::script() {
    auto p=[&](float x,float y){return scene.surface(center.x+x,center.y+y);};
    auto place=[&](Vec target){
        if(build(target)) depot=target;
        else for(int r=5;r<=65;r+=5) for(int i=0;i<12;++i) {
            Vec option=target+along(art::Tau*i/12)*float(r);
            if(build(option)) {depot=option;return;}
        }
    };
    switch(scenario) {
        case Scenario::Trees: break;
        case Scenario::Nuclear: nuclearStrike(); break;
        case Scenario::Tank:
        case Scenario::Timed:
        case Scenario::Quench:
            sweep();
            break;
        case Scenario::Blast:
            if(tick==1) blast(p(-9,6),48);
            break;
        case Scenario::Shockwave:
            if(tick==1) blast(p(-9,6),58,Impulse::Pressure);
            break;
        case Scenario::Impact:
            if(tick==1) contact(p(-7,5),ContactRadius,1,{},Residue::ScorchAndSmoke);
            break;
        case Scenario::Firewall:
            // A short swept line of independent, moving sources. The path is
            // illustrative. Neither the tank nor its weapons run in this tool.
            if(tick<=55 && (tick-1)%3==0) {
                float a=(tick-28)/27.f;
                float shift=art::randomAt(tick,1,701)-.5f;
                float drift=art::randomAt(tick,2,701)-.5f;
                contact(p(53*a,-8-17*a*a+shift*7),ContactRadius,WallTicks,
                        {4.6f*a+shift*1.65f,8+drift*4,0},Residue::ScorchAndSmoke);
            }
            break;
        case Scenario::Fire:
            if(tick==1) ignite(p(-7,5),20);
            break;
        case Scenario::Vehicle:
            if(tick==1) vehicle(p(-85,13),p(125,-12));
            break;
        case Scenario::Building:
            if(tick==1) place(p(-2,3));
            if(tick==156 && totals.placed) clear(depot);
            break;
        case Scenario::Mixed:
        case Scenario::Stress:
            if(tick==1) {
                place(p(90,25));
                vehicle(p(-126,-32),p(126,-84));
                ignite(p(-39,36),20);
            }
            if(tick==36) blast(p(10,0),43);
            if(tick==96) ignite(p(57,-40));
            if(tick==142) blast(p(-86,-17),32);
            if(tick==222 && totals.placed) clear(depot);
            if(scenario==Scenario::Stress && tick<310) {
                if(tick==1 || tick==126) {
                    for(int j=-1;j<=1;++j) for(int i=-2;i<=2;++i)
                        ignite(p(51*i,56*j),23);
                    for(int j=-1;j<=1;++j) vehicle(p(-122,j*63),p(115,j*39+6));
                }
                if(tick%18==0) blast(p(204*art::randomAt(tick,0,244)-102,110*art::randomAt(tick,1,243)-55),32);
            }
            break;
    }
}

void Interactions::advance(int ticks) {
    while(ticks-->0) {
        ++tick;
        eraseIf(bursts,[&](const Burst& b){return tick-b.birth>=Hertz*3;});
        if(scenario!=Scenario::Trees) script();
        // Lay the grass as the pressure front reaches it. Extend the
        // footprint every tenth of a second, separately from the dust.
        for(const auto& b:bursts) if(b.kind==Impulse::Pressure) {
            int age=tick-b.birth;
            if(age>0 && age<=WaveTicks && age%3==0)
                surface.add({Surface::Gust,b.center,{1,0,0},b.radius*age/WaveTicks,0,tick});
        }
        // With the pointer still, renew on simulation ticks only. A pause
        // cannot keep allocating contacts or age the current patch.
        if(painting && (!allowed(Tool::Fire,tip) || !dab(tip))) stopPainting();
        if(!contacts.empty()) contactStep();
        if(!vehicles.empty()) moveVehicles();
        if(!flames.empty() || !cooldown.empty()) fireStep();
        treeStep();
        tank.exposed=false;
        if(!vehicles.empty() && (!contacts.empty() || tank.present || fallout.active(tick))) exposureStep();
    }
    refresh();
}
} // namespace veg
