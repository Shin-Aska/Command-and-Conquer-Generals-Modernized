#pragma once
#include "Platform/WaterAircraftRipple.h"
#include <algorithm>
#include <array>
#include <cmath>

// Client-side surface events. Impacts and sinking hulls are saved. Live fields
// are sampled from their damage modules again after a reload or fog change.
namespace WaterInteractions {
enum Kind : unsigned char {
    // 0..2 are the existing rotor, jet and aircraft impact packet kinds.
    Pressure=3, Heat, Poison, Beta, Gamma, Radiation, Disabled, Wreck, SubmergedWreck,
    Debris, DamRelease
};

struct Point { float x=0, y=0, z=0; };
inline bool travels(Kind kind) { return kind==Pressure || kind==Debris; }
struct Pulse {
    Point at;
    float radius=0;
    int start=0;
    Kind kind=Pressure;
    bool fallback=false;
    bool emitted=false;

    bool valid() const {
        return (travels(kind) || kind==Heat || kind==Disabled) && start>=0 &&
               std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z) &&
               radius>0 && radius<=300;
    }
    float lifetime() const {
        if(kind==Disabled) return .30f;
        if(kind==Heat) return .85f;
        if(kind==Debris) return 5.8f;
        // A heavy shell's outgoing wave must outlast the spray, including
        // when several rounds arrive within a single game second.
        return std::clamp(1.7f+.017f*radius+std::clamp((radius-12.f)*.033f,0.f,1.55f),1.8f,6.f);
    }
    float reach() const {
        return travels(kind) ? (std::min)(375.f,19.f+1.85f*radius+std::clamp((radius-12.f)*.95f,0.f,68.f)) :
                               std::clamp(radius*1.35f,12.f,65.f);
    }
};
inline float distance2(Point a,Point b) {
    const float x=a.x-b.x,y=a.y-b.y;
    return x*x+y*y;
}

struct History {
    static constexpr unsigned Capacity=32;
    std::array<Pulse,Capacity> pulses{};
    unsigned count=0;
    int observer=-1, tick=-1;

    void advance(int now,int viewer,float fps) {
        if(viewer!=observer || now<tick) count=0;
        observer=viewer;
        tick=now;
        unsigned n=0;
        for(unsigned i=0;i<count;++i) {
            const auto &p=pulses[i];
            if(p.start<=now && (now-p.start)<fps*p.lifetime()) pulses[n++]=p;
        }
        count=n;
    }

    // Let adjacent impacts share the white water. Count nearby waves in
    // game time so a camera cut or a reload won't brighten the whole salvo.
    float visualStrength(unsigned index,float fps) const {
        const auto &p=pulses[index];
        const float base=std::clamp(.45f+.012f*p.radius,.45f,1.6f);
        float crowd=0;
        if(travels(p.kind)) for(unsigned i=0;i<count;++i) {
            const auto &q=pulses[i];
            if(i==index || q.kind!=p.kind || std::abs(q.at.z-p.at.z)>2.f) continue;
            const float distance=distance2(p.at,q.at);
            const float span=.65f*(p.reach()+q.reach());
            if(distance>=span*span) continue;
            const float age=(tick-q.start)/fps;
            const float wet=std::clamp((std::min)(age*4.f,(q.lifetime()-age)*1.25f),0.f,1.f);
            crowd+=wet*(1.f-distance/(span*span))*(std::min)(1.f,q.radius/p.radius);
        }
        return base/std::sqrt(1.f+crowd*.56f);
    }

