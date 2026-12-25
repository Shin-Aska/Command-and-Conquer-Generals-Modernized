#pragma once
#include "Scene.h"
#include <memory>
class SdlGpuFrame;

namespace veg {
class Interactions;
// Single-field SDL GPU adapter for the production radiation volume.
class FalloutHaze {
    struct Layer;
    std::unique_ptr<Layer> layer;
public:
    FalloutHaze();
    ~FalloutHaze();
    void prepare(SdlGpuFrame&);
    unsigned draw(SdlGpuFrame&,const Interactions&,const View&,bool heat);
    // Finish after the fire volume and before the HUD.
    unsigned refract(const View&);
    void retire();
    uint64_t bytes() const;
};
} // namespace veg
