#pragma once
#include "Platform/WaterAircraftRipple.h"
#include <algorithm>
#include <array>
#include <cmath>

// Client-side surface events. Only short impacts are saved. The live fields
// are sampled from their damage modules again after a reload or fog change.
namespace WaterInteractions {
enum Kind : unsigned char {
    // 0..2 are the existing rotor, jet and aircraft impact packet kinds.
    Pressure=3, Heat, Poison, Beta, Gamma, Radiation, Disabled
};

struct Point { float x=0, y=0, z=0; };
struct Pulse {
    Point at;
    float radius=0;
    int start=0;
    Kind kind=Pressure;
    bool fallback=false;
    bool emitted=false;

    bool valid() const {
        return (kind==Pressure || kind==Heat || kind==Disabled) && start>=0 &&
               std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z) &&
               radius>0 && radius<=300;
    }
    float lifetime() const {
        if(kind==Disabled) return .30f;
        if(kind==Heat) return .85f;
        // A heavy shell's outgoing wave must outlast the spray, including
        // when several rounds arrive within a single game second.
        return std::clamp(1.7f+.017f*radius+std::clamp((radius-12.f)*.033f,0.f,1.55f),1.8f,6.f);
    }
    float reach() const {
        return kind==Pressure ? (std::min)(375.f,19.f+1.85f*radius+std::clamp((radius-12.f)*.95f,0.f,68.f)) :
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
        if(p.kind==Pressure) for(unsigned i=0;i<count;++i) {
            const auto &q=pulses[i];
            if(i==index || q.kind!=Pressure || std::abs(q.at.z-p.at.z)>2.f) continue;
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
            const float separation=old.kind==Heat && p.kind==Heat ? 9.f : 4.f;
            if(tick-old.start>.28f*fps || distance2(p.at,old.at)>separation*separation ||
               std::abs(p.at.z-old.at.z)>2.f) continue;
            if(!old.fallback && p.fallback) return false;
            if(old.fallback==p.fallback && old.kind==p.kind && old.radius>=p.radius) return false;
            p.start=old.start;
            p.emitted=old.emitted;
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

struct Event {
    Point at;
    float radius, strength, seconds, duration;
    Kind kind;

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

// Shared fixed-size packet, updated once at the read barrier. Keep the
// aircraft entries already written by this draw, including on river passes.
struct Frame {
    std::array<Event,2*WaterAircraftRipple::MaxEvents> events{};
    unsigned count=0;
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
            if(e.kind!=Pressure || e.radius<42.f || !(e.duration>0)) continue;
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
    unsigned append(float (&packet)[WaterAircraftRipple::Registers][4],unsigned used) const {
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
        auto expand=[&](const Event &e) {
            const float p[]={e.at.x,e.at.y};
            const float bed=e.bedRadius();
            for(unsigned k=0;k<2;++k) {
                const float lo=p[k]-e.radius,hi=p[k]+e.radius;
                packet[1][k]=used ? (std::min)(packet[1][k],lo) : lo;
                packet[1][k+2]=used ? (std::max)(packet[1][k+2],hi) : hi;
                bedLo[k]=used==first ? p[k]-bed : (std::min)(bedLo[k],p[k]-bed);
                bedHi[k]=used==first ? p[k]+bed : (std::max)(bedHi[k],p[k]+bed);
            }
        };
        // Keep the existing packet and single-impact layout. If a salvo
        // overflows, two pressure fronts can share one level and one row
        // triplet. Pair only our own events, never an aircraft or a field.
        for(unsigned i=0;i<count;++i) {
            const Event &e=events[i];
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
            b[0]=e.kind==Pressure ? e.front() : 0.f;
            b[1]=e.kind==Pressure ? e.width() : 0.f;
            b[2]=e.strength; b[3]=e.seconds;
            c[0]=float(e.kind); c[1]=e.duration; c[2]=c[3]=0;
            expand(e);
            ++used;
        }
        packet[0][0]=float(used);
        if(used>first) {
            packet[0][1]=.5f*(std::max)(bedHi[0]-bedLo[0],bedHi[1]-bedLo[1])+.01f;
            packet[0][2]=.5f*(bedHi[0]+bedLo[0]);
            packet[0][3]=.5f*(bedHi[1]+bedLo[1]);
        }
        return used;
    }
};
} // namespace WaterInteractions