    // One weapon can produce an FX list, several damage bands and a body
    // impact. Retain the strongest band without restarting its clock.
    bool add(Pulse p,float fps) {
        if(!p.valid() || p.start!=tick) return false;
        for(unsigned i=0;i<count;++i) {
            auto &old=pulses[i];
            // A splash can coincide with a real explosion. It only replaces
            // the two flat wave particles at the same water contact.
            if(p.kind==Debris || old.kind==Debris) {
                if(old.kind==p.kind && old.start==tick && distance2(p.at,old.at)<.01f &&
                   std::abs(p.at.z-old.at.z)<.1f) return true;
                continue;
            }
            const float separation=old.kind==Heat && p.kind==Heat ? 9.f : 4.f;
            if(tick-old.start>.28f*fps || distance2(p.at,old.at)>separation*separation ||
               std::abs(p.at.z-old.at.z)>2.f) continue;
            if(!old.fallback && p.fallback) return false;
            if(old.fallback==p.fallback && old.kind==p.kind && old.radius>=p.radius) return false;
            p.start=old.start;
            // A stronger pressure band cannot arm spray on a wave-only
            // event. Heat still needs its own first steam emission.
            p.emitted=p.emitted || (p.kind==old.kind && old.emitted);
            old=p;
            return true;
        }
        if(count==Capacity) {
            // A stream of debris must not evict a large wave at ignition.
            unsigned victim=0;
            auto score=[&](const Pulse &a) {return a.radius*(1.f-(tick-a.start)/(fps*a.lifetime()));};
            for(unsigned i=1;i<count;++i) if(score(pulses[i])<score(pulses[victim])) victim=i;
            if(score(pulses[victim])>p.radius) return false;
            pulses[victim]=p;
        } else pulses[count++]=p;
        return true;
    }
};

// DamDie releases the map's single deformable water grid. Sample both sides
// of the wall, so a reversed model still draws water towards the lower side.
struct Breach {
    float x=0,y=0,heading=0,halfWidth=0,probe=0;
    int start=-1;

    bool valid(int now) const {
        return start>=0 && start<=now && std::abs(x)<=1.e6f && std::abs(y)<=1.e6f &&
               std::abs(heading)<=100.f && halfWidth>=12.f && halfWidth<=500.f &&
               probe>=8.f && probe<=500.f;
    }

    struct Flow {
        Point at;
        float dx=0,dy=0,halfWidth=0,age=0,strength=0;
        bool outlet=false;
        float pool=0; // sampled lower level, rebuilt each tick, never serialized
        Flow presented(float delay) const {
            Flow f=*this;
            f.age=(std::max)(0.f,age-delay);
            return f;
        }

        // The rubble's spray bones are at different heights below the lake.
        // Start each stream at the moving lip, then let its drops rejoin
        // the original trajectory on the way down to the pool.
        bool spraySource(const Point &source) const {
            if(!(strength>0) || outlet) return false;
            const float x=source.x-at.x,y=source.y-at.y;
            if(std::abs(x*dx+y*dy)>.3f*halfWidth || std::abs(y*dx-x*dy)>.7f*halfWidth) return false;
            const float gap=at.z-source.z;
            return gap>-.12f*halfWidth && gap<halfWidth*.8f;
        }
        float sprayLift(const Point &source) const {
            if(!spraySource(source)) return 0;
            return (std::max)(0.f,at.z-source.z)*strength*std::clamp(age*2.f,0.f,1.f);
        }

        // Long, crossing swells on the *draw copy* of a flooded cell. Leave
        // untouched cells and the arriving front to the authored wave guide.
        // Limit frequency for coarse grids and motion near the waterline.
        float lift(float x,float y,float rise,float spacing) const {
            if(!(rise>1.f) || !(strength>0) || outlet) return 0;
            x-=at.x; y-=at.y;
            const float run=x*dx+y*dy,across=y*dx-x*dy;
            if(run<=0) return 0;
            const float lane=std::abs(across)/(halfWidth+.53f*run);
            const float envelope=std::clamp((1.36f-lane)*1.2f,0.f,1.f)*
                std::clamp(4.f-run/(5.f*halfWidth),0.f,1.f);
            if(envelope<=0) return 0;
            const float path=run-std::clamp(.43f*halfWidth,24.f,72.f)*age;
            const float scale=1.f/(std::max)(11.f,spacing);
            const float action=std::clamp(1.35f-age*.018f,.48f,1.f);
            const float amplitude=strength*envelope*action*std::clamp((rise-1.f)/12.f,0.f,1.f);
            return amplitude*(1.15f*std::sin((.75f*path+.31f*across)*scale)+
                .76f*std::sin((1.08f*path-.67f*across)*scale+age*.8f));
        }
    };
    template <class WaterLevel>
    Flow sample(int now,float rate,WaterLevel level) const {
        if(!valid(now) || !(rate>0)) return {};
        float dx=-std::sin(heading),dy=std::cos(heading);
        float a,b;
        if(!level(x-dx*probe,y-dy*probe,a) || !level(x+dx*probe,y+dy*probe,b)) return {};
        const float drop=std::abs(a-b);
        if(!(drop>2.f)) return {};
        if(a<b) { dx=-dx; dy=-dy; }
        return {{x,y,(std::max)(a,b)},dx,dy,halfWidth,(now-start)/rate,
                (std::min)(1.f,(drop-2.f)/(.28f*halfWidth)),false,(std::min)(a,b)};
    }
};

