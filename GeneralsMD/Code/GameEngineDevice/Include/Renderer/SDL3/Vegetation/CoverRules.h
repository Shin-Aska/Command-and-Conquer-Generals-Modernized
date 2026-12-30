#pragma once
#include "VegetationTypes.h"
#include <cstring>

// Reference rules for the standalone preview's density comparison. The
// live map uses FoliagePlacement for roots and VegetationPlanting for species.
namespace veg {
enum class Species : uint8_t { Bush, Lilac, Scrub, Fern, Fir, Snag, Count };

// Tournament Desert paints its grassy flats with SandType6. It lacks
// "grass" in its name, so classify it independently of the normal blade
// colour samples. Neighbouring dunes, paths and wet sand stay bare.
inline bool steppePaint(const char *name) {
    return name && std::strlen(name)==9 && fp::nameHas(name,"sandtype6");
}

// Zero Hour Reforged 215597522 and 3b8c3c083, adapted to our painted
// terrain, physical blade sizes and the budget of the instance stream.
inline float coverSpan(float span,bool lush) { return lush?110.f+(span-110.f)/1.8f:span; }
inline float coverBudget(bool lush) { return detail::DENSE_TARGET*(lush?3.f:1.f); }
inline float coverScale(int kind,bool lush) { return lush?(kind==fp::DRY_GRASS?1.29f:1.54f):1.f; }

template<class Noise>
bool adjustCover(int kind,bool lush,bool steppe,bool grass,float x,float y,float patch,
                 Noise noise,float& density,float& taper) {
    const bool dry=kind==fp::DRY_GRASS;
    if(lush) density*=dry?1.36f:1.7f;
    if(dry && (steppe || (lush && grass))) {
        const float stand=art::smooth((.62f*noise(x/27,y/27,132)+.38f*patch-.26f)*2.1f);
        density*=steppe?.38f+.48f*stand:.72f+.28f*stand;
        taper*=steppe?.53f+.47f*stand:.72f+.28f*stand;
    }
    return dry && (steppe || lush);
}

// A darker sheath and bleached tips distinguish straw from the dune below.
inline void strawColour(float patch,float variation,Vec& root,Vec& tip) {
    root={root.x*.48f,root.y*.49f,root.z*.76f};
    tip=Vec{tip.x*.73f,tip.y*.74f,tip.z*1.02f}*(.83f+.22f*patch+.17f*variation);
}

// World coordinates make the High population a stable subset of Ultra.
// Budget expansion in 8 x 8 blocks, without suppressing a High site.
template<class Emit>
void growUnderstory(int x,int y,const unsigned char* cell,bool steppe,fp::BladeStyle style,
                    uint8_t& bushes,Emit plant) {
    using namespace fp;
    const bool green=cell[BYTE_GRASS]!=0;
    const Bare material=Bare(cell[BYTE_KIND]&KIND_BARE_MASK);
    const bool white=material==BARE_SNOW,dry=material==BARE_DESERT || material==BARE_DIRT;
    if(!green && !white && !dry) return;
    const ShrubSite site(x,y,cell);
    auto drift=[&](float scale,int salt){
        return art::smooth((shrubNoise(x/scale,y/scale,salt)-.42f)/.26f);
    };
    const float high=white?0:site.chance()*(green?1.f:.35f);
    const float stand=.67f*shrubNoise(site.wx/49,site.wy/49,623)+.33f*shrubNoise(site.wx/22,site.wy/22,624);
    const float lush=green?high*5+.6f*art::smooth((stand-.4f)/.2f):
                     (std::max)(high*5,(white?.07f:.20f)*drift(7,633));
    if(site.pick(0)<lush && (site.pick(0)<high || bushes<46)) {
        ++bushes;
        const bool parched=dry || steppe || style==DRY_GRASS;
        // The grassy margins shelter more leafy shrubs than open sand.
        const float leafy=steppe?.48f:dry?.21f:0.f;
        const bool scrub=white || (site.dry(parched) && site.pick(12)>=leafy);
        const bool bloom=!parched && !scrub && shrubNoise(site.wx/110,site.wy/110,627)>.72f && site.pick(8)<.5f;
        plant(scrub?Species::Scrub:bloom?Species::Lilac:Species::Bush,
              site.tuft,site.radius(),site.pick(0)<high);
    }
    if(!green || steppe || style==DRY_GRASS) return;
    const float sparse=pieceChance(PIECE_FERN,cell,x,y);
    float roll=unit(hash(x,y,SALT_PIECE+PIECE_FERN));
    if(roll<(cell[BYTE_CANOPY]?sparse*1.8f:.6f*drift(6,631))) {
        auto t=placeTuft(x,y,pieceSlot(PIECE_FERN));
        plant(Species::Fern,t,7.f*t.scale,roll<sparse);
    }
}

} // namespace veg
