#pragma once
// View data shared by the map renderer and the standalone vegetation preview.
#include "W3DDevice/GameClient/GrassArt.h"
#include "W3DDevice/GameClient/GrassDetail.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <vector>

namespace veg {
namespace fp = FoliagePlacement;
namespace art = fp::GrassArt;
namespace detail = fp::GrassDetail;
using Vec = art::Vec;
using Pixel = uint32_t;
constexpr float CellSize = 10.f;
constexpr int BladeSide = fp::BladeShade::CELLS;
inline float dot(Vec a, Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline Pixel colour(Vec c, uint32_t a=255) {
    auto pack=[](float f) {return uint32_t(std::clamp(f,0.f,1.f)*255.f+.5f);};
    return pack(c.x) | (pack(c.y)<<8) | (pack(c.z)<<16) | (a<<24);
}

struct Plant {
    Vec root;
    float height;
    uint32_t base,tip,seed,flags;
    unsigned shape() const {return flags&511;}
};
static_assert(sizeof(Plant)==32 && offsetof(Plant,base)==16);
constexpr int Shapes=512;
unsigned topology(int kind,int x,int y,bool heads,float flowers);
std::vector<uint16_t> templateIndices(unsigned shape);

// World-space ellipsoids. Positive strength emits heat, negative strength
// supplies soot. Shear displaces the top along the prevailing wind (+X).
struct Emitter {
    // Blue napalm occupies the high range of positive heat. Soot stays negative.
    static constexpr float Blue=4.f;
    static constexpr float Steam=-4.f;
    Vec center;
    float strength;
    Vec radius;
    float shear;
};
static_assert(sizeof(Emitter)==32);
constexpr int NoiseSide=64,NoiseAtlas=(NoiseSide+2)*8;
std::vector<Pixel> flowNoise();
} // namespace veg
