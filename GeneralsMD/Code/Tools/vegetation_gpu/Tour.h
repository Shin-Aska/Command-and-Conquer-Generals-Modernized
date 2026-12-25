#pragma once
#include "Grass.h"
#include "Interactions.h"

namespace veg {
inline Camera viewpoint(const Scene& scene,int index) {
    if(index==0) return Interactions::grove(scene);
    if(index==1) return scene.start;
    if(index==2) {
        if(scene.name=="Green Pastures") return {1104,2663,125,12,43};
        if(scene.name=="Tournament Desert") return {1186,2511,46,0,37.5f};
        if(scene.name=="Winter Wolf") return {1670,815,97,14,34};
        return {230,170,120,16,39};
    }
    if(scene.name=="Green Pastures") return {-80,2260,220,14,44};
    if(scene.name=="Tournament Desert") return {1370.58f,2580.34f,156.46f,0,37.5f};
    if(scene.name=="Winter Wolf") return {-108,850,200,8,42};
    return {-320,-75,209,-8,42};
}

// The guided loop uses the same scripts, cameras, quality levels and fire
// brush as manual input. Jumping to a chapter starts from its clean state.
struct Tour {
    enum Shot { Grass, Close, Edge, Strike, Expiry, Winter, Live, Late, Quench, Wave, Brush, Mixed, Count };
    static constexpr int start[]={0,6,10,14,28,33,41,50,56,63,67,75,84};
    static_assert(std::size(start)==Count+1);
    static constexpr int length=start[Count]*Hertz;
    int frame=0,chapter=-1;
    const char* caption="";
    bool winter=false;

    int jump(int delta) const {return start[(chapter+delta+Count)%Count]*Hertz;}

    void show(int tick,Interactions& world,Camera& c,Options& o) {
        const Scene& scene=world.scene;
        const Camera grove=Interactions::grove(scene);
        int shot=0;
        tick%=length;
        while(tick>=start[shot+1]*Hertz) ++shot;
        const bool change=chapter!=shot || tick<frame;
        chapter=shot;frame=tick;
        int age=tick-start[shot]*Hertz;
        const float t=age/float(Hertz);
        const float u=art::smooth(t/(start[shot+1]-start[shot]));
        c=grove;
        o.mode=Mode::Instanced;o.foliage=Foliage::Ultra;
        o.snow=winter || shot==Winter || shot==Quench;
        o.falloutFires=true;
        Scenario demo=Scenario::Trees;
        switch(shot) {
            case Grass:
                c.span=258.523f;
                o.foliage=t<2?Foliage::Base:t<4?Foliage::High:Foliage::Ultra;
                caption=t<2?"F1   BASE  /  NORMAL ZOOM":t<4?"F2   HIGH  /  UNDERGROWTH":"F3   ULTRA  /  DENSE COVER";
                break;
            case Close:
                c=viewpoint(scene,2);
                c.yaw+=17*u;c.span*=1-.21f*u;
                caption="F8   CLOSE VIEW  /  GROUND COVER";
                break;
            case Edge:
                c=viewpoint(scene,3);
                c.yaw-=19*u;c.y+=26*u;
                caption=scene.name=="Tournament Desert"?"F8   GRASSY FLATS  /  DRY SCRUB":"F8   MAP EDGE  /  TREE LINE";
                break;
            case Strike:
                demo=Scenario::Nuclear;
                c.span=325+38*(1-art::smooth((t-3.5f)/3.5f));
                c.pitch=39+24*(1-art::smooth((t-3.5f)/3.5f));
                // Hold the same instant while comparing the two treatments.
                o.falloutFires=t<8 || t>=10;
                caption=t<2?"F4   MISSILE INBOUND":t<7?"F4   STRIKE  /  SHOCKWAVE AND FIELD":
                        t<8?"F6   GROUND FIRES":t<10?"F6   HAZE ONLY  /  SAME DAMAGE":
                        t<11?"F6   GROUND FIRES  /  SAME FRAME":"F4   VEHICLE CROSSING THE FIELD";
                if(t>=8) age-=std::min(age-8*Hertz,3*Hertz);
                break;
            case Expiry:
                demo=Scenario::Nuclear;
                c.span=325;c.pitch=39;
                age+=29*Hertz;
                caption=t<3?"SKIP TO FINAL 3 S  /  RADIATION":"FIELD EXPIRED  /  SCORCH AND DAMAGE";
                break;
            case Winter:
                demo=Scenario::Nuclear;
                c.span=307;c.yaw=18-12*u;c.pitch=45;
                caption=t<6?"O   SNOW  /  STRIKE AND MELT":"F5   EARLY CLEANUP  /  COLD GROUND";
                break;
            case Live:
                demo=Scenario::Tank;
                c.span=144;c.pitch=54+5*u;c.yaw=-28+18*u;c.y-=11;
                caption=t<6.3f?"Y   FIRE WALL  /  LIVE CROSSING":"Y   WALL EXPIRED  /  NO MORE DAMAGE";
                break;
            case Late:
                demo=Scenario::Timed;
                c.span=144;c.pitch=59;c.yaw=-10;c.y-=11;
                age+=5*Hertz;
                caption="N   LATE CROSSING  /  SCORCH IS SAFE";
                break;
            case Quench:
                demo=Scenario::Quench;
                c.span=144;c.pitch=57;c.yaw=-16;c.y-=11;
                caption=t<4?"U   WINTER CROSSING":"U   EXTINGUISHED  /  DAMAGE STOPS";
                break;
            case Wave:
                demo=Scenario::Shockwave;
                c.pitch=44;c.yaw=-10+19*u;
                age=std::max(0,age-Hertz/2);
                caption="K   PRESSURE WAVE  /  NO FIRE";
                break;
            case Brush:
                c.span=148;c.pitch=48;
                caption=t<3?"I   HOLD AND DRAG  /  FIRE BRUSH":"I   RELEASE  /  PATCHES COOL IN 4 S";
                break;
            case Mixed:
                demo=Scenario::Mixed;
                c.span=203;c.pitch=49;c.yaw=16*u;
                caption="D   SANDBOX  /  SPREAD / TRACKS / DEPOT";
                break;
        }
        scene.constrain(c);
        if(change) {
            world.reset(demo,scene.surface(grove.x,grove.y));
            world.surface.setSnow(o.snow,0);
        }
        if(shot==Brush) {
            // Replay each pointer sample when a slow frame spans multiple ticks.
            while(world.tick<age) {
                const float s=world.tick/float(3*Hertz);
                if(s<1) {
                    const float x=grove.x+123*(art::smooth(s)-.5f);
                    world.paint(scene.surface(x,grove.y+18*sinf(s*art::Tau)));
                } else world.stopPainting();
                world.advance();
            }
        } else {
            if(shot==Winter && age>=6*Hertz && world.tick<6*Hertz) {
                world.advance(6*Hertz-world.tick);
                world.cleanFallout();
            }
            world.advance(age-world.tick);
        }
    }
};
} // namespace veg
