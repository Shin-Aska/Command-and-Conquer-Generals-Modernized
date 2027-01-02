#pragma once
#include "Platform/WaterInteractions.h"
#include "Platform/WaterFord.h"
#include <initializer_list>
#include <string_view>

namespace WaterInteractions {

// Recognize the impact layers in an authored splash, not every effect with
// water in its name. The caller also requires a water-only death branch.
inline bool materialLayer(std::string_view name,std::string_view impact,std::string_view explosion,
                          std::initializer_list<std::string_view> layers) {
    auto endsWith=[&](std::string_view suffix) {
        return name.size()>=suffix.size() && name.substr(name.size()-suffix.size())==suffix;
    };
    for(auto layer:layers) {
        if(!endsWith(layer)) continue;
        name.remove_suffix(layer.size());
        return endsWith(impact) || endsWith(explosion);
    }
    return false;
}

inline bool impactLayer(std::string_view name) {
    return materialLayer(name,"ImpactWater","ExplosionWater",
        {"Wave","Blast","Splash","SplashFoam","SplashParticles"});
}

// A ground checker can select dirt even over a wet crossing. Never discard
// the accompanying light, smoke or sound, or unrelated land particles.
inline bool dirtImpactLayer(std::string_view name) {
    return materialLayer(name,"ImpactDirt","ExplosionDirt",
        {"Blast","BlastUpward","Spray","Debris","Cloud","CloudUpward"});
}

inline bool wakeLayer(std::string_view name) {
    return name=="InfantryOverWaterWave" || name=="InfantryOverWaterSplash" ||
           name=="VehicleOverWaterWave" || name=="VehicleOverWaterSplash";
}

// Water checkers can touch the collision plane up to two terrain cells
// before or after the walkable deck. Keep the same lane across the ford.
inline bool fordLane(const WaterFord::Deck &d,Point at,Point &middle) {
    const float along=(at.x-d.x)*d.ux+(at.y-d.y)*d.uy;
    const float across=(at.x-d.x)*d.uy-(at.y-d.y)*d.ux;
    if(along< -20.f || along>d.length+20.f || across<0 || across>d.width) return false;
    middle={d.x+.5f*d.length*d.ux+across*d.uy,d.y+.5f*d.length*d.uy-across*d.ux,
            .5f*(d.z+d.endZ)};
    return std::abs(at.z-middle.z)<=4.f;
}

// Match the river wake renderer's band around a live crossing. The caller
// also verifies water at this exact point and a working pathfinding layer.
inline bool atFord(std::string_view name,float deck,float water) {
    return WaterFord::InvisibleBridge(name) && std::abs(deck-water)<=4.f;
}

// A wave guide can kill a building before the moving surface reaches it.
// The centre and the four faces meet the crest independently. Remember each
// crossing so pausing, receding water and a second crest cannot replay it.
struct FloodCollapse {
    Point base;
    float major,minor,heading;
    int start;
    unsigned source=0;
    unsigned reached=0;
    int firstContact=-1,contact=-1;
    Point foamAt{};
    CollapseArt art{};

    // Several faces can meet the crest seconds apart. End the release
    // window before even the first heavy fragment could sink and respawn.
    unsigned debrisSource(int now,float fps) const {
        return firstContact>=0 && now-firstContact<2.5f*fps ? source : 0;
    }

    float foam(int now,float fps) const {
        return contact<0 ? 0.f : std::clamp(1.f-(now-contact)/(1.6f*fps),0.f,1.f);
    }

    template<class Water,class Spray>
    bool step(int now,float fps,Water water,Spray spray) {
        // A script can raise a whole river before the local crest arrives.
        // Keep the remaining dry faces eligible after the first foam fades.
        constexpr unsigned sitesCount=5;
        if(now<start || !(fps>0)) return false;
        if(reached==(1u<<sitesCount)-1 || now-start>=5.f*fps) return foam(now,fps)>0;
        const float x=std::cos(heading),y=std::sin(heading);
        const float a=.8f*major,b=.8f*minor;
        const Point sites[sitesCount]={base,{base.x+x*a,base.y+y*a},{base.x-x*a,base.y-y*a},
                                            {base.x-y*b,base.y+x*b},{base.x+y*b,base.y-x*b}};
        for(unsigned i=0;i<sitesCount;++i) {
            if(reached&(1u<<i)) continue;
            Point at=sites[i];
            if(!water(at.x,at.y,at.z) || !(at.z>base.z+.5f)) continue;
            reached|=1u<<i;
            if(contact<0) firstContact=now;
            if(contact<0 || i==0) foamAt=at;
            contact=now;
            spray(at,i==0);
        }
        return true;
    }
};

// Test the flown segment, before any death effect moves its origin to the bed.
// A fast shot can enter and leave a narrow river in one step. Check the actual
// intersection again so a wet endpoint cannot turn a bank hit into a splash.
template<class Water>
bool waterCrossing(Point from,Point to,Water water,Point &at) {
    if(!(from.z>to.z)) return false;
    const float dx=to.x-from.x,dy=to.y-from.y;
    const float length=(std::max)(std::abs(dx),std::abs(dy));
    if(!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(from.z-to.z)) return false;
    const int steps=1+int((std::min)(length/12.f,7.f));
    for(int i=0;i<=steps;++i) {
        const float t=float(i)/steps;
        float z;
        if(!water(from.x+t*dx,from.y+t*dy,z) || from.z<=z || to.z>z) continue;
        const float f=(from.z-z)/(from.z-to.z);
        Point p{from.x+dx*f,from.y+dy*f,z};
        if(water(p.x,p.y,p.z) && std::abs(p.z-z)<.1f) {
            at=p;
            return true;
        }
    }
    return false;
}

struct Impact {
    float height,spread,carry,duration,waveRadius;

