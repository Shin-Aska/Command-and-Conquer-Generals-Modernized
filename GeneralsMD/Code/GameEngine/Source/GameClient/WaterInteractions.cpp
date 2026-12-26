#include "PreRTS.h"
#include "GameClient/WaterInteractions.h"
#include "Common/GlobalData.h"
#include "Common/Snapshot.h"
#include "Common/Xfer.h"
#include "GameClient/ObserverCamera.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/TerrainLogic.h"
#include "Platform/FireSmokePolicy.h"
#include "Platform/ModernWaterBuild.h"

#include <cstdio>
#include <cstdlib>

namespace WaterInteractions {
namespace {
// This block is optional and client-only. Do not serialize a GPU packet or a
// list of hazard owners. Their lifetimes already belong to the simulation.
struct State final : Snapshot {
    History history;
    Frame next, current;
    struct Vent { Point at; int tick; };
    std::array<Vent,48> vents{};
    unsigned ventCount=0;
    int sprayTick=-1;
    unsigned sprayCount=0;
    // Timed fields can have many independent owners. Avoid repeating a
    // ring search every tick for stationary ones on dry land.
    struct Contact { Point origin,wet; float radius; int tick; bool found; };
    std::array<Contact,128> fields{};

    void crc(Xfer *) override {}
    void loadPostProcess() override {}
    void xfer(Xfer *x) override {
        const bool loading=x->getXferMode()==XFER_LOAD;
        if(loading) reset();
        XferVersion version=1;
        x->xferVersion(&version,1);
        x->xferInt(&history.observer);
        x->xferInt(&history.tick);
        x->xferUnsignedInt(&history.count);
        if(history.count>History::Capacity || history.tick<0) throw XFER_INVALID_PARAMETERS;
        for(unsigned i=0;i<history.count;++i) {
            Pulse &p=history.pulses[i];
            UnsignedByte kind=p.kind;
            x->xferUnsignedByte(&kind);
            p.kind=Kind(kind);
            x->xferReal(&p.at.x);
            x->xferReal(&p.at.y);
            x->xferReal(&p.at.z);
            x->xferReal(&p.radius);
            x->xferInt(&p.start);
            UnsignedByte flags=(p.fallback?1:0)|(p.emitted?2:0);
            x->xferUnsignedByte(&flags);
            p.fallback=(flags&1)!=0;
            p.emitted=(flags&2)!=0;
            if(!p.valid() || p.start>history.tick || flags>3 ||
               std::abs(p.at.x)>1.e6f || std::abs(p.at.y)>1.e6f || std::abs(p.at.z)>1.e6f)
                throw XFER_INVALID_PARAMETERS;
        }
    }
};

State &state() {
    static State s;
    return s;
}

bool trace() {
    static const bool active=std::getenv("ZH_WATER_INTERACTIONS_TRACE")!=nullptr;
    return active;
}
bool visible(Point p) {
    const Coord3D at={p.x,p.y,p.z};
    return ThePartitionManager && ThePartitionManager->getShroudStatusForPlayer(
        TheObserverCamera.getShroudPlayerIndex(),&at)==CELLSHROUD_CLEAR;
}

// Look for a surface within the actual footprint. Keep the centre for the
// shader so a beach explosion radiates outwards from the bomb, while spray
// and steam originate on a wet part of that footprint.
bool bankContact(Point center,float radius,Point &wet) {
    static constexpr float d=.70710678f;
    static constexpr float directions[][2]={{1,0},{-1,0},{0,1},{0,-1},{d,d},{d,-d},{-d,d},{-d,-d}};
    const int steps=std::clamp(int(std::ceil(radius/12.f)),1,6);
    for(int i=1;i<=steps;++i) {
        const float reach=radius*i/steps;
        for(const auto &dir:directions) {
            wet.x=center.x+reach*dir[0];
            wet.y=center.y+reach*dir[1];
            if(TheTerrainLogic->isUnderwater(wet.x,wet.y,&wet.z)) return true;
        }
    }
    return false;
}

bool contact(Point center,float radius,Point &wet) {
    wet=center;
    return TheTerrainLogic->isUnderwater(wet.x,wet.y,&wet.z) || bankContact(center,radius,wet);
}

bool fieldContact(unsigned owner,Point center,float radius,Point &wet) {
    auto &s=state();
    auto &entry=s.fields[owner%s.fields.size()];
    const int now=s.history.tick;
    if(entry.radius==radius && entry.origin.x==center.x && entry.origin.y==center.y &&
       now-entry.tick<.25f*LOGICFRAMES_PER_GAME_SECOND_REAL) {
        if(!entry.found) return false;
        wet=entry.wet;
        // A floodgate or moving water grid may have changed the level.
        if(TheTerrainLogic->isUnderwater(wet.x,wet.y,&wet.z)) return true;
    }
    wet=center;
    const bool found=bankContact(center,radius,wet);
    entry={center,wet,radius,now,found};
    return found;
}

void emit(Point wet,float scale,float velocity,bool steam) {
    auto &s=state();
    if(s.sprayCount>=12 || !TheParticleSystemManager || !visible(wet)) return;
    if(steam) {
        for(unsigned i=0;i<s.ventCount;++i)
            if(distance2(s.vents[i].at,wet)<16*16 && std::abs(s.vents[i].at.z-wet.z)<3) return;
        if(s.ventCount==s.vents.size()) return;
        s.vents[s.ventCount++]={wet,s.history.tick};
    }
    const char *name=steam ? FireSmokePolicy::SteamTemplate : "WaterSplashThrow";
    auto *tmpl=TheParticleSystemManager->findTemplate(name);
    if(!tmpl) return;
    auto *sys=TheParticleSystemManager->createParticleSystem(tmpl,FALSE);
    if(!sys) return;
    ++s.sprayCount;
    const Coord3D at={wet.x,wet.y,wet.z+.2f},v={velocity,velocity,velocity};
    sys->setPosition(&at);
    sys->setSizeMultiplier(scale);
    sys->setVelocityMultiplier(&v);
    sys->setSaveable(FALSE);
    if(!steam) {
        // WaterSplashThrow grows for its entire life. Use a short falling
        // column here, leaving the long-lived white water to the surface.
        // Edit only this instance and keep the template's game-time units.
        auto &life=sys->m_lifetime.raw();
        const float span=life.getMaximumValue();
        const float limit=18.f+6.f*scale;
        if(span>limit) {
            const float factor=limit/span;
            life.setRange(life.getMinimumValue()*factor,limit,life.getDistributionType());
            for(auto &key:sys->m_alphaKey)
                key.frame.setRaw(unsigned(key.frame.raw()*factor+.5f));
        }
    }
    const auto &sun=TheGlobalData->m_terrainLighting[TheGlobalData->m_timeOfDay][0];
    const float brightness=std::clamp(.3f*(sun.ambient.red+sun.diffuse.red)+
        .59f*(sun.ambient.green+sun.diffuse.green)+.11f*(sun.ambient.blue+sun.diffuse.blue),.12f,1.f);
    for(int i=0;i<MAX_KEYFRAMES;++i) {
        auto &c=sys->m_colorKey[i].color;
        c.red*=brightness; c.green*=brightness; c.blue*=brightness;
    }
}

void throwSpray(const Pulse &p) {
    Point wet;
    if(!contact(p.at,p.radius,wet) || std::abs(wet.z-p.at.z)>2) return;
    if(p.kind==Heat) {
        emit(wet,std::clamp(p.radius*.13f,1.1f,2.4f),1.25f,true);
        return;
    }
    if(!TheGlobalData->m_waterSplashes) return;
    const float scale=std::clamp(.24f+p.radius*.013f,.3f,2.1f);
    emit(wet,scale,.65f+scale*.65f,false);
    if(p.radius<90) return;
    // A broad blast throws a broken crown, not one map-sized particle.
    const float reach=(std::min)(p.radius*.32f,51.f);
    for(int i=0;i<7;++i) {
        const float a=2.4f*i+.31f*p.start;
        const float r=reach*(.62f+.38f*(i%3)*.5f);
        Point at{p.at.x+r*std::cos(a),p.at.y+r*std::sin(a),0};
        if(TheTerrainLogic->isUnderwater(at.x,at.y,&at.z) && std::abs(at.z-p.at.z)<2)
            emit(at,scale*(.48f+i*.042f),scale*(.75f+i*.055f),false);
    }
}
} // namespace

bool enabled() {
    return ZH_VULKAN_WATER && TheGlobalData && !TheGlobalData->m_classicGraphics &&
           TheGlobalData->m_waterStyle!=0 && !TheGlobalData->m_headless;
}
void reset() {
    auto &s=state();
    s.history={};
    s.next=s.current={};
    s.ventCount=s.sprayCount=0;
    s.sprayTick=-1;
    s.fields={};
}
Snapshot *snapshot() { return &state(); }
bool empty() { return !state().history.count; }
const Frame &published() {return state().current;}

void hit(const Coord3D &at,const VegetationEffects::Hit &hit,bool fallback) {
    if(hit.timedFlame || !enabled() || !TheTerrainLogic || !TheGameLogic || !(hit.radius>0)) return;
    const bool heat=VegetationEffects::flame(hit.effect);
    const Kind kind=hit.effect==VegetationEffects::Effect::Off ? Disabled : heat ? Heat : Pressure;
    float radius=heat ? hit.radius : (std::max)(hit.wave,hit.scar>0 ? hit.scar*1.35f : hit.radius);
    radius=(std::min)(radius,300.f);
    const int tick=int(TheGameLogic->getFrame());
    Pulse p{{at.x,at.y,at.z},radius,tick,kind,fallback};
    if(!p.valid() || !visible(p.at)) return;
    Point wet;
    if(!contact(p.at,radius,wet) || !visible(wet)) return;
    if(at.z>wet.z && TheTerrainLogic->findBridgeAt(&at)) return;
    if(fallback && at.z>wet.z+10) return;
    p.at.z=wet.z;
    auto &h=state().history;
    const int viewer=TheObserverCamera.getShroudPlayerIndex();
    if(h.observer!=viewer || tick<h.tick) reset();
    if(h.tick!=tick) h.advance(tick,viewer,LOGICFRAMES_PER_GAME_SECOND_REAL);
    if(h.add(p,LOGICFRAMES_PER_GAME_SECOND_REAL) && trace())
        std::fprintf(stderr,"water-hit: tick=%d kind=%u x=%.1f y=%.1f z=%.1f radius=%.1f fx=%d\n",
            tick,unsigned(kind),at.x,at.y,p.at.z,radius,int(fallback));
}

void beginFields(int now) {
    auto &s=state();
    if(!enabled() || !TheTerrainLogic || !ThePartitionManager) {
        if(s.history.tick>=0) reset();
        return;
    }
    const float fps=LOGICFRAMES_PER_GAME_SECOND_REAL;
    const int viewer=TheObserverCamera.getShroudPlayerIndex();
    if(s.history.observer!=viewer || now<s.history.tick) reset();
    s.history.advance(now,viewer,fps);
    s.next.count=s.next.steamCount=0;
    if(s.sprayTick!=now) {s.sprayCount=0;s.sprayTick=now;}
    unsigned n=0;
    for(unsigned i=0;i<s.ventCount;++i)
        if(now-s.vents[i].tick<.36f*fps) s.vents[n++]=s.vents[i];
    s.ventCount=n;
    for(unsigned i=0;i<s.history.count;++i) {
        auto &p=s.history.pulses[i];
        if(p.kind==Disabled || !visible(p.at)) continue;
        const float age=(now-p.start)/fps;
        if(!p.emitted) {
            if(age<.32f) throwSpray(p);
            p.emitted=true;
        }
        const float amount=s.history.visualStrength(i,fps);
        s.next.add({p.at,p.reach(),amount,age,p.lifetime(),p.kind});
        if(p.kind==Heat) {
            Point wet;
            if(contact(p.at,p.radius,wet) && visible(wet))
                s.next.vent(wet,std::clamp(p.radius*.65f,8.f,16.f),1.f-age/p.lifetime());
        }
    }
}

void field(const Coord3D &at,const VegetationEffects::Hit &hit,int born,int expires,
           unsigned owner,bool underwater,float level) {
    using VegetationEffects::Effect;
    auto &s=state();
    const int now=s.history.tick;
    if(!enabled() || now<born || now>=expires || !(hit.radius>=4 && hit.radius<=300)) return;
    Kind kind;
    switch(hit.effect) {
        case Effect::Poison: kind=Poison; break;
        case Effect::Beta: kind=Beta; break;
        case Effect::Gamma: kind=Gamma; break;
        case Effect::Radiation: kind=Radiation; break;
        case Effect::Flame:
        case Effect::BlueFlame: kind=Heat; break;
        default: return;
    }
    Point wet{at.x,at.y,level};
    if(!underwater && !fieldContact(owner,{at.x,at.y,at.z},hit.radius,wet)) return;
    if(!visible(wet)) return;
    const float rate=LOGICFRAMES_PER_GAME_SECOND_REAL;
    const float age=(now-born)/rate;
    const float left=(expires-now)/rate;
    const float strength=kind==Heat ? 1.f : (std::min)({1.f,age*1.6f,left*1.5f});
    s.next.add({{at.x,at.y,wet.z},hit.radius,strength,age,0,kind});
    if(kind==Heat || (kind==Radiation && age<1.6f)) {
        const float amount=kind==Heat ? (std::min)({1.f,age*5.f,left*3.f}) : (1.f-age/1.6f);
        s.next.vent(wet,kind==Heat ? 10.f : 25.f,amount);
        // Phase secondary wisps with the owner's age, even on the first
        // frame after a load. An empty emitter cache must not cause a burst.
        const int interval=(std::max)(1,int(std::ceil(.38f*rate)));
        if((now-born)%interval==0)
            emit(wet,kind==Heat ? 1.45f : 2.4f,1.15f,true);
    }
    if(trace() && now%30==0)
        std::fprintf(stderr,"water-field: tick=%d kind=%u x=%.1f y=%.1f radius=%.1f born=%d expires=%d\n",
            now,unsigned(kind),at.x,at.y,hit.radius,born,expires);
}

void publish() {
    auto &s=state();
    s.next.prepareCrests();
    s.current=s.next;
    if(trace() && s.history.tick>=0 && s.history.tick%15==0)
        std::fprintf(stderr,"water-frame: tick=%d count=%u pulses=%u steam=%u spray=%u\n",
            s.history.tick,s.current.count,s.history.count,s.ventCount,s.sprayCount);
}
} // namespace WaterInteractions
