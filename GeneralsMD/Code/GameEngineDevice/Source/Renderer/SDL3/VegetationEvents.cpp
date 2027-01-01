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

// Match ground clouds to a witnessed SCUD impact. Generic toxin sprays,
// anthrax bombs and mobile launchers do not acquire a permanent footprint.
int Battlefield::toxinStart(Vec at,WeaponMark::Kind kind,unsigned owner,std::vector<WeaponMark>& history) const {
    if(!owner || kind>WeaponMark::Gamma || !surface.contains(at.x,at.y)) return -1;
    const auto range=toxins.equal_range(surface.cell(at.y)*surface.cellsX+surface.cell(at.x));
    WeaponMark* fresh=nullptr;
    for(auto it=range.first;it!=range.second;++it) {
        if(it->second>=history.size()) continue;
        auto& hit=history[it->second];
        if(hit.kind!=kind || fabsf(hit.x-at.x)>1 || fabsf(hit.y-at.y)>1) continue;
        if(hit.owner==owner) return hit.tick;
        // The initial FX and its cleanup object can arrive a tick apart.
        // Never bind a later spray or missile to an old, empty crater.
        if(!hit.owner && tick>=hit.tick && tick-hit.tick<=clock.ticks(4)) fresh=&hit;
    }
    if(!fresh) return -1;
    fresh->owner=owner;
    return fresh->tick;
}

void Battlefield::remember(const WeaponMark& mark,size_t index) {
    if(mark.kind<=WeaponMark::Gamma)
        toxins.emplace(surface.cell(mark.y)*surface.cellsX+surface.cell(mark.x),index);
    if(mark.kind==WeaponMark::Beam) {
        if(mark.owner) beamPulses.push_back({mark.owner,{mark.x,mark.y,0}});
        if(mark.launcher) beamTips[mark.launcher]={index,mark.tick};
    }
}

constexpr int MergeFrames=9; // 0.3 game seconds

void Battlefield::restore(const WeaponMark& mark,size_t index,int now,float ticksPerGameSecond) {
    if(!surface.contains(mark.x,mark.y)) return;
    surface.imprint(mark);
    remember(mark,index);
    // Later stages are often a fraction of a unit away from the initial
    // centre. Resume the merge window without replaying pressure or fire.
    if(mark.kind==WeaponMark::Heavy && mark.tick>0 && now>=mark.tick &&
       now-mark.tick<=Clock(ticksPerGameSecond).ticks(MergeFrames) && recent.size()<256) {
        Detonation d{{mark.x,mark.y,0},mark.tick};
        d.scar=mark.radius;
        d.mark=index;
        d.painted=d.resolved=true;
        recent.push_back(d);
    }
}

void Battlefield::impact(WeaponMark mark,unsigned source,bool visible,std::vector<WeaponMark>& history,int hitFrame) {
    WeaponMark prior{};
    if(mark.kind==WeaponMark::Beam) {
        auto last=beamTips.find(source);
        if(last!=beamTips.end()) {
            if(last->second.index<history.size()) {
                auto& tip=history[last->second.index];
                prior=tip;
                tip.launcher=0;
            }
            beamTips.erase(last);
        }
        mark.launcher=source;
    }
    if(tick<0 || !visible || !surface.contains(mark.x,mark.y) || !(mark.radius>0)) return;
    mark.tick=std::max(tick,hitFrame);
    mark.radius=std::clamp(mark.radius,mark.kind==WeaponMark::Heat ? 4.f : 6.f,96.f);
    auto stamp=[&](const WeaponMark& contact) {
        if(history.size()>=WeaponMark::MaxMarks ||
           !surface.canImprint({contact.x,contact.y,0},contact.radius)) return;
        const bool changed=surface.imprint(contact);
        // A new pulse or hazard can matter even on ground that is already black.
        if(!changed && !contact.owner && !contact.launcher && contact.kind>=WeaponMark::Beam) return;
        remember(contact,history.size());
        history.push_back(contact);
    };
    if(mark.kind==WeaponMark::Beam) {
        // Spread samples along the path, never between different launchers
        // or across a break in visibility, a teleport or a second firing.
        if(prior.launcher) {
            const auto& a=prior;
            const float dx=mark.x-a.x,dy=mark.y-a.y,dist=sqrtf(dx*dx+dy*dy);
            const float step=std::clamp(.35f*std::min(a.radius,mark.radius),3.f,9.f);
            if(dist<=64.f) for(float s=step;s<dist;s+=step) {
                const float t=s/dist;
                stamp({a.x+t*dx,a.y+t*dy,a.radius+t*(mark.radius-a.radius),WeaponMark::Beam});
            }
        }
    }
    stamp(mark);
}

