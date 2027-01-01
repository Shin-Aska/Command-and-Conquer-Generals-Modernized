#pragma once
#include "Scene.h"
#include "Vegetation/VegetationEvents.h"
#include <unordered_map>

namespace veg {
enum class Tool { Pan, Blast, Fire, Vehicle, Build, Clear };
enum class Scenario { Trees, Blast, Fire, Vehicle, Building, Mixed, Stress, Impact, Firewall, Shockwave,
                      Tank, Timed, Quench, Nuclear };
constexpr const char* Scenarios[]={"trees","blast","fire","vehicle","building","mixed","stress","impact",
                                  "firewall","shockwave","tank","timed","quench","nuclear"};
inline bool tankDemo(Scenario s) {return s==Scenario::Tank || s==Scenario::Timed || s==Scenario::Quench;}
constexpr float PadX=19,PadY=14,ShockRadius=36,FireRadius=16;
constexpr int Hertz=30;
// Local fixtures for a single hit and a moving patch with repeated damage.
// A live integration would take its radius and end event from the source.
constexpr int WallTicks=4*Hertz,SmokeTicks=2*Hertz;
constexpr float ContactRadius=10;
constexpr int WaveTicks=Hertz/2;
// These timings and hit points belong exclusively to the sandbox.
constexpr int SweepStart=15,SweepEnd=SweepStart+54,WallEnd=SweepEnd+WallTicks;
constexpr int CrossingStart=48,LateStart=WallEnd+6,QuenchTick=4*Hertz;
constexpr int HitsPerSecond=4,WallDamage=4;

inline float distance2(Vec a,Vec b) {
    const float x=a.x-b.x,y=a.y-b.y;
    return x*x+y*y;
}
inline Vec along(float a) {return {cosf(a),sinf(a),0};}
inline Vec flat(Vec v) {return {v.x,v.y,0};}
inline bool inside(Vec p,Vec center,float margin=0) {
    return fabsf(p.x-center.x)<=PadX+margin && fabsf(p.y-center.y)<=PadY+margin;
}

struct Tree {
    Vec root,dir{};
    float height,yaw,tint,angle=0,rest=0,charred=0,growth=1,fallTime=1;
    unsigned seed;
    int next=-1,fall=-1,ignition=-1,burnTime=0,hops=0,regrow=-1;
    int lastContact=-1;
    float scorch=0;
    uint8_t species;
    bool hidden=false,burning=false,landed=false;
};
struct Flame {
    Vec center;
    int birth,hops,cell,duration,spreadTick;
};
enum class Residue { Scorch, ScorchAndSmoke };
// A wall can mark vegetation. Only this half-open interval is dangerous.
struct FlameContact {
    Vec start,center,velocity;
    float radius;
    int birth,end;
    Residue residue;
    int brushStamp=-1; // Last painted scorch. Scripted sources never join a stroke.
    bool active(int now) const {return now>=birth && now<end;}
};
enum class Impulse { Explosion, Pressure };
struct Burst {
    Vec center;
    int birth;
    float radius;
    Impulse kind;
};
// One timed source. The scattered flames are view data and never become
// independent wall contacts, spreading fires or extra sources of damage.
struct Fallout {
    using Patch=FalloutPatch;
    static constexpr int Impact=2*Hertz, Duration=30*Hertz;
    static constexpr float Radius=200.f, PressureRadius=Radius*.91f;
    Vec center{};
    int end=0;
    std::vector<Patch> fires;
    bool active(int tick) const {return tick>=Impact && tick<end;}
    float age(int tick) const {return (tick-Impact)/float(Hertz);}
    float left(int tick) const {return std::max(0,end-tick)/float(Hertz);}
    bool contains(Vec p,int tick) const {return active(tick) && distance2(center,p)<Radius*Radius;}
};
struct Vehicle {
    Vec position,dir;
    float left,speed=0;
    int stopped=-1;
    int hp=100,lastPulse=-1,lastRadiation=-1;
    bool probe=false;
};
struct TankDemo {
    Vec hull{},aim{};
    bool present=false,firing=false;
    int probeHp=-1;
    bool exposed=false;
};
struct Cursor {
    Tool tool=Tool::Pan;
    Vec at{},destination{};
    bool show=false,valid=false,drag=false;
};
struct Census {
    unsigned ignitions=0,treeIgnitions=0,knocked=0,crushed=0,blocked=0;
    unsigned placed=0,removed=0,extinguished=0,blasts=0,tracks=0;
    unsigned contactDamage=0,scorchedTrees=0,radiationDamage=0;
};

// Entirely local visual state. Neither view culling nor frame rate advances it.
// The height field, tree placement, and eligibility of every grass clump stay immutable.
class Interactions {
public:
    static constexpr unsigned MaxFire=160,MaxBurning=80,MaxVehicles=12,MaxBuildings=32,MaxBursts=24;
    explicit Interactions(const Scene&);
    void observer(std::vector<uint8_t> visibility);
    void reset(Scenario scenario=Scenario::Trees,Vec center={});
    void advance(int ticks=1);
    void refresh() {surface.update(tick);}
    bool blast(Vec p,float radius=ShockRadius,Impulse kind=Impulse::Explosion);
    bool contact(Vec p,float radius,int duration,Vec velocity={},Residue residue=Residue::Scorch);
    bool paint(Vec p);
    void stopPainting() {painting=false;}
    unsigned activeContacts() const;
    bool hot(Vec p) const;
    bool ignite(Vec p,float radius=FireRadius);
    bool vehicle(Vec from,Vec to);
    bool build(Vec p);
    bool clear(Vec p);
    bool cleanFallout();
    bool allowed(Tool tool,Vec p) const;
    bool covered(Vec p,float margin=0) const;
    bool exposed(Vec p) const;
    static Camera grove(const Scene&);

    const Scene& scene;
    Surface surface;
    std::vector<Tree> trees;
    std::vector<Flame> flames;
    std::vector<FlameContact> contacts;
    std::vector<Burst> bursts;
    std::vector<Vehicle> vehicles;
    TankDemo tank;
    Fallout fallout;
    std::vector<Vec> buildings;
    int tick=0;
    unsigned burning=0;
    Scenario scenario=Scenario::Trees;
    Cursor cursor;
    Census totals;
private:
    Vec center{},depot{},tip{};
    bool painting=false;
    bool dab(Vec p);
    std::vector<int> first;
    std::unordered_map<int,int> cooldown;
    int nextFireEvent=0;
    template<typename F> void nearby(Vec p,float r,F function);
    template<typename F> void cells(Vec p,float r,F function);
    Vec cellCenter(int i) const;
    bool kindle(int i,int hops);
    bool light(Tree&,int hops);
    bool extinguish(Vec p,float radius);
    void topple(Tree&,Vec dir,float delay);
    void putOut(Tree&);
    void fireStep();
    void contactStep();
    void moveVehicles();
    void exposureStep();
    void treeStep();
    void sweep();
    void nuclearStrike();
    void burnGround();
    void script();
};

void verifyInteractions();
} // namespace veg
