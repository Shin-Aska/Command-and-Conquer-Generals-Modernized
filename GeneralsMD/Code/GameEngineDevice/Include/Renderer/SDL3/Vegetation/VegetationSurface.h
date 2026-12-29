#pragma once
#include "VegetationTypes.h"
#include "Platform/WeaponMark.h"

namespace veg {
// Grass and understory share a slot per mover until its trail has settled.
// Short-lived motion never adds terrain pigment or saved treads.
class UnitBends {
public:
    static constexpr unsigned Capacity=30;
    static constexpr int Rate=15, Lifetime=Rate; // one game second
    static constexpr int MaxSide=512;
    static bool moving(float vx,float vy) {return vx*vx+vy*vy>.0001f;}
    static float reach(float vehicleHalfWidth) {
        return vehicleHalfWidth>0 ? std::clamp(vehicleHalfWidth,2.5f,12.f)+4.f : 4.f;
    }
    void begin(int now);
    bool samplingUnits() const {return sampling;}
    bool accepts(uint32_t id) const;
    void move(uint32_t id,Vec at,Vec velocity,float vehicleHalfWidth);
    bool raster();
    unsigned active() const {return count;}

    // Two independently snapped rectangles in the impression texture.
    // RG = weighted tilt, B = vehicle coverage, A = total coverage.
    struct Snapshot {
        std::vector<Pixel> pixels;
        int width=0,height=0;
        float x=0,y=0,step=0;
        uint64_t version=0;
        void clear() {pixels.clear();width=height=0;}
    };
    std::array<Snapshot,2> maps;
    unsigned current=0;
    const Snapshot& latest() const {return maps[current];}
    const Snapshot& prior() const {return maps[current^1];}
private:
    struct Slot {
        uint32_t id;
        Vec at;
        int seen,painted;
    };
    struct Stroke {
        Vec center,along;
        float halfLength,radius;
        int birth;
        bool vehicle;
    };
    std::array<Slot,Capacity> slots{};
    std::vector<Stroke> strokes; // At most one per slot per sample.
    unsigned count=0;
    int frame=-1,previous=-1;
    bool sampling=false,dirty=false;
};

// A sparse, world-anchored attribute map. Each 4x4-cell page has a one-pixel
// gutter, so filtering matches even when adjacent pages are far apart on GPU.
// RG = signed lay direction and amount, B = soot, A = heat or a foundation.
class Surface {
public:
    static constexpr int Cells=4, Interior=32, Side=Interior+2, Columns=16;
    static constexpr unsigned MaxPages=1024, MaxStamps=384;
    static constexpr float Size=Cells*CellSize, Step=Size/Interior;
    static constexpr Pixel Neutral=0x8080;
    // The low half of each directory entry addresses temporary impressions.
    // The high half addresses a smaller, permanent ash tile. It lives at
    // the other end of the same atlas and never reserves a tread/brush slot.
    static constexpr int AshInterior=Cells*2, AshSide=AshInterior+2;
    struct AshTile {
        int index;
        uint64_t version;
        std::array<Pixel,AshSide*AshSide> pixels;
    };
    enum Kind { Blast, Burn, Track, Trunk, Foundation, Clearing, Scorch, Gust };
    struct Stamp {
        Kind kind;
        Vec p,dir;
        float radius,length;
        int birth; // 30 Hz game frames, as are all surface update times.
        bool onSnow=false;
        int end() const;
    };
    struct Ink {
        uint16_t offset,power;
        int8_t x,y;
        uint8_t soot,glow;
    };
    static_assert(sizeof(Ink)==8);
    struct Brush : Stamp {
        std::vector<Ink> ink;
        unsigned sequence=0; // Only the first page owns the saved copy.
        bool cached=false;
    };
    struct Page {
        int index=-1,nextFade=0,nextHeat=0;
        unsigned applied=0;
        int due() const {return (std::min)(nextFade,nextHeat);}
        uint64_t version=0,previous=0;
        int x0=0,y0=0,x1=Side,y1=Side;
        std::vector<Brush> stamps;
        std::array<Pixel,Side*Side> pixels;
    };
    Surface(int cellsX,int cellsY,int border,std::vector<uint8_t> water);
    template<class Map> explicit Surface(const Map& map)
        : Surface(map.width,map.height,map.border,{}) {
        water.reserve(map.cells.size());
        for(const auto& cell:map.cells) water.push_back(cell.water);
    }
    Surface(const Surface&)=delete;
    Surface& operator=(const Surface&)=delete;
    void reset();
    void setSnow(bool enabled,int now);
    // Optional, immutable per-observer test mask. Empty means a fully visible
    // sandbox. A camera leaving a cell is never a visibility change.
    void setVisibility(std::vector<uint8_t> cells);
    // Keep the original dry (0) and water-only (1) mask values. In Modern
    // water the remaining range describes how much of a blast mark or
    // permanent scar is visible on the submerged terrain.
    static uint8_t seabed(float depth);
    bool wet(int cell) const {return !water.empty() && water[cell];}
    bool observable(int cell) const {return visibility.empty() || visibility[cell];}
    bool touchesLand(Vec center,float radius) const {return touches(center,radius,false);}
    bool canImprint(Vec center,float radius) const {return touches(center,radius,true);}
    bool add(const Stamp&);
    void collectStamps(std::vector<Stamp>& out) const;
    bool impact(Kind kind, Vec at, float radius, int now);
    void remove(Vec center,int now);
    void cool(Vec center,float radius,int now);
    bool fallout(Vec center,float radius);
    bool imprint(const WeaponMark& mark);
    float burnAt(Vec p) const;
    bool consumesTree(Vec root) const { return burnAt(root)>=.62f; }
    struct Exposure {
        float x,y,radius;
        WeaponMark::Kind kind;
        unsigned strength;
        bool operator==(const Exposure& b) const {
            return x==b.x && y==b.y && radius==b.radius && kind==b.kind && strength==b.strength;
        }
    };
    void setExposure(const std::vector<Exposure>& fields);
    std::vector<Pixel> wilt;
    uint64_t wiltVersion=0;
    UnitBends bends;
    void update(int now);
    Pixel sample(Vec p) const;

    const int cellsX,cellsY,border;
    float world(int i) const {return (i-border)*CellSize;}
    int cell(float v) const {return int(floorf(v/CellSize))+border;}
    bool contains(float x,float y) const {
        return x>=world(0) && y>=world(0) && x<world(cellsX-1) && y<world(cellsY-1);
    }
    const uint64_t id;
    const int width,height;
    std::vector<Pixel> directory;
    std::vector<Page> pages;
    std::vector<AshTile> ash;
    uint64_t ashVersion=0;
    uint64_t revision=0,directoryVersion=0;
    unsigned occupied=0,rejected=0;
    size_t cacheBytes=0;
private:
    bool dirty=false,snow=false;
    int next=0;
    unsigned sequence=0;
    std::vector<unsigned> free;
    std::vector<uint8_t> visibility,water;
    std::vector<Ink> scratch;
    std::vector<Exposure> exposure;
    bool touches(Vec center,float radius,bool includeBed) const;
    bool markable(int cell,bool includeBed) const {
        return observable(cell) && (!wet(cell) || (includeBed && water[cell]>1));
    }
    float shoreWeight(int index,float x,float y,bool includeBed=false) const;
    enum class BurnShape { Crater, Beam, Fallout };
    bool burn(Vec center,float radius,BurnShape shape);
    void paint(int index,const Stamp&);
    static unsigned slot(Pixel addr) {return (addr&255)-1+Columns*(((addr>>8)&255)-1);}
    void raster(Page&,int now);
};
} // namespace veg
