// Generals Modernized • standalone SDL/Vulkan vegetation preview.
#pragma once
#include "Vegetation/CoverRules.h"
#include <string>

namespace veg {
constexpr float Degrees = art::Tau / 360.f;
constexpr Vec Sun = {-.55f,-.31f,.78f};

inline Vec product(Vec a, Vec b) { return {a.x*b.x,a.y*b.y,a.z*b.z}; }
inline Vec rgb(Pixel p) {return Vec{float(p&255),float((p>>8)&255),float((p>>16)&255)}*(1.f/255.f);}
float noise(float x, float y, int salt);

enum class Foliage { Base, High, Ultra };
struct Patch {
    int x,y,side,cells=0;
    Vec center{}, extent{};
    int steppe=0,skirts=0;
    int sites(Foliage tier) const {
        return cells+(tier!=Foliage::Base?steppe:0)+(tier==Foliage::Ultra?skirts:0);
    }
};
struct Camera {
    float x=0, y=0, span=258.523f, yaw=0, pitch=37.5f;
};
struct View {
    Vec eye,forward,right,up,focus;
    float tanX,tanY,span;
    View(Camera camera, float ground, float aspect);
    bool sees(const Patch& patch) const;
};
struct Cell {
    uint16_t tiles[3]={};
    uint8_t masks[2]={};
    float height=0;
    uint8_t canopy=0;
    bool blocked=false,flip=false,grass=false,water=false,cliff=false;
    // One bit for each root in the surrounding 3x3 cells whose crown
    // overlaps this cell. Only the root cell stores its local coordinates.
    uint16_t crowns=0;
    uint8_t bushU=0,bushV=0,bushRadius=0;
    bool steppe=false;
    bool grows(Foliage tier) const {
        return grass || (tier!=Foliage::Base && steppe) || (tier==Foliage::Ultra && crowns);
    }
    float shade=1;
};
struct Tile {
    static constexpr int Side=32;
    // VGP1 stores each terrain image as groups of four 32px quarters.
    uint16_t first=0,across=0;
    fp::BladeStyle kind=fp::NO_BLADES;
    fp::Bare bare=fp::BARE_NONE;
    bool steppe=false;
    fp::BladeStyle style(Foliage tier) const {return tier!=Foliage::Base && steppe?fp::DRY_GRASS:kind;}
    std::array<Pixel,Side*Side> pixels;
    std::array<Vec,64> mip;
    void filter();
};
struct Sample {
    fp::BladeStyle kind;
    float coverage;
    Vec tint;
};
struct TreeSite {
    float x,y;
    uint8_t species,small;
};
struct Sprout {
    Vec root;
    float size;
    uint8_t yaw,tint;
    Species kind;
    bool high; // retained when Ultra is switched off
};
struct Scene {
    // Existing field tiles bound a regular group of curved patches. Keep
    // only occupied child IDs, in terrain order.
    struct Children {
        static constexpr int Across=detail::PATCH_CELLS/BladeSide;
        static_assert(Across*BladeSide==detail::PATCH_CELLS);
        unsigned count=0;
        std::array<unsigned,Across*Across> ids{};
    };
    int width=0,height=0,border=0;
    Camera start;
    Vec sun=Sun,light={1,1,1}; // Neutral studio rig for fixtures without VGL1.
    bool mapLight=false,hasSteppe=false;
    std::string name;
    std::vector<Tile> tiles;
    std::vector<Cell> cells;
    std::vector<TreeSite> trees;
    std::vector<Patch> field,curved;
    std::vector<Children> children;
    std::vector<Sprout> cover;
    std::vector<unsigned> offsets; // compact, terrain-ordered runs per field patch
    explicit Scene(const std::string& path);
    const Cell& at(int x,int y) const {return cells[size_t(y)*width+x];}
    float world(int i) const {return (i-border)*CellSize;}
    bool contains(float x,float y) const {
        return x>=world(0) && y>=world(0) && x<world(width-1) && y<world(height-1);
    }
    int cell(float x) const {return int(floorf(x/CellSize))+border;}
    int index(Vec point) const {return cell(point.y)*width+cell(point.x);}
    Vec surface(float x,float y) const {return {x,y,elevation(x,y)};}
    bool pick(const View&,float ndcX,float ndcY,Vec& point) const;
    float elevation(float x,float y) const;
    Sample sample(const Cell& cell,float u,float v,float pick,Foliage tier) const;
    void constrain(Camera& c) const;
    static float weight(int mask,int corner) {return float((mask>>corner)&1);}
private:
    void meadow();
    void growCover();
    void indexCrowns();
    void load(const std::string& path);
    void patches(std::vector<Patch>& out,int side);
};
} // namespace veg