    // The particle integrator applies gravity before moving. Compensate
    // for that half-step so the crest and return agree across tick rates.
    float gravity() const { return -8.f*height/(duration*duration); }
    float launch(float fps) const { return 4.f*height/duration-.5f*gravity()/fps; }
};

// Speeds are world units per game second. Use the normal component of
// kinetic energy for the column. Grazing fire carries more water forward.
// For scripted arcs blend a little of the measured fall into the estimate
// instead of adding a second full gravity term to the terminal speed.
inline Impact impactProfile(float down,float horizontal,float drop,float mass,float radius,float speed,
                            float depthWeight=0) {
    const float v=std::clamp(down,0.f,1200.f)/240.f;
    const float lateral=std::clamp(horizontal,0.f,1500.f)/450.f;
    const float fall=std::clamp(drop/150.f,0.f,4.f);
    // Many ballistic templates use near-zero mass solely to satisfy physics.
    // Compress this range so a placeholder mass cannot erase the splash.
    const float weight=.82f+.32f*std::sqrt(std::clamp(mass,0.f,16.f));
    const float energy=weight*(.85f*v*v+.15f*fall+.055f*lateral*lateral);
    const float force=energy/(1.f+energy);
    const float size=std::clamp(radius/70.f,0.f,1.f);
    const float power=.6f*force+.4f*size;
    const float skim=lateral/(.5f+v+lateral);
    // Let spray from a large warhead clear the blast in deep water.
    // Scale flight time with sqrt(height) to preserve the fall acceleration.
    const float lift=depthWeight*std::clamp((radius-50.f)/12.f,0.f,1.f);
    const float base=29.f+122.f*power;
    const float height=(std::min)(151.f,base*(1.f+.4f*lift));
    const float duration=(.78f+.64f*power)*std::sqrt(height/base);
    // At 2x keep the normal real-time arc, capped at 1.2 seconds for heavy rounds.
    const float flight=speed>=2.f ? (std::min)(2.f*duration,2.4f)
                                  : duration*(std::max)(1.f,.68f+.32f*speed);
    const float spread=23.f+52.f*power+12.f*skim;
    // In open water let a heavy round drive a full train of crests.
    // Bound the wave by the spray spread even for very large warheads.
    const float offshore=std::clamp(radius,.38f*spread,spread);
    const float waveRadius=.6f*spread+depthWeight*(offshore-.6f*spread);
    return {height,spread,34.f*skim,flight,waveRadius};
}

// A delayed detonation can be a different event even for the same object
// (e.g. a projectile which keeps travelling under water).
inline bool sameImpact(Point entry,Point blast,float spread,float age) {
    const float dx=entry.x-blast.x,dy=entry.y-blast.y;
    return age>=0 && age<=.45f && blast.z<=entry.z+1.f &&
           dx*dx+dy*dy<=spread*spread;
}

// Bridge collisions lift the detonation to deck + 2. Only normalize that lift
// for a verified ford, with the same spatial and time limits as open water.
inline bool sameFordImpact(Point entry,Point blast,float spread,float age,float level,float deck) {
    if(std::abs(level-entry.z)>1.f || blast.z>deck+2.01f) return false;
    blast.z=level;
    return sameImpact(entry,blast,spread,age);
}

// Hazard fields get a new owner. Match only a newly created field at the
// original detonation, allowing for its small lift above the terrain.
inline bool atField(Point blast,Point field) {
    const float dx=blast.x-field.x,dy=blast.y-field.y;
    return dx*dx+dy*dy<=1.f && std::abs(blast.z-field.z)<=2.f;
}

inline bool sameField(unsigned projectile,unsigned producer,Point blast,Point field,float age) {
    return projectile==producer && age>=0 && age<=.25f && atField(blast,field);
}

// Water depth is measured in world units. Age is always in game seconds,
// including at high playback speeds. A thin film leaves the shore art intact.
inline float depthFraction(float depth) {
    return std::isfinite(depth) ? std::clamp(depth/16.f,0.f,1.f) : 0.f;
}

// The wave starts where the projectile entered. A nearby detonation below
// it reinforces that wave less as the charge sinks relative to its radius.
inline float surfacePressure(float radius,float depth) {
    if(!(radius>0)) return 0;
    return radius/(1.f+2.5f*(std::max)(depth,0.f)/radius);
}

// FX and damage use the same detonation position. Even in a tight salvo,
// don't move a neighbouring round or a later blast to this entry.
inline bool anchorPressure(Pulse &p,Point entry,Point blast,int blastTick,float waveRadius) {
    if(p.start!=blastTick || p.at.x!=blast.x || p.at.y!=blast.y || p.at.z!=blast.z) return false;
    p.at=entry;
    // A weaker blast on the bed cannot shrink a wave already in motion.
    p.radius=(std::max)(p.radius,waveRadius);
    return true;
}

inline float transition(float age,float start,float finish) {
    const float t=std::clamp((age-start)/(finish-start),0.f,1.f);
    return t*t*(3.f-2.f*t);
}

// Match the water shader's shallowSilt fade using the spray's depth weight.
inline float shallowSilt(float depthWeight) {
    if(!(depthWeight>0)) return 0;
    return 1.f-transition(depthWeight,depthFraction(4.f),depthFraction(12.f));
}

struct Quench {
    float flame,steam;
};

inline Quench quench(float depth,float age) {
    const float deep=depthFraction(depth);
    if(deep<=0 || !(age>0)) return {1.f,0.f};
    const float end=2.45f-1.67f*deep;
    const float wet=transition(depth,0.f,2.f);
    const float cooled=transition(age,.36f*end,end);
    const float vapor=transition(age,.12f,.7f*end)*(1.f-transition(age,end,end+1.25f));
    return {1.f-wet*cooled,wet*vapor};
}

// A wet radiation field fills its existing footprint quickly, then sinks.
// Its owner's visibility, damage radius, cleanup and final fade still apply.
struct Mist {
    float height,density,release;
};

inline Mist radiationMist(float depth,float age,float lifetime,float density,float release) {
    const float deep=depthFraction(depth);
    if(deep<=0 || !(age>=0) || !(lifetime>0)) return {1.f,density,release};
    const float end=(std::min)(2.65f-1.15f*deep,.6f*lifetime);
    const float settled=transition(age,.24f*end,end);
    const float rise=transition(age,0.f,.48f*end);
    return {1.f-.69f*deep*settled,density+deep*(rise*(1.f-.40f*settled)-density),
        release+deep*(1.f-settled-release)};
}

// Billboards are drawn after the cloud pass. Estimate how much of the
// visible haze lies between a droplet and the eye, using an ellipsoid
// inside the cloud's footprint. No volume readback or per-pixel pass.
struct SprayHaze {
    Point centre;
    float invRadius,invHeight,density;

