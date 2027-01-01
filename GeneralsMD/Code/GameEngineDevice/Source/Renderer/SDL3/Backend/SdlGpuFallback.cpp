// Stock SDL and Metal retain ordinary draws and software water reflections.
#include "SdlGpuBackend.h"
#include "SdlDeviceProperties.h"
#include "SdlGpuFrame.h"
#include "SdlHardwareSunShadow.h"
#include "SdlWaterRayFilter.h"
#include "SdlWaterPathResources.h"
#include <SDL3/SDL.h>
#include <cstdio>

namespace SdlGpuBackend {
const Capabilities Features{};

SDL_GPUDevice *CreateWithProperties(SDL_PropertiesID props, GraphicsAdapters *)
{
    return SDL_CreateGPUDeviceWithProperties(props);
}
bool IsDiscrete(SDL_GPUDevice *) { return false; }
int DeviceLocalMemoryMiB(SDL_GPUDevice *) { return 0; }
bool SavePipelineCache(SDL_GPUDevice *) { return false; }
bool ParticleBindingsSupported(SDL_GPUDevice *) { return false; }
bool UseOceanCompute(SDL_GPUDevice *) { return false; }
void TraceTargetAlias(unsigned) {}
bool RayQueriesSupported(SDL_GPUDevice *, char *diagnostic, std::size_t capacity)
{
    if (diagnostic && capacity) SDL_strlcpy(diagnostic, "SDL GPU ray queries unavailable in this build", capacity);
    return false;
}
}

void SdlGpuFrame::Enable_Water_Gpu_Timing()
{
    if (TriedWaterGpuTiming) return;
    TriedWaterGpuTiming = true;
    std::fprintf(stderr, "Modern water GPU timestamps: unavailable on this device\n");
}
void SdlGpuFrame::Release_Water_Timestamps() {}
void SdlGpuFrame::Reset_Water_Timestamps(SDL_GPUCommandBuffer *) {}
unsigned SdlGpuFrame::Begin_Water_Timestamps(SDL_GPUCommandBuffer *, SdlWaterGpuTiming::Pass)
{
    return NoWaterTimestamp;
}
void SdlGpuFrame::End_Water_Timestamps(SDL_GPUCommandBuffer *, unsigned) {}
void SdlGpuFrame::Collect_Water_Timestamps(SDL_GPUCommandBuffer *, bool) {}

bool SdlWaterRayFilterSupported(SDL_GPUDevice *) { return false; }

bool SdlPrewarmWaterRayFilter(SDL_GPUDevice *) { return true; }

bool SdlPrepareWaterRayFilter(SdlGpuFrame &, const SdlTarget &,
    SDL_GPUTexture *, uint64_t, const SdlWaterPixelConstants &, uint32_t addresses[4])
{
    SDL_memset(addresses, 0, 4 * sizeof(*addresses));
    return false;
}

void SdlValidateWaterRayFilter(SdlGpuFrame &, const SdlTarget &, SDL_GPUTexture *, uint64_t,
    const SdlWaterPixelConstants &, uint32_t addresses[4])
{
    SDL_memset(addresses, 0, 4 * sizeof(*addresses));
}

SdlHardwareSunShadow *SdlHardwareSunShadow::Create(SdlGpuFrame &, const float *, uint32_t,
    const uint32_t *, uint32_t, std::string &error, const std::vector<uint32_t> &,
    const std::vector<uint32_t> &)
{
    error="SDL GPU ray queries unavailable in this build"; return nullptr;
}
SdlHardwareSunShadow::~SdlHardwareSunShadow() = default;
bool SdlHardwareSunShadow::UpdateGeometry(const float *, uint32_t, const uint32_t *, uint32_t,
    std::string &, const std::vector<uint32_t> &, const std::vector<uint32_t> &) { return false; }
bool SdlHardwareSunShadow::Render(const SdlTarget &, const float *, const float *, float, float, std::string &error)
{
    error="SDL GPU ray queries unavailable in this build"; return false;
}
bool SdlHardwareSunShadow::ReadyFor(const SdlTarget &) const { return false; }
bool SdlHardwareSunShadow::RenderSunDepth(const SdlTarget &, const float *, std::string &) { return false; }
bool SdlHardwareSunShadow::MergeSunDepth(const SdlTarget &, std::string &, bool) { return false; }
bool SdlHardwareSunShadow::PrepareComposite(const SdlTarget &, std::string &) { return false; }
bool SdlHardwareSunShadow::RenderResolved(const SdlTarget &, SDL_GPUTexture *, const float *, const float *,
    float, float, std::string &) { return false; }
bool SdlHardwareSunShadow::Composite(const SdlTarget &, float, std::string &, const int32_t *) { return false; }

bool SdlGpuFrame::PathResources::RetireHardware(SDL_GPUDevice *) const { return true; }
void SdlGpuFrame::PathResources::DestroyHardwareScenes() {}
bool SdlGpuFrame::PathResources::RetryHardware(SDL_GPUDevice *, bool) { return true; }
SdlGpuFrame::PathResources::SceneResult SdlGpuFrame::PathResources::PrepareHardwareScene(
    SDL_GPUDevice *, bool, uint64_t, bool, std::string &error)
{
    error = "SDL GPU ray queries unavailable in this build";
    return SceneResult::Failed;
}
bool SdlGpuFrame::PathResources::RecordHardware(SDL_GPUCommandBuffer *, bool,
    const WaterPathTracing::Uniforms &, const WaterPathTracing::View &, unsigned) const { return false; }
void SdlGpuFrame::PathResources::AppendHardwareStats(std::ostream &) const {}
