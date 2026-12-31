#pragma once
// Procedural vegetation shared by the SDL scene and the standalone preview.
#include "Vegetation/VegetationTypes.h"

namespace veg {
// Same stride as the game's VertexFormatXYZNDUV1. The field and terrain also use this layout.
struct Vertex {
    Vec position,attrib;
    Pixel tint;
    float u,v;
};
static_assert(sizeof(Vertex)==36);
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;
    void quad(bool flip);
};
inline void Mesh::quad(bool flip) {
    const uint16_t i=uint16_t(vertices.size()-4);
    for (int j:{0,1,flip?3:2,flip?1:0,2,3}) indices.push_back(uint16_t(i+j));
}

namespace artwork {
// The small shrubs use the shared 1.2.1 leaf generator and foliage atlas.
// All geometry is generated once and instanced across the map.
enum Model { Dogwood, Maple, Palm, Pine, Crawler, Depot, TankHull, Turret, Missile,
             Bush, BushBroad, BushBerry, BushLow, Lilac, LilacTall, Brush, BrushLow, BrushTall,
             SeaOats, FanPalm, Winterberry, LowJuniper, FrostedJuniper, Sagebrush, Bunchgrass,
             SpreadingShrub, WildRose, AlpineJuniper, Heather, Hawthorn, Wheat, Cattails,
             DatePalm, Reeds, CopperFern, GoldenBracken,
             // Each trio has two forms per species. See the planting palettes.
             SeaGrape, ScrewPine, BeachMorningGlory,
             WinterHeath, TawnySedge, RedTwigDogwood,
             WindBentPine, DwarfBirch, Cottongrass,
             Yucca, ThornAcacia, PricklyPear,
             Hazel, Clover, BlueLupine,
             MugoPine, Houseleek, BlueGentian,
             Blackberry, Thistle, FieldPoppy,
             ElephantEars, RoyalFern, Pickerelweed,
             Tamarisk, Papyrus, Oleander,
             LowbushBlueberry, VirginiaCreeper, Mushrooms,
             Fern, Fir, Snag, Models };
inline bool isShrub(int model) {return model>=Bush && model<Fern;}
constexpr unsigned ShrubSide=512;
// Unit-space extents of the regional meshes, with clearance for wind and bending.
constexpr float CrownHeight=2.75f,CrownRadius=2.25f;
std::vector<Pixel> shrubAtlas();
// Slide a single draw across fine, shared and coarse index runs. Each step
// replaces a few more complete leaves or florets without moving any roots.
struct CoverDetail {
    struct Range { unsigned first=0,count=0; };
    static constexpr unsigned Steps=32;
    std::array<Range,Steps+1> ranges{};
    Range select(float span) const {
        const float fraction=art::smooth((span-315.f)/195.f);
        return ranges[unsigned(fraction*Steps+.5f)];
    }
};
Mesh shrub(Model type,unsigned& body,bool alternate=false,CoverDetail* detail=nullptr);
Mesh fern();
unsigned shrubIndices(unsigned body,unsigned count,float span);

// Shape zero is the field tuft. Blade styles occupy 1..5 in the low three bits.
// Use the two reserved styles 0 and 7 for distinct, map-independent mesh keys.
// Both forms fit in the existing nine bits of a Plant, including the wind flags.
constexpr unsigned coverShape(Model m,bool alternate=false) {
    return ((unsigned(m-Bush)+1u)<<3) | (alternate?7u:0u);
}
constexpr bool alternateForm(unsigned shape) { return (shape&7)==7; }
constexpr bool isCover(unsigned shape) { return shape>=8 && (!(shape&7) || alternateForm(shape)); }
constexpr Model coverModel(unsigned shape) { return Model(Bush+(shape>>3)-1); }
static_assert(fp::DRY_GRASS<7 && coverShape(Fern,true)<Shapes);
} // namespace artwork
} // namespace veg