struct Event {
    Point at;
    float radius, strength, seconds, duration;
    Kind kind;
    struct Hull {
        float heading,halfBeam,immersion,after;
    } hull{};

    // Share the geometry with the shader. Both use world units.
    float progress() const { return duration>0 ? std::clamp(seconds/duration,0.f,1.f) : 0.f; }
    float front() const {
        const float t=progress();
        return radius*(.045f+.9f*t*(1.45f-.45f*t));
    }
    float width() const { return .032f*radius+(std::min)(.055f*radius,2.4f); }
    float bedRadius() const {
        return kind==Pressure ? (std::max)(2.f,(radius-19.f)*.39f) : radius;
    }
};

// Keep up to two distinct pieces selected by a building's destruction list.
// Only these short model indices cross the client barrier and enter saves.
struct CollapseArt {
    struct Model { const char *name; bool upright; };
    inline static constexpr Model models[]={
        {nullptr,false},{"ABPwrPlant_d03",true},{"ABPwrPlant_d05",true},{"ABPwrPlant_d01",false},
        {"CVGeneric_X01",false},{"CVGeneric_X02",false},{"CVGeneric_X03",false},{"CVGeneric_X07",false}
    };
    unsigned char first=0,second=0;
    void add(unsigned char id) {
        if(!first) first=id;
        else if(!second && first!=id) second=id;
    }
    unsigned char forSlot(unsigned slot) const { return slot==1 ? first : slot==2 ? second : 0; }
};

