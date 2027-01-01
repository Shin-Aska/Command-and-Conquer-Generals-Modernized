#pragma once
#include "Scene.h"
#include "Vegetation/VegetationCover.h"
#include <cstddef>

namespace veg {
enum class Mode { Current, Expanded, Instanced, Split };
constexpr const char* FoliageNames[]={"base","high","ultra"};
struct Options {
    Mode mode=Mode::Split;
    Foliage foliage=Foliage::Base;
    Foliage grassTier(const Scene& scene) const {
        // High reuses the base blade buffers wherever the original
        // grass classifier already covered every painted material.
        if(mode==Mode::Current || (foliage==Foliage::High && !scene.hasSteppe)) return Foliage::Base;
        return foliage;
    }
    float density=1, wind=1;
    bool light=true, contacts=true, match=false, field=true, stream=false, snow=false;
    bool falloutFires=true, falloutHeat=true;
    float split=.5f;
};

struct PatchData {
    Mesh mesh,contact;
    std::vector<Pixel> shadow;
    std::vector<uint32_t> ends;
    std::vector<Plant> plants;
    unsigned total=0;
};
struct Selection {
    std::vector<unsigned> blades,field,ground;
    int eligible=0;
    Foliage tier;
    detail::DenseLevel level;
    Selection(const Scene&,const View&,const Options&);
};

Mesh groundMesh(const Scene&,const Patch&);
PatchData makeGrass(const Scene&,const Patch&,bool field,bool expanded,float fraction,bool contacts,Foliage tier=Foliage::Base);
void verifyGrass();
} // namespace veg