void Battlefield::beginRadiation() {
    for(auto it=waitingRadiation.begin();it!=waitingRadiation.end();) {
        if(tick>=it->second) it=waitingRadiation.erase(it);
        else ++it;
    }
    radiationZones.erase(std::remove_if(radiationZones.begin(),radiationZones.end(),[&](const auto& zone) {
        return tick>=zone.expires;
    }),radiationZones.end());
    for(auto& zone:radiationZones) zone.active=false;
}

// A tactical radiation pocket should never start a full nuclear firestorm.
// Small contamination fades, larger pockets kill the vegetation at the core.
void Battlefield::radiationContact(unsigned owner,Vec at,float radius,int expires,std::vector<WeaponMark>& history) {
    if(tick<0 || tick>=expires || !(radius>=4 && radius<100) || !surface.contains(at.x,at.y)) return;
    if(radius<30) {
        scorch(at,radius);
        return;
    }
    if(waitingRadiation.emplace(owner,expires).second)
        impact({at.x,at.y,radius*.72f,WeaponMark::Heat},0,true,history);
}

RadiationZone* Battlefield::radiation(uint32_t owner,Vec at,float radius,int born,int expires) {
    if(tick<0 || tick>=expires || tick<born || !surface.contains(at.x,at.y) || !(radius>=100)) return nullptr;
    radius=std::min(radius,300.f);
    auto it=std::find_if(radiationZones.begin(),radiationZones.end(),[&](const auto& z){return z.owner==owner;});
    if(it==radiationZones.end()) {
        // Paint once, even when all fire slots are occupied. A submerged
        // strike stains the bed without taking a slot or sending heat pulses.
        if(radiationZones.size()>=MaxRadiationZones || !surface.touchesLand(at,radius)) {
            if(waitingRadiation.emplace(owner,expires).second) surface.fallout(at,radius);
            return nullptr;
        }
        const bool painted=!waitingRadiation.erase(owner) && surface.fallout(at,radius);
        const int seed=surface.cell(at.y)*surface.cellsX+surface.cell(at.x);
        radiationZones.push_back({owner,at,radius,born,expires,-1,false,falloutPatches(at,radius,seed)});
        it=radiationZones.end()-1;
        if(painted) it->ashVersion=surface.ashVersion;
        // Only an impact may knock down trees. A delayed radiation pulse,
        // a revealed field or a loaded save must never create another wave.
        if(tick-born<=clock.ticks(2)) {
            auto hit=std::find_if(shocks.begin(),shocks.end(),[&](const Wave& w) {
                return tick-w.start<clock.ticks(6) && distance2(at,w.origin)<100;
            });
            if(hit!=shocks.end()) hit->radius=std::max(hit->radius,radius*.91f);
        }
    }
    it->active=true;
    it->born=std::min(it->born,born);
    it->expires=expires;
    // The source already saves its start tick. Reconstruct the latest
    // five-second pulse even if a load or slow draw lands between pulses.
    constexpr int interval=5*30;
    const int elapsed=clock.frame(tick-it->born);
    const int pulse=tick+1>=expires ? tick : it->born+clock.ticks(elapsed/interval*interval);
    if(pulse>it->lastStamp) {
        it->lastStamp=pulse;
        if(contacts.size()<256) contacts.push_back({at,radius,pulse});
        ++scorches;
    }
    return &*it;
}

