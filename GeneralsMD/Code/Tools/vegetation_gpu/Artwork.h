#pragma once
#include "Grass.h"
#include "Interactions.h"

namespace veg::artwork {
enum Tile { Leaves, Russet, Frond, Needles, FilterPad, Smoke, ScorchNoise, Fireball,
            Shadow, Halo, Spark, Dust, Circle, Square, Cinders, Streak };
constexpr int Side=128,Across=4,AtlasSize=Side*Across;
constexpr int Levels=5,Guard=1<<(Levels-1);
std::vector<Pixel> atlas();
Mesh model(Model type);

struct Object {
    Vec origin;
    float scale;
    float cosYaw,sinYaw,dx,dy;
    float sinFall,cosFall,charred,variation; // Burning trees encode variation as -1 - tint.
};
struct Billboard {
    Vec origin;
    float tile;
    Vec right;
    Pixel colour;
    Vec up;
    float depth;
};
// Keep absolute positions at float precision. Quad offsets and the local
// ground plane fit signed 1/128 world units, including a 90-unit blast.
struct PackedQuad {
    Vec origin;
    Pixel tint;
    int16_t rx,ry,rz,ux,uy,uz,ground,tile;
};
static_assert(sizeof(Object)==48 && sizeof(PackedQuad)==32);
struct Frame {
    std::array<std::vector<Object>,Models> groups;
    std::vector<Object> objects;
    std::vector<Billboard> sprites;
    std::vector<PackedQuad> quads,rootShadows;
    std::vector<Emitter> emitters;
    unsigned fallen=0,visible=0,groundFires=0;
    unsigned shrubs=0,flowers=0,ferns=0,edgeTrees=0,scrub=0;
    void understory(const Interactions&,const View&,Foliage);
    void compose(const Interactions&,const View&,float wind=1,bool snow=false,bool falloutFires=true,
                 Foliage level=Foliage::Base);
};
} // namespace veg::artwork
