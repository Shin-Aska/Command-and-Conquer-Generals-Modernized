#pragma once
#include "VegetationCover.h"
#include <string_view>

namespace veg::planting {
enum class Biome { Coast, Winter, Snow, Desert, Grassland, Alpine, Farmland, Wetland, Oasis, Autumn };
constexpr bool warm(Biome b) {
    return b==Biome::Coast || b==Biome::Wetland || b==Biome::Oasis || b==Biome::Desert;
}
constexpr bool winter(Biome b) { return b==Biome::Snow || b==Biome::Winter; }

// Count the painted area inside the playable border, not the number of different
// textures in the map. Water alone does not turn a lake in the snow into a swamp.
struct Landscape {
    unsigned area=0, snow=0, woods=0, sand=0, green=0, marsh=0, water=0, grain=0, autumn=0;
    void paint(const char* name,fp::BladeStyle style,unsigned cells);
    Biome classify() const;
};

struct Planting {
    artwork::Model model;
    float size;
    bool alternate=false;
};

// A map can art-direct the species at an existing shrub or fern root. Roads,
// buildings, destroyed plants and the source placement rules still own visibility.
class Plan {
    struct Entry {
        unsigned key;
        Planting plant;
        bool operator<(const Entry& other) const { return key<other.key; }
    };
    std::vector<Entry> entries;
    int width=0;
public:
    Biome biome=Biome::Grassland;
    bool read(std::string_view text,std::string_view map,int w,int h,int border);
    const char* name() const;
    bool authored() const { return !entries.empty(); }
    Planting choose(const fp::ShrubSite& site,const unsigned char* cell,fp::BladeStyle style,
                    bool fern,const fp::Tuft& tuft,int waterDistanceSquared,bool field) const;
};

bool frost(Biome biome,artwork::Model model,bool snow,unsigned light);
float grassHeight(Biome biome,fp::BladeStyle style,bool field,float swath);
void grassColour(Biome biome,fp::BladeStyle style,bool field,float swath,
                 Vec local,Vec& root,Vec& tip,float& flowers);
} // namespace veg::planting