// Fallout is sampled at render sync. On a slow draw the first tree pass
// can be several ticks later than the field that burned the bank. Use the
// owner's saved birth tick only for newly painted fallout under this tree.
int Battlefield::treeConsumptionTick(Vec root,uint64_t previousAsh) const {
    int start=tick;
    for(const auto& zone:radiationZones) {
        if(zone.ashVersion>previousAsh && distance2(root,zone.center)<=zone.radius*zone.radius)
            start=std::min(start,zone.born);
    }
    return start+clock.ticks(180);
}

Battlefield::Battlefield(int w,int h,int border,std::vector<uint8_t> wet,int viewer)
    :surface(w,h,border,std::move(wet)),observer(viewer) {}

void Battlefield::capture(Motion& out) const {
    out.observer=observer;
    out.tick=tick;
    out.waves=shocks;
    surface.collectStamps(out.stamps);
    out.treads.clear();
    for(const auto& [id,tread]:treads)
        if(tread.last==tick) out.treads.emplace_back(id,tread.at);
    out.scorchTimers.assign(burnt.begin(),burnt.end());
    const auto byId=[](const auto& a,const auto& b) {return a.first<b.first;};
    std::sort(out.treads.begin(),out.treads.end(),byId);
    std::sort(out.scorchTimers.begin(),out.scorchTimers.end(),byId);
}

bool Battlefield::resume(const Motion& in,int now,float ticksPerGameSecond) {
    if(in.observer!=observer || in.tick<0 || in.tick>now || tick>=0) return false;
    clock=Clock(ticksPerGameSecond);
    const auto frame=clock.frame(now);
    for(const auto& s:in.stamps) {
        if(s.end()<=frame) continue;
        // A save with Modern water can be loaded with bed marks disabled.
        if(s.kind==Surface::Blast && !surface.canImprint(s.p,s.radius)) continue;
        surface.add(s);
    }
    for(const auto& w:in.waves)
        if(surface.contains(w.origin.x,w.origin.y)) shocks.push_back(w);
    for(const auto& [id,at]:in.treads)
        if(surface.contains(at.x,at.y)) treads[id]={at,in.tick};
    for(const auto& [key,until]:in.scorchTimers)
        if(until>now) burnt.emplace(key,until);
    // Leave the first advance to the renderer. Do not fire the weapon
    // again, call pressure(), or age the saved wave twice.
    tick=in.tick;
    return true;
}

bool Battlefield::advance(int now,int viewer,float ticksPerGameSecond) {
    clock=Clock(ticksPerGameSecond);
    if(viewer!=observer || now<tick) {
        surface.reset();
        treads.clear();
        burnt.clear();
        shocks.clear();
        recent.clear();
        contacts.clear();
        fires.clear();
        fieldFires.clear();
        treeFires.clear();
        wallPlumes.clear();
        radiationZones.clear();
        waitingRadiation.clear();
        beamTips.clear();
        beamPulses.clear();
        toxins.clear();
        observer=viewer;
        tick=-1;
        tracks=scorches=blasts=toppled=singed=0;
    }
    if(tick==now) return false;
    // Consecutive pulses are about 0.3 game seconds apart. At 60 Hz and
    // half speed that is 36 ticks, while at 15 Hz and double speed it is 2-3.
    const int maxGap=clock.ticks(15);
    for(auto it=beamTips.begin();it!=beamTips.end();) {
        if(now<it->second.tick || now-it->second.tick>maxGap) it=beamTips.erase(it);
        else ++it;
    }
    // Expire a hidden vehicle's anchor before accepting another sample.
    // Never join a line through fog, a teleport or a gap in the replay.
    for(auto i=treads.begin();i!=treads.end();) {
        if(i->second.last!=tick || now-tick>clock.ticks(4)) i=treads.erase(i);
        else ++i;
    }
    for(auto i=burnt.begin();i!=burnt.end();) {
        if(now>=i->second) i=burnt.erase(i);
        else ++i;
    }
    const int mergeTicks=clock.ticks(MergeFrames);
    recent.erase(std::remove_if(recent.begin(),recent.end(),[&](const Detonation& d) {
        return now-d.start>mergeTicks;
    }),recent.end());
    const int previous=tick;
    tick=now;
    surface.bends.begin(clock.bendFrame(now));
    remaining=128;
    crossed.clear();
    for(auto& wave:shocks) {
        // Five rings over half a game second, including any crossed by a
        // coarse tick. Date each at its own arrival even after a seek.
        while(wave.last<15 && now-wave.start>=clock.ticks(wave.last+3)) {
            wave.last+=3;
            const Surface::Stamp ring{Surface::Gust,wave.origin,{1,0,0},wave.radius*wave.last/15.f,0,
                clock.frame(wave.start)+wave.last};
            if(clock.frame(now)<ring.end()) surface.add(ring);
        }
    }
    shocks.erase(std::remove_if(shocks.begin(),shocks.end(),[&](const Wave& wave){
        if(now-wave.start<=clock.ticks(15)) return false;
        if(previous-wave.start<clock.ticks(15)) crossed.push_back(wave);
        return true;
    }),shocks.end());
    return true;
}

