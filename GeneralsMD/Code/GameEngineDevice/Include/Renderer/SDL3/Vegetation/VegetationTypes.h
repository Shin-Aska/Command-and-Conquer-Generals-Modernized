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

// A patch draws a ranked prefix. Only its changing tail needs updates,
// including when the player reverses the zoom partway through a fade.
struct GrassFade {
    unsigned solid=0,firstChanged=0;
    std::vector<uint8_t> age;
    unsigned count() const { return unsigned(age.size()); }
    void advance(unsigned wanted,unsigned ms) {
        firstChanged=(std::min)(wanted,solid);
        if(firstChanged==wanted && count()==wanted) return;
        if(ms>=detail::FADE_MS) {
            age.resize(firstChanged);
            age.resize(wanted,detail::FADE_MS);
            solid=wanted;
            return;
        }
        if(!ms) {firstChanged=count();return;}
        if(wanted>count()) age.resize(wanted,0);
        solid=firstChanged;
        for(unsigned i=firstChanged;i<count();++i) {
            const unsigned t=age[i];
            age[i]=uint8_t(i<wanted ? (std::min)(detail::FADE_MS,t+ms) : t>ms ? t-ms : 0);
            if(age[i]==detail::FADE_MS) ++solid;
        }
        while(count()>wanted && !age.back()) age.pop_back();
    }
    // The shape has already been selected when packing the GPU record.
    // Tufts can reuse its zero low byte. Blades only need RGB in the tip.
    void pack(Plant& plant,unsigned i) const {
        if(i<solid) return;
        const uint32_t alpha=(std::max)(1u,uint32_t(detail::fade(float(age[i])/detail::FADE_MS)*255.f+.5f));
        if(plant.shape()==0) plant.flags|=255u-alpha;
        else plant.tip=(plant.tip&0xffffffu)|(alpha<<24);
    }
};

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
