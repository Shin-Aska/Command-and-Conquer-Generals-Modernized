#pragma once
#include "VegetationEvents.h"
namespace HazardCloud { struct Camera; }

class IDirect3DDevice9;
class IDirect3DBaseTexture9;

namespace veg {
// Game blades and field tufts share a 32-byte Plant. Keep the snow bit in
// base[31] and the ten wind bands in flags[25..28]. The remaining seven
// and three bits hold the cell normal, which is halfway toward vertical.
struct GrassNormal {
    uint32_t bits;

    static GrassNormal encode(float x,float y) {
        // Five bits per axis over +/-1/sqrt(2), with flat ground exactly at 16.
        auto axis=[](float v) {
            return uint32_t(std::clamp(int(v*(15.f*1.41421356f)+16.5f),0,31));
        };
        return {axis(x)|(axis(y)<<5)};
    }
    void pack(Plant& plant) const {
        static_assert(fp::SWAY_TYPES<16);
        plant.base=(plant.base&0x80ffffffu)|((bits&127u)<<24);
        plant.flags=(plant.flags&0x1fffffffu)|((bits>>7)<<29);
    }
};

struct Batch {
    const Plant* plants;
    unsigned slot,count;
    uint64_t revision;
    const GrassFade* fade=nullptr;
};
struct MarkVertex {Vec position;float material;}; // -1 submerged, 0 soil, 1 snow
struct Marks {
    std::vector<MarkVertex> vertices;
    std::vector<uint32_t> indices;
    uint64_t revision=0;
};
struct SceneGrass {
    // Four rows of world-to-clip, as sent to the ordinary W3D grass shader.
    float clip[16]{}, wind[fp::SWAY_TYPES+1][4]{}, shroud[4]{};
    float breeze[4]{}; // prevailing XY direction, phase, intensity
    float storm=0; // blend cover from its local breeze to world-space wind
    static constexpr unsigned LightCount=3;
    Vec ambient{1,1,1}, lightDir[LightCount]{}, diffuse[LightCount]{};
    float sunlight=0, spread=0, cutoff=0, lean=0;
    IDirect3DBaseTexture9 *fog=nullptr,*tufts=nullptr,*bladeAtlas=nullptr;
    IDirect3DBaseTexture9 *flood=nullptr;
    float floodRows[2][4]{};
    const Surface *surface=nullptr;
    const Marks *marks=nullptr;
    float span=0,grassSpan=-1,farField=0,bendMix=1;
    float zones[MaxRadiationZones][4]{};
    int tick=0;
    unsigned tracks=0,scorches=0,blasts=0,toppled=0,singed=0,structures=0;
    unsigned slots=0;
    std::vector<Batch> batches;
};
bool prewarmGrass(IDirect3DDevice9 *device, bool forMaps = false, bool hdr = false);
bool drawGrass(IDirect3DDevice9 *device,const SceneGrass& grass);
bool drawFire(IDirect3DDevice9 *device,const HazardCloud::Camera& camera,
              const std::vector<Emitter>& sources,float seconds,float wind,bool winter,bool wall);
void releaseScene(IDirect3DDevice9 *device);
} // namespace veg
