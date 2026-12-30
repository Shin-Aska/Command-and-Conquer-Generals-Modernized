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

// Only dry ground and snow get new patches. The usual surface, building and
// shrub exclusions still apply when the patch is turned into visible stems.
bool dormantCell(Biome biome,int x,int y,const unsigned char* cell,bool wet);
struct DormantPatch {
    float u=0, v=0, radius=0, scale=0;
    static DormantPatch at(Biome biome,int x,int y);
    float density(float x,float y,bool field) const;
};

// Pair a subset of the ranked sites with a second, independently jittered
// site. Both still sample their own terrain paint and clearance.
inline bool fineCompanion(Biome biome,const detail::Site& site) {
    return (biome==Biome::Grassland || biome==Biome::Alpine) &&
           art::randomAt(site.x,site.y,415)<.18f;
}
inline detail::Site companion(detail::Site site) {
    site.x+=24157;
    site.y+=12707;
    site.u=art::randomAt(site.x,site.y,410);
    site.v=art::randomAt(site.x,site.y,411);
    return site;
}

// Numeric values are shared with the instanced blade shader. The underlying
// BladeStyle still determines the index list and the presence of petals.
enum class GrassForm : unsigned { Original, Meadow, Fine, Seed, Bloom, Dormant, Crop };
struct GrassSite {
    float x,y,windX,windY;
    float patch,canopy,edge,dormantScale;
    bool field,extra;
};
struct Grass {
    fp::BladeStyle style;
    float height;
    Vec root,tip;
    float flowers,sway;
    GrassForm form=GrassForm::Original;
    float stretch=0;

    void vary(Biome biome,const detail::Site& seed,const GrassSite& site,Vec ground);
    unsigned bladeFlags(const detail::Site& seed,bool heads) const;
    int tuftRow(const detail::Site& seed,int& variant) const;
};
} // namespace veg::planting
