#include "Vegetation/VegetationEvents.h"

#include "Platform/FireSmokePolicy.h"

namespace veg {
FireSite FireSite::identify(const char* name) {
    using FireSmokePolicy::sameName;
    // FireLook also tags exhausts, transient weapon flashes and explosions.
    // Those must keep their original art and never ignite vegetation.
    const bool blue=sameName(name,FireSmokePolicy::BlueWallTemplate);
    if(blue || sameName(name,FireSmokePolicy::WallTemplate)) return {{},10.f,true,blue};
    if(sameName(name,"FireFactionLarge")) return {{},10.f};
    if(sameName(name,"FireFactionMedium") || sameName(name,"FireTreeSmall")
            || sameName(name,"FireBurningBarricade01") || sameName(name,"FireBurningBarricade02"))
        return {{},7.f};
    if(sameName(name,"FireFactionSmall") || sameName(name,"FireTreeSmaller")
            || sameName(name,"FireTankSmall") || sameName(name,"FireBuildingSmall")
            || sameName(name,"FireSmallContinuous"))
        return {{},4.5f};
    return {};
}

// A sweeping turret normally deposits one segment every two retail frames.
// On a coarse clock the aim/fire cycle still needs two ticks. Resample only
// the visible plume between consecutive live impacts from the same tank.
FireSite::WallSpacing FireSite::spacingFrom(const FireSite& older) const {
    if(!wall || !older.wall || !source || source!=older.source || blue!=older.blue) return {};
    const float gap=older.wallAge-wallAge;
    const Vec d=center-older.center;
    const float span=d.x*d.x+d.y*d.y;
    if(gap<=.07f || gap>.30f || fabsf(d.z)>radius || span<radius*radius ||
        span>radius*radius*100.f) return {};
    // Match 15 deposits per game second. Split fractional gaps without
    // assigning a whole extra flame to a fraction of a missed deposit.
    const float desired=gap*15.f;
    const int intervals=std::min(4,int(ceilf(desired-.01f)));
    return {intervals,std::min(1.f,(desired-1.f)/(intervals-1))};
}

FireSite FireSite::between(const FireSite& older,float fraction) const {
    FireSite sample=*this;
    sample.center=center+(older.center-center)*fraction;
    sample.wallAge=wallAge+(older.wallAge-wallAge)*fraction;
    return sample;
}

// Let the original curls lead the ignition, then dim them as the hot core
// fills in. Other volume fires still replace their particle flame completely.
float FireSite::spriteWeight() const {
    return wall ? .48f-.18f*art::smooth(wallAge/1.15f) : 0.f;
}

void FireSite::append(std::vector<Emitter>& out,int id,float seconds,float fade,float wind) const {
    if(!(radius>0 && fade>0)) return;
    // The live front is supplied by the game. Reconstruct tongues and rising
    // soot from its ID and the simulation clock, with no extra particles or RNG.
    const auto pick=[&](int i) {return fp::unit(fp::hash(id,731,i));};
    const float phase=pick(0), r=radius;
    const float lean=wind*(.23f+.13f*sinf(seconds*3-center.x*.047f));
    const float pulse=.87f+.13f*sinf(6*seconds+phase*14);
    const float tint=blue?Emitter::Blue:0;
    // The base rolls outward first, then the tongues rise. Broaden only
    // the visible plume. The contact and scorch still use the weapon radius.
    float spread=0, lift=1, width=r;
    if(wall) {
        spread=art::smooth(wallAge/(.88f+.32f*pick(1)));
        lift=.34f+.90f*art::smooth((wallAge-.10f)/(1.1f+.4f*pick(2)));
        width*=1.f+(1.04f+.28f*pick(3))*spread;
    }
    const float side=r*(1.f+.86f*spread);
    const float h=r*(1.91f+1.4f*phase)*pulse*lift;
    out.push_back({center+Vec{0,0,.65f},tint+(1.24f-.28f*spread)*fade,{width*.68f,width*.62f,h},lean});
    for(int j=0;j<3;++j) {
        const float a=(phase+j/3.f)*art::Tau;
        const float reach=wall ? r*(.4f+spread*(.2f+.22f*pick(j+7))) : r*.4f;
        const Vec pos=center+Vec{cosf(a)*reach,sinf(a)*reach,.5f};
        const float bend=.86f+.18f*sinf(9.f*seconds+phase*8+j*2);
        out.push_back({pos,tint+(1.06f-.22f*spread)*fade,
            {side*.41f,side*.44f,r*(.73f+1.34f*pick(j+4))*bend*lift},lean*.75f});
    }
    // Non-wall fires already have their own associated smoke systems.
    if(!wall) return;
    for(int j=0;j<3;++j) {
        // A fresh impact has no column of old smoke above it.
        const float age=wallAge*.42f-(j+.28f*phase)/3.f;
        if(age<=0) continue;
        const float t=age-floorf(age);
        const float k=pick(j+10);
        Vec at=center+Vec{wind*(.78f+.62f*k+1.6f*t)*t,.47f*sinf(4*t+8*k),.64f+5.25f*t}*r;
        const float size=r*(.74f+1.02f*t)*(.85f+.34f*k);
        const float opacity=art::smooth(t*5)*art::smooth(2.15f*(1-t));
        out.push_back({at,-.62f*opacity*fade,{size,size,size*1.18f},wind*(.17f+.33f*t)});
    }
    if(snow) {
        const float age=wallAge/.7f+phase;
        const float u=age-floorf(age),mistWidth=r*(.78f+u*.58f);
        Vec mist=center+Vec{wind*u*r,2.f*sinf(phase*19+u*3),3+u*18};
        out.push_back({mist,-1.23f*fade*art::smooth(4*u*(1-u)),{mistWidth,mistWidth,mistWidth*1.35f},.27f*wind});
    }
}

namespace {
float distance2(Vec a,Vec b) {
    const Vec delta=a-b;
    return delta.x*delta.x+delta.y*delta.y;
}
Vec radial(float a) {return {cosf(a),sinf(a),0};}
}

std::vector<FalloutPatch> falloutPatches(Vec center,float radius,int seed) {
    std::vector<FalloutPatch> sites;
    sites.reserve(80);
    constexpr int clusters=34;
    for(int i=0;i<clusters;++i) {
        auto rand=[&](int n){return art::randomAt(seed,i,n);};
        float a=(i*.381966f+rand(10)*.19f)*art::Tau;
        Vec focus=i?center+radial(a)*(sqrtf((i+rand(11))/clusters)*radius*.86f):center;
        const float size=7+10*rand(12);
        const int count=1+int(2.45f*rand(13));
        for(int j=0;j<count;++j) {
            float r=j?size*(.41f+.42f*rand(15+j)):size;
            Vec root=focus+radial(art::Tau*rand(20+j))*(j*size*.78f);
            if(distance2(root,center)>(radius-r)*(radius-r)) continue;
            sites.push_back({root,r,fp::hash(seed,i,37+j)});
        }
    }
    return sites;
}

void falloutScorch(Surface& ground,Vec center,float radius,int seed,int tick) {
    ground.impact(Surface::Blast,center,radius,tick);
    // Overlapping lobes break up the rim while keeping the ash inside the hazard.
    for(int i=0;i<19;++i) {
        const float r=radius*(.22f+.15f*art::randomAt(seed,i,661));
        const float angle=art::Tau*(i+.37f*art::randomAt(seed,i,662))/19;
        const Vec p=center+radial(angle)*(radius*(.97f+.03f*art::randomAt(seed,i,663))-r);
        if(ground.contains(p.x,p.y)) ground.impact(Surface::Blast,p,r,tick);
    }
}

bool FalloutPatch::append(std::vector<Emitter>& emitters,Vec p,float extent,float seconds,
                           float age,float fade,float wind,bool full) const {
    auto rand01=[](int s,int k){return art::randomAt(s,k,539);};
    auto cycle=[](float value){return value-floorf(value);};
    // The flame front travels out from the impact. Individual
    // clusters catch at different times and flicker out of phase.
    const float delay=sqrtf(distance2(root,p))*.003f+.29f*rand01(seed,5);
    const float phase=rand01(seed,9);
    const float fuel=art::smooth((age-delay)*2.15f)*fade*(.73f+.27f*rand01(seed,17));
    if(fuel<=0) return false;
    const float height=.89f+.19f*sinf(age*(1.14f+1.46f*phase)+phase*19);
    // Ignition races through the brush and subsides to isolated
    // tongues while the radiation remains. Keep roots inside the zone.
    const float surge=1.f-art::smooth((age-delay-.6f)/5.6f);
    const float reach=extent-sqrtf(distance2(root,p));
    const float r=std::min(reach,radius*height*(.79f+.47f*fuel+.74f*surge));
    if(!full) {
        emitters.push_back({root+Vec{0,0,.65f},1.38f*fuel,{r*.85f,r*.78f,r*(1.91f+1.4f*phase)},wind*.25f});
    } else FireSite{root,r}.append(emitters,int(seed),seconds,fuel,wind);
    // Short dark wisps at the largest bases leave the surrounding
    // radiation haze and its full footprint easy to distinguish.
    if(full && radius>12.f) {
        float t=cycle(age*.47f+rand01(seed,20));
        Vec at=root+Vec{wind*(.44f+1.6f*t)*t,.28f*sinf(6*t),1.08f+2.8f*t}*r;
        float w=r*(.57f+.74f*t);
        const float soot=-.34f*fuel*art::smooth(4*t*(1-t));
        if(soot<-.005f) emitters.push_back({at,soot,{w,w,w*1.26f},wind*.27f});
    }
    return true;
}

void Battlefield::beginRadiation() {
    radiationZones.erase(std::remove_if(radiationZones.begin(),radiationZones.end(),[&](const auto& zone) {
        return tick-zone.lastStamp>=32*30;
    }),radiationZones.end());
    for(auto& zone:radiationZones) zone.active=false;
}

RadiationZone* Battlefield::radiation(uint32_t owner,Vec at,float radius,int born,int expires) {
    if(tick<0 || tick>=expires || tick<born || !surface.contains(at.x,at.y) || !(radius>=100)) return nullptr;
    radius=std::min(radius,300.f);
    auto it=std::find_if(radiationZones.begin(),radiationZones.end(),[&](const auto& z){return z.owner==owner;});
    const int seed=surface.cell(at.y)*surface.cellsX+surface.cell(at.x);
    if(it==radiationZones.end()) {
        if(radiationZones.size()>=MaxRadiationZones) {
            auto oldest=std::min_element(radiationZones.begin(),radiationZones.end(),
                [](const auto& a,const auto& b){return a.lastStamp<b.lastStamp;});
            if(oldest->active || oldest->expires>tick) return nullptr;
            radiationZones.erase(oldest);
        }
        radiationZones.push_back({owner,at,radius,born,expires,tick-150,false,falloutPatches(at,radius,seed)});
        it=radiationZones.end()-1;
        // Only an impact may knock down trees. A delayed radiation pulse,
        // a revealed field or a loaded save must never create another wave.
        if(tick-born<=2) {
            auto hit=std::find_if(shocks.begin(),shocks.end(),[&](const Wave& w) {
                return tick-w.start<6 && distance2(at,w.origin)<100;
            });
            if(hit!=shocks.end()) hit->radius=std::max(hit->radius,radius*.91f);
        }
    }
    it->active=true;
    it->born=std::min(it->born,born);
    it->expires=expires;
    if(tick-it->lastStamp>=150 || (tick+1>=expires && tick!=it->lastStamp)) {
        falloutScorch(surface,at,radius,seed,tick);
        it->lastStamp=tick;
        if(contacts.size()<256) contacts.push_back({at,radius});
        ++scorches;
    }
    return &*it;
}

Battlefield::Battlefield(int w,int h,int border,std::vector<uint8_t> wet,int viewer)
    :surface(w,h,border,std::move(wet)),observer(viewer) {}

bool Battlefield::advance(int now,int viewer) {
    if(viewer!=observer || now<tick) {
        surface.reset();
        treads.clear();
        burnt.clear();
        shocks.clear();
        contacts.clear();
        fires.clear();
        wallPlumes.clear();
        radiationZones.clear();
        observer=viewer;
        tick=-1;
        tracks=scorches=blasts=toppled=singed=0;
    }
    if(tick==now) return false;
    // Expire a hidden vehicle's anchor before accepting another sample.
    // Never join a line through fog, a teleport or a gap in the replay.
    for(auto i=treads.begin();i!=treads.end();) {
        if(i->second.last!=tick || now-tick>4) i=treads.erase(i);
        else ++i;
    }
    for(auto i=burnt.begin();i!=burnt.end();) {
        if(now>=i->second) i=burnt.erase(i);
        else ++i;
    }
    tick=now;
    remaining=128;
    for(auto& wave:shocks) {
        const int age=std::clamp(now-wave.start,0,15);
        if(age<1 || wave.last==age) continue;
        // The wave only presses the grass. The original impact owns all scorch.
        if(age-wave.last>=3 || age==15) {
            // A replay seek may skip the whole wave. Date its last ring
            // at the actual arrival, so a late render cannot revive it.
            const Surface::Stamp ring{Surface::Gust,wave.origin,{1,0,0},wave.radius*age/15.f,0,wave.start+age};
            if(now<ring.end()) surface.add(ring);
            wave.last=age;
        }
    }
    shocks.erase(std::remove_if(shocks.begin(),shocks.end(),[&](const Wave& wave){
        return now-wave.start>15;
    }),shocks.end());
    return true;
}

void Battlefield::vehicle(uint32_t id,Vec at,float halfWidth,bool snow) {
    if(!surface.contains(at.x,at.y)) return;
    auto& tread=treads[id];
    const int previous=tread.last;
    if(previous==tick) return;
    tread.last=tick;
    Vec delta=at-tread.at;
    const float squared=delta.x*delta.x+delta.y*delta.y;
    if(previous<0 || !remaining || squared>24*24 || fabsf(delta.z)>10) {
        tread.at=at;
        return;
    }
    // Accumulate small moves. Stationary and paused vehicles cost no stamps.
    if(squared<3.5f*3.5f) return;
    const float length=sqrtf(squared);
    const Vec along{delta.x/length,delta.y/length,0};
    const Vec side{-along.y,along.x,0};
    const Vec middle=(at+tread.at)*.5f;
    tread.at=at;
    const float width=std::clamp(halfWidth,2.5f,12.f);
    for(float offset:{-.70f,.70f}) {
        const Vec track=middle+side*(offset*width);
        if(surface.add({Surface::Track,track,along,std::max(1.25f,.33f*width),length*.5f,tick,snow}))
            ++tracks;
    }
    --remaining;
}

void Battlefield::scorch(Vec at,float radius) {
    if(!surface.contains(at.x,at.y) || !(radius>0) || tick<0) return;
    // Nearby segments in a wall can occupy the same half-cell for many ticks.
    // Paint once per site, leaving a trail even as the live front advances.
    const int x=int(floorf(at.x*2/CellSize))+surface.border*2;
    const int y=int(floorf(at.y*2/CellSize))+surface.border*2;
    const int key=y*surface.cellsX*2+x;
    if(burnt.count(key) || burnt.size()>=4096) return;
    burnt[key]=tick+90;
    radius=std::min(radius,26.f);
    if(surface.impact(Surface::Scorch,at,radius,tick)) {
        ++scorches;
        if(contacts.size()<256) contacts.push_back({at,radius});
    }
}

void Battlefield::blast(Vec at,float radius) {
    if(!surface.contains(at.x,at.y) || !(radius>=4) || tick<0) return;
    const float core=std::min(55.f,radius);
    if(surface.impact(Surface::Blast,at,core,tick)) ++blasts;
    if(radius<18 || shocks.size()>=24) return;
    for(const auto& wave:shocks) {
        Vec d=at-wave.origin;
        if(tick-wave.start<4 && dot(d,d)<16 && radius<=wave.radius) return;
    }
    shocks.push_back({at,std::min(150.f,radius*1.35f),tick});
}

void Battlefield::finish() {surface.update(tick);}

bool TreeReaction::expired(int now) const {
    return (scorched<0 || now-scorched>=720) && (start<0 || now-start>=600);
}
bool TreeReaction::step(int now) {
    const float oldSin=sine,oldShade=shade,oldGrowth=growth;
    const int age=now-start;
    if(start>=0 && age>=0) {
        // Settle with a short rebound, then shrink the old trunk before
        // regrowing the original map tree at the same root.
        const float t=std::min(1.f,age/24.f);
        const float bounce=age<24 || age>=42?0.f:.13f*fabsf(sinf((age-24)*.43f))*expf(-(age-24)*.13f);
        const float angle=age>=510?0.f:rest*t*t-bounce;
        sine=sinf(angle);
        cosine=cosf(angle);
        down=age>=24 && age<510;
        growth=age<510 ? 1-art::smooth((age-450)/60.f) : art::smooth((age-510)/90.f);
    }
    shade=scorched<0?1.f:.32f+.68f*art::smooth((now-scorched-480)/240.f);
    return oldSin!=sine || oldShade!=shade || oldGrowth!=growth;
}
Vec TreeReaction::rotate(Vec p) const {
    p=p*growth;
    const float forward=dot(direction,p);
    const float shift=(cosine-1)*forward+sine*p.z;
    return {p.x+shift*direction.x,p.y+shift*direction.y,cosine*p.z-sine*forward};
}
} // namespace veg
