#pragma once
#include "Platform/WaterInteractions.h"

namespace WaterInteractions {
// A finite model effect waits for its initial delay before its lifetime ticks.
// Both values have already been converted from retail frames by ParticleSystem.
struct WreckEmitterTime {
    unsigned delay,life;
    void elapse(unsigned ticks) {
        const unsigned waited=(std::min)(delay,ticks);
        delay-=waited;
        life-=(std::min)(life,ticks-waited);
    }
};

// A sinking is a single visual event, even when the game replaces the dying
// ship with a separately timed hulk. Object IDs survive a save, pointers don't.
struct VesselLoss {
    unsigned ship=0, hull=0;
    Point at;
    float heading=0, halfLength=0, halfBeam=0, freeboard=0, draft=0;
    int start=0, gone=-1, hullStart=-1;
    unsigned restoredDrawable=0; // client handle for the first model setup after a load only
    bool submerged=false;

    bool valid(int tick) const {
        return ship>0 && ship<=0x7fffffffu && hull<=0x7fffffffu &&
               start>=0 && start<=tick && (gone==-1 || (gone>=start && gone<=tick)) &&
               (hullStart==-1 || (hull && hullStart>=start && hullStart<=tick)) &&
               std::abs(at.x)<=1.e6f && std::abs(at.y)<=1.e6f && std::abs(at.z)<=1.e6f &&
               std::isfinite(heading) && halfLength>=8 && halfLength<=160 &&
               halfBeam>=3 && halfBeam<=halfLength && freeboard>=2 && freeboard<=80 &&
               draft>=0 && draft<=freeboard;
    }
    void size(float length,float beam,float height) {
        halfLength=std::clamp(length,8.f,160.f);
        halfBeam=std::clamp(beam,3.f,halfLength*.75f);
        // Hull objects often have placeholder geometry. Keep the parent
        // footprint and approximate the deck, excluding tall superstructures.
        freeboard=std::clamp(.42f*height,.48f*halfBeam,1.3f*halfBeam);
        freeboard=std::clamp(freeboard,2.f,80.f);
    }
    float age(int tick,float rate) const { return (tick-start)/rate; }
    float tail(int tick,float rate) const { return gone<0 ? -1.f : (tick-gone)/rate; }
    float lifetime() const { return submerged ? 5.f : 11.f+halfLength*.055f; }
    float wave(bool final) const {
        return std::clamp((halfLength+halfBeam)*(final ? .43f : .63f),8.f,115.f);
    }
    float descent(float z,bool sinking) {
        // A replacement may be anchored at the bed before it starts to
        // sink. Measure from that resting draft to avoid an instant roll.
        if(!sinking) {
            if(gone<0) draft=std::clamp(at.z-z,0.f,freeboard);
            return 0;
        }
        return (std::max)(0.f,(at.z-z-draft)/freeboard);
    }
    float pendingFall(int tick,float rate,unsigned deadline) const {
        if(hull || submerged || gone>=0 || deadline<=unsigned(tick)) return 0;
        // A floating death module can time out before it meets the bed.
        // Ease the displayed hull under in the final part of its own timer.
        const float span=(std::min)(3.f*rate,.25f*(deadline-start));
        const float t=(std::max)(0.f,1.f-(deadline-tick)/span);
        return t*t*(3.f-2.f*t);
    }

    // Follow the physical sink where there is one. An immediate DestroyDie
    // gets a short collapse. A ship with an authored death animation keeps
    // control until it disappears. Never wait for a sunken hulk's cleanup.
    bool advance(int tick,float rate,bool present,float immersion) {
        if(gone>=0) return false;
        const float seconds=age(tick,rate);
        if(present ? immersion<1.f : seconds<.85f) return false;
        gone=tick;
        return true;
    }
    bool alive(int tick,float rate) const {
        // Bound a mod's permanent, stationary wreck without inventing a sink.
        return gone>=0 ? tail(tick,rate)<lifetime() : age(tick,rate)<60.f;
    }
    void draw(Frame &frame,int tick,float rate,float immersion,float fall=0) const {
        const float seconds=age(tick,rate),after=tail(tick,rate);
        const float fade=after<0 ? std::clamp((60.f-seconds)*.2f,0.f,1.f)
                                 : std::clamp(1.f-after/lifetime(),0.f,1.f);
        const float sink=std::clamp((std::max)(immersion,fall),0.f,1.f);
        frame.add({at,halfLength*2.15f,fade,seconds,0,submerged ? SubmergedWreck : Wreck,
                   {heading,halfBeam,gone<0 ? sink : 1.f,after}});
        if((!hull && fall<=0) || submerged || sink<=0 || immersion>=1.8f ||
           frame.listCount==frame.lists.size()) return;
        // Smoothly release the transform below the waterline. The renderer
        // also rejects a wreck with an authored roll or pitch.
        const float tilt=sink*sink*(3.f-2.f*sink)*std::clamp((1.8f-immersion)*1.25f,0.f,1.f);
        frame.lists[frame.listCount++]={hull ? hull : ship,(ship&1 ? .48f : -.48f)*tilt,
            (std::min)(.15f,.46f*freeboard/halfLength)*tilt,fall*2.35f*freeboard};
    }
};

struct VesselLosses {
    std::array<VesselLoss,12> items{};
    unsigned count=0;

    bool add(const VesselLoss &v) {
        if(!v.valid(v.start)) return false;
        for(unsigned i=0;i<count;++i) if(items[i].ship==v.ship) return false;
        if(count==items.size()) {
            // Prefer a new loss over residual oil. Never replace a visible
            // sinking with fragments from another destruction.
            unsigned oldest=count;
            for(unsigned i=0;i<count;++i)
                if(items[i].gone>=0 && (oldest==count || items[i].gone<items[oldest].gone)) oldest=i;
            if(oldest==count) return false;
            items[oldest]=v;
        } else items[count++]=v;
        return true;
    }
    bool link(unsigned parent,unsigned wreck,int tick) {
        if(!parent || !wreck || parent==wreck) return false;
        for(unsigned i=0;i<count;++i) {
            auto &v=items[i];
            if(v.gone<0 && tick>=v.start && (v.hull ? v.hull : v.ship)==parent) {
                v.hull=wreck;
                v.hullStart=tick;
                v.restoredDrawable=0;
                v.draft=0;
                return true;
            }
        }
        return false;
    }
    unsigned takeEmitterAge(unsigned drawable,int tick) {
        if(!drawable) return 0;
        for(unsigned i=0;i<count;++i) {
            auto &v=items[i];
            if(v.restoredDrawable!=drawable) continue;
            v.restoredDrawable=0;
            return v.hullStart>=0 && tick>v.hullStart ? unsigned(tick-v.hullStart) : 0;
        }
        return 0;
    }
};
}
