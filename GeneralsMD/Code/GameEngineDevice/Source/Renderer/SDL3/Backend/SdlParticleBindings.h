#pragma once
#include "SdlGpuBackend.h"
#include <cstdint>

struct SDL_GPUCommandBuffer;

// Keep the per-draw path inline. Backends without binding reuse need neither
// a table on the stack nor a call through a function pointer on each particle.
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
#include "SDL_gpu_vulkan_particles.h"

namespace SdlGpuBackend {
class ParticleBindings {
public:
    ParticleBindings(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands)
        : Commands(ParticleBindingsSupported(device) ? commands : nullptr) {}

    // Even a depth replay must start with an ordinary draw in the new pass.
    void BeginPass() { ++Pass; }

    bool Draw(uint32_t source, uint32_t first, uint32_t count) const
    {
        const Entry &entry = Entries[source % Capacity];
        return Commands && entry.Pass == Pass && entry.Source == source &&
            GM_SDLDrawParticleRange(Commands, &entry.Bindings, first, count);
    }

    void Capture(uint32_t source)
    {
        Entry &entry = Entries[source % Capacity];
        if (Commands && GM_SDLCaptureParticleBindings(Commands, &entry.Bindings)) {
            entry.Source = source;
            entry.Pass = Pass;
        }
    }

private:
    struct Entry {
        uint32_t Source = 0;
        unsigned Pass = 0;
        GM_SDLParticleBindings Bindings;
    };
    static constexpr unsigned Capacity = 64;
    Entry Entries[Capacity];
    unsigned Pass = 0;
    SDL_GPUCommandBuffer *Commands;
};
}
#else
namespace SdlGpuBackend {
class ParticleBindings {
public:
    ParticleBindings(SDL_GPUDevice *, SDL_GPUCommandBuffer *) {}
    void BeginPass() {}
    bool Draw(uint32_t, uint32_t, uint32_t) const { return false; }
    void Capture(uint32_t) {}
};
}
#endif
