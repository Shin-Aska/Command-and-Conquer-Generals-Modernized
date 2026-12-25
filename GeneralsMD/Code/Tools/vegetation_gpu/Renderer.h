#pragma once
#include "Grass.h"
#include <memory>
#include <stdexcept>

class SdlGpuFrame;

namespace veg {
class Interactions;
struct ReferenceTooLarge : std::runtime_error {
    ReferenceTooLarge():std::runtime_error("CPU comparison exceeds the preview memory budget. Zoom in or increase the pitch.") {}
};

// Resource counts are capacities requested from SDL, excluding driver allocations,
// staging, render targets and pipeline state. The two sides share field and land.
struct Stats {
    uint32_t visible=0,eligible=0,clumps=0,triangles=0,tufts=0,draws=0,bladeDraws=0,bakes=0,waiting=0;
    uint64_t geometry=0,contacts=0,field=0,plantCache=0,uploaded=0,bladeUpload=0;
    uint32_t instanceBytes=0,edits=0,replacements=0,scratchBytes=0,workers=0;
    uint32_t visibleTrees=0,falling=0,burning=0,fires=0,vehicles=0,buildings=0,bursts=0,sprites=0;
    uint32_t effectDraws=0,pages=0,maskUpload=0,objectUpload=0;
    uint32_t hotZones=0;
    int tick=0,probeHp=-1;
    unsigned contactDamage=0,scorchedTrees=0;
    unsigned radiationDamage=0,groundFires=0;
    int falloutLeft=0;
    uint64_t hazeBytes=0;
    unsigned shrubs=0,flowers=0,ferns=0,edgeTrees=0,scrub=0;
    bool spraying=false,exposed=false;
    float probeX=-1,probeY=-1;
    uint64_t effectBytes=0,maskCacheBytes=0,fireTargetBytes=0;
    float coverage=0;
    uint64_t grassBytes() const {return geometry+contacts+field;}
};

class Renderer {
public:
    Renderer(SdlGpuFrame&,const Scene&,unsigned workers=0);
    ~Renderer();
    Renderer(const Renderer&)=delete;
    Renderer& operator=(const Renderer&)=delete;
    // Submit each frame via Flush, Present or Read_Back before the next render.
    // With Split, returns the right side. No HUD work is included in these statistics.
    Stats render(const Camera&,const Options&,int width,int height,float time,const Interactions* world=nullptr);
    const Stats& left() const;
    void prepareFallout();
    void prepareFire(); // Warm shaders and noise before the interactive clock starts.
    void verifyInstances(); // blocking, only for --verify
    void overlay(const Mesh&);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace veg