    float coverage(Point p,Point eye) const {
        if((p.z-centre.z)*invHeight>=1 && eye.z>=p.z) return 0;
        const float x=(p.x-centre.x)*invRadius,y=(p.y-centre.y)*invRadius,z=(p.z-centre.z)*invHeight;
        const float u=(eye.x-p.x)*invRadius,v=(eye.y-p.y)*invRadius,w=(eye.z-p.z)*invHeight;
        const float length2=u*u+v*v+w*w;
        if(length2<=1.e-8f) return 0;
        const float t=-(x*u+y*v+z*w)/length2;
        if(t<=0 && x*x+y*y+z*z>=1.f) return 0; // entirely behind the droplet
        const float a=x+t*u,b=y+t*v,c=z+t*w;
        const float chord2=1.f-(a*a+b*b+c*c);
        if(chord2<=0) return 0;
        const float half=std::sqrt(chord2/length2);
        const float path=(std::min)(1.f,t+half)-(std::max)(0.f,t-half);
        if(path<=0) return 0;
        return std::clamp(density*chord2*path/(2.f*half),0.f,1.f);
    }
};

// Retain some spray at peak brightness. Restore the unlit coverage as
// the actual local light fades, independently of the particle lifetime.
inline float sprayVisibility(float coverage,float light) {
    return (1.f-.8f*coverage)*(1.f-.57f*light/(.42f+light));
}

inline float projectedRadius(float radius,float altitude) {
    if(altitude<=0) return radius;
    if(altitude>=radius) return 0;
    return std::sqrt(radius*radius-altitude*altitude);
}
}
