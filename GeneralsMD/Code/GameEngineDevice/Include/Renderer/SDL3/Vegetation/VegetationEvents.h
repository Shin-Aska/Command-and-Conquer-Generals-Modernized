#pragma once
#include "VegetationSurface.h"
#include "Platform/VegetationEffects.h"
#include <unordered_map>
#include <utility>

namespace veg {
// The logic clock includes both the selected tick rate and game speed.
// Keep event dates in logic ticks. The sparse surface works in 30 Hz game
// frames, so its fade buckets have the same cost at every simulation rate.
struct Clock {
    // Half, quarter-step and double speeds give tick rates with denominators
    // 2, 3 or 5. Thirtieths represent all of them without long-match drift.
    Clock(float rate=30.f) : units((std::max)(1,int(std::lround(rate*30)))) {}
    int ticks(int frames) const { return int((frames*int64_t(units)+scale-1)/scale); }
    float age(int ticks) const { return float(ticks*scale)/units; }
    int frame(int tick) const { return int(tick*scale/units); }
    static constexpr int BendInterval=30/UnitBends::Rate;
    int bendFrame(int tick) const {return frame(tick)/BendInterval;}
    // Interpolate between actual sample ticks, including non-integral
    // tick rates where consecutive intervals differ by one tick.
    float bendMix(int tick,float fraction) const {
        const int base=bendFrame(tick)*BendInterval;
        const int first=ticks(base),next=ticks(base+BendInterval);
        return std::clamp((tick-first+fraction)/float(next-first),0.f,1.f);
    }
private:
    static constexpr int64_t scale=30*30;
    int units;
};

// An active visual emitter. Size zero leaves the stock particle path alone.
// Only a live Fire Wall segment deposits local heat. Fallout has its own cold mask.
struct FireSite {
    Vec center{};
    float radius=0;
    bool wall=false,blue=false,snow=false;
    float wallAge=0; // Game seconds since the live particle system started.
    unsigned source=0; // Launcher of the live wall segment, zero if unknown.
    struct WallSpacing { int intervals=1; float gain=0; };
    WallSpacing spacingFrom(const FireSite& older) const;
    FireSite between(const FireSite& older,float fraction) const;
    static FireSite identify(const char* name);
    float spriteWeight() const;
    void append(std::vector<Emitter>& medium,int id,float seconds,float visibility,float wind) const;
};

struct FalloutPatch {
    Vec root{};
    float radius=0;
    unsigned seed=0;
    bool snow=false,visible=false;
    bool append(std::vector<Emitter>& out,Vec center,float reach,float seconds,float age,
                float fade,float wind,bool full=true) const;
};
std::vector<FalloutPatch> falloutPatches(Vec center,float radius,int seed);

// Only the owner can keep a field hot. Leaving sight or cleaning it up
// immediately removes live fire. The surface keeps the scar independently.
struct RadiationZone {
    uint32_t owner;
    Vec center;
    float radius;
    int born,expires,lastStamp;
    bool active=false;
    std::vector<FalloutPatch> sites;
    uint64_t ashVersion=0;
};
constexpr unsigned MaxRadiationZones=8;
struct Motion;

// Disposable view state for one map and one observer. Only visible, dry ground
// contacts enter here. There is no unit ownership, damage or ignition timer.
class Battlefield {
public:
    struct Wave {
        Vec origin;
        float radius;
        int start;
        int last=0;
        int arrival(float distance,Clock clock) const {
            return start+clock.ticks(1+int(14*distance/radius));
        }
    };
    Battlefield(int width,int height,int border,std::vector<uint8_t> water,int viewer);
    bool advance(int frame,int viewer,float ticksPerGameSecond=30.f);
    bool hasWaves() const { return !shocks.empty() || !crossed.empty(); }
    bool treeHit(Vec root,int previous,int& arrival,Vec& direction) const;
    VegetationEffects::Effect flameAt(Vec root) const;
    int treeConsumptionTick(Vec root,uint64_t previousAsh) const;
    void vehicle(uint32_t id,Vec at,float halfWidth,bool snow);
    void scorch(Vec at,float radius);
    void blast(Vec at,float radius);
    void fallbackBlast(Vec at,float radius);
    bool strike(Vec at,VegetationEffects::Hit hit,std::vector<WeaponMark>& history,int hitFrame=-1);
    void impact(WeaponMark mark,unsigned source,bool visible,std::vector<WeaponMark>& history,int hitFrame=-1);
    void restore(const WeaponMark& mark,size_t index,int now=-1,float ticksPerGameSecond=30.f);
    void capture(Motion& out) const;
    bool resume(const Motion& in,int now,float ticksPerGameSecond);
    int toxinStart(Vec at,WeaponMark::Kind kind,unsigned owner,std::vector<WeaponMark>& history) const;
    struct Pulse {
        unsigned owner;
        Vec at;
        int expires=0;
        bool visible=false,snow=false;
    };
    std::vector<Pulse> beamPulses;
    std::vector<FireSite> fieldFires;
    std::vector<FireSite> treeFires;
    void beginRadiation();
    void radiationContact(unsigned owner,Vec at,float radius,int expires,std::vector<WeaponMark>& history);
    RadiationZone* radiation(uint32_t owner,Vec center,float radius,int born,int expires);
    std::vector<RadiationZone> radiationZones;
    void finish();
    Surface surface;
    Clock clock;
    int observer;
    int tick=-1;
    unsigned tracks=0,scorches=0,blasts=0,toppled=0,singed=0;
    std::vector<Wave> shocks;
    struct Contact { Vec center; float radius; int tick; };
    std::vector<Contact> contacts;
    std::unordered_map<unsigned,FireSite> fires;
    struct WallPlume { unsigned newer,older,index; float gain; FireSite site; };
    std::vector<WallPlume> wallPlumes;
private:
    // FX and damage can arrive in either order. Keep only a short, bounded
    // history of the centres, never a pointer into a map or a save.
    struct Detonation {
        Vec at;
        int start;
        float fallback=0,radius=0,wave=0,scar=0,heat=0;
        bool resolved=false,painted=false,blue=false;
        size_t mark=WeaponMark::MaxMarks;
    };
    Detonation* findStrike(Vec at);
    std::vector<Detonation> recent;
    std::vector<Wave> crossed; // Last arrivals between two rendered frames.
    void pressure(Vec at,float radius,float wave);
    struct Tread {Vec at; int last=-1;};
    std::unordered_map<uint32_t,Tread> treads;
    std::unordered_map<int,int> burnt;
    // Owners whose ground has already burned while all fire slots were busy.
    std::unordered_map<uint32_t,int> waitingRadiation;
    struct Tip {size_t index; int tick;};
    std::unordered_map<unsigned,Tip> beamTips;
    std::unordered_multimap<int,size_t> toxins;
    void remember(const WeaponMark& mark,size_t index);
    unsigned remaining=0;
};

// Separate from a map tree's saved topple transform. A genuine topple always wins.
struct TreeReaction {
    Vec direction{};
    int start=-1,scorched=-1,consumed=-1;
    float sine=0,cosine=1,shade=1,rest=0,growth=1;
    bool down=false;
    bool step(int now,Clock clock={});
    bool gone(int now) const {return consumed>=0 && now>=consumed;}
    bool expired(int now,Clock clock={}) const;
    Vec rotate(Vec local) const;
};

// Only transferable visual state. The original game still saves the
// actual trees, vehicles and active damage sources.
struct Motion {
    int observer=-1,tick=-1;
    std::vector<Surface::Stamp> stamps;
    std::vector<Battlefield::Wave> waves;
    std::vector<std::pair<unsigned,TreeReaction>> trees;
    std::vector<std::pair<unsigned,Vec>> treads;
    std::vector<std::pair<int,int>> scorchTimers;
};
} // namespace veg