// A slow render can miss the last tick of a wave. Use the arrival time
// at the root, even when the wave has left the active list by this draw.
bool Battlefield::treeHit(Vec root,int previous,int& arrival,Vec& direction) const {
    for(const auto* waves:{&crossed,&shocks}) for(const auto& wave:*waves) {
        const float d2=distance2(root,wave.origin);
        if(d2>wave.radius*wave.radius) continue;
        const float distance=sqrtf(d2);
        const int when=wave.arrival(distance,clock);
        if(when<=previous || when>tick) continue;
        arrival=when;
        direction=distance>.01f ? (root-wave.origin)*(1/distance) : Vec{1,0,0};
        direction.z=0;
        return true;
    }
    return false;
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
        if(surface.add({Surface::Track,track,along,std::max(1.25f,.33f*width),length*.5f,clock.frame(tick),snow}))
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
    burnt[key]=tick+clock.ticks(90);
    radius=std::min(radius,55.f);
    if(surface.impact(Surface::Scorch,at,radius,clock.frame(tick))) {
        ++scorches;
        if(contacts.size()<256) contacts.push_back({at,radius,tick});
    }
}

constexpr float MaxBlastRadius=55.f;

void Battlefield::pressure(Vec at,float radius,float wave) {
    if(!surface.contains(at.x,at.y) || !(radius>=4) || tick<0) return;
    if(surface.impact(Surface::Blast,at,std::min(MaxBlastRadius,radius),clock.frame(tick))) ++blasts;
    if(shocks.size()>=24 || !surface.touchesLand(at,wave)) return;
    for(auto& active:shocks) {
        if(tick-active.start<clock.ticks(4) && distance2(at,active.origin)<16) {
            active.radius=std::max(wave,active.radius);
            return;
        }
    }
    shocks.push_back({at,wave,tick});
}

void Battlefield::blast(Vec at,float radius) {
    pressure(at,radius,radius<18 ? 0.f : std::min(150.f,radius*1.35f));
}

Battlefield::Detonation* Battlefield::findStrike(Vec at) {
    if(tick<0 || !surface.contains(at.x,at.y)) return nullptr;
    for(auto& d:recent) if(distance2(at,d.at)<16.f) return &d;
    if(recent.size()>=256) return nullptr;
    recent.push_back({at,tick});
    return &recent.back();
}

void Battlefield::fallbackBlast(Vec at,float radius) {
    if(!surface.touchesLand(at,std::max(radius,std::min(150.f,1.35f*radius)))) return;
    if(auto* d=findStrike(at)) d->fallback=std::max(d->fallback,radius);
}

VegetationEffects::Effect Battlefield::flameAt(Vec root) const {
    using VegetationEffects::Effect;
    // Submerged marks can stain the bed, but only a dry root can catch fire.
    if(!surface.contains(root.x,root.y)) return Effect::Off;
    const int cell=surface.cell(root.y)*surface.cellsX+surface.cell(root.x);
    if(surface.wet(cell) || !surface.observable(cell)) return Effect::Off;
    for(const auto& d:recent)
        if(d.heat>0 && distance2(root,d.at)<=d.heat*d.heat)
            return d.blue ? Effect::BlueFlame : Effect::Flame;
    return Effect::Off;
}

