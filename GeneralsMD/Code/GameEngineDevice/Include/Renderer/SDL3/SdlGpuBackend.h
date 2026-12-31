// Optional SDL GPU services. No private SDL headers or backend-dependent layouts
// cross this boundary. Device support still has to be checked at runtime.
#pragma once
#include <cstddef>
#include <string>

struct GraphicsAdapters;
struct SDL_GPUDevice;

namespace SdlGpuBackend {
struct Capabilities {
    bool RayQueries = false;
    bool MappedSunShadows = false;
    bool LightShafts = false;
    bool WaterCapture = false;
    bool WaterMaterialProfiles = false;
    bool SceneColourTailByDefault = false;
    bool DeviceLocalMemory = false;
};
extern const Capabilities Features;

SDL_GPUDevice *CreateDevice(bool optionalRayQuery, GraphicsAdapters *adapters, std::string &error);
bool IsDiscrete(SDL_GPUDevice *device);
int DeviceLocalMemoryMiB(SDL_GPUDevice *device);
bool SavePipelineCache(SDL_GPUDevice *device);
bool HardwareSunRequested();
bool HardwareWaterRequested();
bool HardwareWaterPathRequested();
bool RayQueriesSupported(SDL_GPUDevice *device, char *diagnostic = nullptr, std::size_t capacity = 0);
bool ParticleBindingsSupported(SDL_GPUDevice *device);
bool UseOceanCompute(SDL_GPUDevice *device);
bool UseSceneColourTail();
void TraceTargetAlias(unsigned event);
}
