#pragma once
#include "VegetationGpu.h"
#include <map>

namespace veg::gpu {
struct FireView {
    Vec eye,forward,right,up;
    float tanX,tanY;
    unsigned x,y,width,height;
    float depthA,depthB; // device depth = A - B / forward distance
    float seconds,wind;
    bool winter;
    bool wall=false;
};

// Visible, non-damaging medium. All storage belongs to the device that draws it.
class FireVolume : private Upload {
public:
    explicit FireVolume(SdlGpuFrame& frame):Upload(frame) {}
    void preparePipelines(const SdlTarget& target,bool winter,bool blue);
    void prepare(const SdlTarget& target,bool winter=false,bool blue=false);
    unsigned draw(const SdlTarget& scene,SDL_GPUTexture* depth,const FireView& view,
                  const std::vector<Emitter>& emitters);
    uint64_t bufferBytes() const {return sources.capacity+volumeBytes;}
    uint64_t targetBytes() const {
        return volumeField?4ull*(Grid*Grid*Layers+lightW*lightH+((lightW+3)/4)*((lightH+3)/4)):0;
    }
private:
    enum Pass { Deposit, Intervals, Integrate, Composite };
    static constexpr unsigned Grid=96,Layers=40;
    Texture lightTarget(unsigned w,unsigned h);
    Program pipeline(const SdlTarget& target,Pass kind,const char* vs,const char* ps,
                     bool winter=false,bool blue=false);
    Stream sources;
    Texture volumeField,volumeLight,volumeNoise,volumeBounds;
    Resource<SDL_GPUSampler> sampler,point;
    Buffer layerIndices;
    Program spans,deposit[2],integrate[2][2];
    std::map<std::pair<unsigned,unsigned>,Program> composites;
    unsigned lightW=0,lightH=0;
    uint64_t volumeBytes=0;
    bool valid=false,previousBlue=false;
};
} // namespace veg::gpu