bool Battlefield::strike(Vec at,VegetationEffects::Hit hit,std::vector<WeaponMark>& history,int hitFrame) {
    using VegetationEffects::Effect;
    // A charge can land entirely in the shallows. Test the pigment's own
    // footprint there. Only land can receive a pressure wave or heat.
    const bool land=surface.touchesLand(at,std::max({hit.radius,hit.wave,hit.scar}));
    const bool temporaryBlast=hit.scar==0 && (hit.effect==Effect::Blast || hit.effect==Effect::Heavy);
    const float bedRadius=temporaryBlast ? std::min(MaxBlastRadius,hit.radius) : hit.scar;
    if(hit.effect!=Effect::Off && !land && !surface.canImprint(at,bedRadius)) return false;
    auto* d=findStrike(at);
    if(!d) return false;
    if(!d->resolved) {
        d->at=at;
        // Use the same merge window before and after restoring this hit.
        d->start=std::max(d->start,hitFrame);
    }
    d->resolved=true;
    if(hit.effect==Effect::Off) return false;
    const bool fire=VegetationEffects::flame(hit.effect);
    if(fire) {
        if(land) scorch(at,hit.radius);
        d->blue|=hit.effect==Effect::BlueFlame;
    } else if(land || temporaryBlast) {
        d->radius=std::max(d->radius,hit.radius);
        if(hit.wave>d->wave && d->painted) {
            for(auto& wave:shocks) if(distance2(d->at,wave.origin)<16.f && wave.start>=d->start)
                wave.radius=std::max(wave.radius,hit.wave);
        }
        d->wave=std::max(d->wave,hit.wave);
    }
    // Commit immediately for a save on the impact tick. Merge repeated
    // heat separately from the explosion that may have started the fire.
    float& scar=fire ? d->heat : d->scar;
    if(hit.scar<=scar) return false;
    scar=hit.scar;
    // An expanding warhead may deliver its strongest band last. Enlarge
    // that one saved mark in place, keeping a stable centre and index.
    if(d->mark<history.size() && hit.kind==WeaponMark::Heavy && history[d->mark].kind==hit.kind) {
        auto& mark=history[d->mark];
        mark.radius=hit.scar;
        return surface.imprint(mark);
    }
    const size_t before=history.size();
    impact({at.x,at.y,hit.scar,hit.kind},0,true,history,hitFrame);
    if(history.size()==before) return false;
    if(hit.kind==WeaponMark::Heavy) d->mark=before;
    return true;
}

void Battlefield::finish() {
    for(auto& d:recent) {
        if(d.painted) continue;
        if(d.radius>0) pressure(d.at,d.radius,d.wave);
        else if(!d.resolved && d.fallback>0) blast(d.at,d.fallback);
        else continue;
        d.painted=true;
    }
    surface.update(clock.frame(tick));
}

bool TreeReaction::expired(int now,Clock clock) const {
    return consumed<0 && (scorched<0 || now-scorched>=clock.ticks(720)) &&
        (start<0 || now-start>=clock.ticks(600));
}
bool TreeReaction::step(int now,Clock clock) {
    const float oldSin=sine,oldShade=shade,oldGrowth=growth;
    const float age=clock.age(now-start);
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
    shade=scorched<0?1.f:.32f+.68f*art::smooth((clock.age(now-scorched)-480)/240.f);
    if(consumed>=0) {
        // Keep the initial shock wave, then consume the crown during the
        // fire. A restored cold scar starts in the final pose.
        growth=art::smooth(clock.age(consumed-now)/90.f);
        shade=.21f;
        if(!growth) down=true;
    }
    return oldSin!=sine || oldShade!=shade || oldGrowth!=growth;
}
Vec TreeReaction::rotate(Vec p) const {
    p=p*growth;
    const float forward=dot(direction,p);
    const float shift=(cosine-1)*forward+sine*p.z;
    return {p.x+shift*direction.x,p.y+shift*direction.y,cosine*p.z-sine*forward};
}
} // namespace veg
