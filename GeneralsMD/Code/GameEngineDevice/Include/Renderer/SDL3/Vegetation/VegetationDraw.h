#pragma once
#include "VegetationEvents.h"
namespace HazardCloud { struct Camera; }

class IDirect3DDevice9;
class IDirect3DBaseTexture9;

namespace veg {
struct Batch {
    const Plant* plants;
    unsigned slot,count;
    uint64_t revision;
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
    float sun[3]{}, sunlight=0, spread=0, cutoff=0, lean=0;
    IDirect3DBaseTexture9 *fog=nullptr,*tufts=nullptr;
    const Surface *surface=nullptr;
    const Marks *marks=nullptr;
    float span=0,bendMix=1;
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