// Shared fixed-size packet, updated once at the read barrier. Keep the
// aircraft entries already written by this draw, including on river passes.
struct Frame {
    std::array<Event,2*WaterAircraftRipple::MaxEvents> events{};
    unsigned count=0;
    Breach::Flow flow;
    // A collapse stirs the moving grid locally, separate from blast waves.
    static constexpr unsigned MaxCollapses=32;
    // The foam follows the first wet face, then the centre. Keep the
    // foundation and source stable as the crest moves across the footprint.
    struct Foam { Point at; float radius,strength; Point base; unsigned source; CollapseArt art; };
    std::array<Foam,MaxCollapses> foam{};
    unsigned foamCount=0;
    // These rotations are applied to the displayed model only. The object
    // and its collision, pathfinding and saved transform remain untouched.
    struct List { unsigned id; float roll,pitch,drop; };
    std::array<List,12> lists{};
    unsigned listCount=0;
    const List *listFor(unsigned id) const {
        for(unsigned i=0;i<listCount;++i) if(lists[i].id==id) return &lists[i];
        return nullptr;
    }
    struct Steam { Point at; float radius,density; };
    std::array<Steam,24> steam{};
    unsigned steamCount=0;
    void vent(Point p,float radius,float density) {
        if(density<=0) return;
        // Adjacent jets share a plume, independent of how often the weapon
        // updates. Keep the centre on the wet side of the bank.
        for(unsigned i=0;i<steamCount;++i) {
            auto &v=steam[i];
            if(distance2(p,v.at)>144 || std::abs(p.z-v.at.z)>2.f) continue;
            v.radius=(std::max)(v.radius,radius);
            v.density=(std::max)(v.density,density);
            return;
        }
        if(steamCount<steam.size()) steam[steamCount++]={p,radius,density};
    }
    struct Crest { Point at; float front,width,amplitude; };
    std::array<Crest,6> crests{};
    unsigned crestCount=0;
    // Drop the small sub-grid waves from the geometry pass. Their
    // reflections, foam and fine travelling normals still run per pixel.
    void prepareCrests() {
        crestCount=0;
        for(unsigned i=0;i<count && crestCount<crests.size();++i) {
            const auto &e=events[i];
            if(!travels(e.kind) || e.radius<42.f || !(e.duration>0)) continue;
            const float t=e.progress();
            const float amplitude=(std::min)(1.8f,e.strength*e.radius*.013f)*(1.f-t*t);
            crests[crestCount++]={e.at,e.front(),e.width(),amplitude};
        }
    }
    bool intersects(float level,float minX,float minY,float maxX,float maxY) const {
        for(unsigned i=0;i<crestCount;++i) {
            const auto &c=crests[i];
            const float r=c.front+1.5f*c.width;
            if(std::abs(c.at.z-level)<.25f && c.at.x+r>=minX && c.at.x-r<=maxX &&
               c.at.y+r>=minY && c.at.y-r<=maxY) return true;
        }
        return false;
    }
    float height(float x,float y,float level) const {
        float h=0;
        for(unsigned i=0;i<crestCount;++i) {
            const auto &c=crests[i];
            const float dx=x-c.at.x,dy=y-c.at.y;
            const float edge=c.front+1.5f*c.width;
            if(std::abs(dx)>edge || std::abs(dy)>edge || std::abs(c.at.z-level)>=.25f) continue;
            const float u=(std::sqrt(dx*dx+dy*dy)-c.front)/c.width;
            if(u>1.5f || u< -3.85f) continue;
            auto lobe=[](float v) { float l=(std::max)(0.f,1.f-.45f*v*v); return l*l; };
            h+=c.amplitude*(lobe(u)-.42f*lobe(u+2.35f));
        }
        return h;
    }
    void add(Event e) {
        if(!(e.strength>0) || !(e.radius>0) || e.kind==Disabled) return;
        auto score=[](const Event& a) { return a.strength*(std::min)(a.radius,130.f); };
        unsigned i=count;
        // Merge neighbouring jets before applying the packet limit. Reinsert
        // a stronger replacement in order so the next cut drops the weakest.
        if(e.kind==Heat) for(unsigned j=0;j<count;++j) {
            const auto &a=events[j];
            if(a.kind==Heat && std::abs(a.at.z-e.at.z)<2 &&
               distance2(a.at,e.at)<.36f*a.radius*a.radius) {
                if(score(e)<=score(a)) return;
                i=j;
                break;
            }
        }
        if(i==count) {
            if(count==events.size()) {
                if(score(e)<=score(events[count-1])) return;
                --i;
            } else ++count;
        }
        while(i && score(e)>score(events[i-1])) { events[i]=events[i-1]; --i; }
        events[i]=e;
    }
    unsigned append(float (&packet)[WaterAircraftRipple::Registers][4],unsigned used,
                    const float *level=nullptr,bool grid=false,float delay=0) const {
        using namespace WaterAircraftRipple;
        // Header 0.yzw bounds the disturbed bed (half extent, centre).
        // Exclude aircraft and the much wider outgoing surface waves.
        packet[0][1]=packet[0][2]=packet[0][3]=0;
        if(used>=MaxEvents) {
            packet[0][0]=float(MaxEvents);
            return MaxEvents;
        }
        const unsigned first=used;
        float bedLo[2]{},bedHi[2]{};
        bool haveBed=false;
        auto expand=[&](const Event &e) {
            const float p[]={e.at.x,e.at.y};
            const float bed=e.bedRadius();
            for(unsigned k=0;k<2;++k) {
                const float lo=p[k]-e.radius,hi=p[k]+e.radius;
                packet[1][k]=used ? (std::min)(packet[1][k],lo) : lo;
                packet[1][k+2]=used ? (std::max)(packet[1][k+2],hi) : hi;
                if(e.kind>=Wreck) continue;
                bedLo[k]=!haveBed ? p[k]-bed : (std::min)(bedLo[k],p[k]-bed);
                bedHi[k]=!haveBed ? p[k]+bed : (std::max)(bedHi[k],p[k]+bed);
            }
            if(e.kind<Wreck) haveBed=true;
        };
        // Only the impounded surface and the actual flood grid receive flow.
        // The latter carries its rest elevation so the shader can follow the
        // moving crest instead of predicting where a wave guide will travel.
        if(flow.strength>0 && level && ((grid && !flow.outlet) || std::abs(*level-flow.at.z)<.5f)) {
            const unsigned j=HeaderRegisters+EventRegisters*used;
            float *a=packet[j],*b=packet[j+1],*c=packet[j+2];
            const float reach=flow.halfWidth*(flow.outlet ? 2.8f : grid ? 20.f : 9.f);
            a[0]=flow.at.x; a[1]=flow.at.y; a[2]=flow.at.z; a[3]=reach;
            b[0]=flow.dx; b[1]=flow.dy; b[2]=flow.strength; b[3]=flow.presented(delay).age;
            c[0]=DamRelease; c[1]=flow.halfWidth; c[2]=flow.outlet ? -1.f : grid ? 1.f : 0.f; c[3]=*level;
            expand({flow.at,reach,flow.strength,flow.age,0,DamRelease});
            ++used;
        }
        // Keep the existing packet and single-impact layout. If a salvo
        // overflows, two pressure fronts can share one level and one row
        // triplet. Pair only our own events, never an aircraft or a field.
        for(unsigned i=0;i<count;++i) {
            Event e=events[i];
            if(e.kind==Debris) e.seconds=(std::max)(0.f,e.seconds-delay);
            if(e.kind==Pressure && count-i>MaxEvents-used) {
                // Pack before the slots fill so weaker fields and jets can
                // still render alongside a barrage. c.w identifies a pair.
                bool paired=false;
                for(unsigned k=first;k<used;++k) {
                    const unsigned j=HeaderRegisters+EventRegisters*k;
                    float *a=packet[j],*b=packet[j+1],*c=packet[j+2];
                    if(c[0]!=Pressure || c[3]>0 || std::abs(a[2]-e.at.z)>.01f) continue;
                    // Keep both centres, radii, normalized ages and strengths.
                    c[1]=c[1]>0 ? std::clamp(b[3]/c[1],0.f,1.f) : 0.f;
                    c[2]=b[2]; c[3]=e.strength;
                    b[0]=e.at.x; b[1]=e.at.y; b[2]=e.radius; b[3]=e.progress();
                    expand(e);
                    paired=true;
                    break;
                }
                if(paired) continue;
            }
            if(used==MaxEvents) continue;
            const unsigned j=HeaderRegisters+EventRegisters*used;
            float *a=packet[j],*b=packet[j+1],*c=packet[j+2];
            a[0]=e.at.x; a[1]=e.at.y; a[2]=e.at.z; a[3]=e.radius;
            b[0]=travels(e.kind) ? e.front() : 0.f;
            b[1]=travels(e.kind) ? e.width() : 0.f;
            b[2]=e.strength; b[3]=e.seconds;
            c[0]=float(e.kind); c[1]=e.duration; c[2]=c[3]=0;
            if(e.kind==Wreck || e.kind==SubmergedWreck) {
                b[0]=std::cos(e.hull.heading); b[1]=std::sin(e.hull.heading);
                c[1]=e.hull.immersion; c[2]=e.hull.halfBeam; c[3]=e.hull.after;
            }
            expand(e);
            ++used;
        }
        packet[0][0]=float(used);
        if(haveBed) {
            packet[0][1]=.5f*(std::max)(bedHi[0]-bedLo[0],bedHi[1]-bedLo[1])+.01f;
            packet[0][2]=.5f*(bedHi[0]+bedLo[0]);
            packet[0][3]=.5f*(bedHi[1]+bedLo[1]);
        }
        return used;
    }
};
} // namespace WaterInteractions
