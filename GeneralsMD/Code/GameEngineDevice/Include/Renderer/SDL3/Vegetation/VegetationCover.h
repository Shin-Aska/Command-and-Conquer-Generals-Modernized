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
             Fern, Fir, Snag, Models };
inline bool isShrub(int model) {return model>=Bush && model<Fern;}
constexpr unsigned ShrubSide=512;
std::vector<Pixel> shrubAtlas();
Mesh shrub(Model type,unsigned& body);
Mesh fern();
unsigned shrubIndices(unsigned body,unsigned count,float span);

// Shape zero is a field tuft. Blade shapes have a nonzero style in bits 0..2.
constexpr unsigned coverShape(Model m) { return (unsigned(m-Bush)+1u)<<3; }
constexpr bool isCover(unsigned shape) { return shape && (shape&7)==0; }
constexpr Model coverModel(unsigned shape) { return Model(Bush+(shape>>3)-1); }
static_assert(coverShape(Fern)<Shapes);
} // namespace artwork
} // namespace veg
