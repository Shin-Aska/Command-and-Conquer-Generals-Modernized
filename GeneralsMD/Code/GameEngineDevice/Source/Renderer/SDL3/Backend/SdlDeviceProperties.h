#pragma once
#include <SDL3/SDL_properties.h>

struct GraphicsAdapters;
struct SDL_GPUDevice;

namespace SdlGpuBackend {
// The caller owns the properties. The backend may add adapter discovery and cache settings.
SDL_GPUDevice *CreateWithProperties(SDL_PropertiesID properties, GraphicsAdapters *adapters);
}
