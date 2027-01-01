/* Private Generals Modernized extension for the SDL Vulkan backend. */
#ifndef GM_SDL_GPU_VULKAN_PARTICLES_H
#define GM_SDL_GPU_VULKAN_PARTICLES_H
#include <SDL3/SDL.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Valid only within the render pass of the original indexed draw. */
typedef struct GM_SDLParticleBindings {
    SDL_GPUCommandBuffer *command;
    SDL_GPUGraphicsPipeline *pipeline;
    Uint64 sets[4];
    Uint32 offsets[2];
} GM_SDLParticleBindings;

bool GM_SDLCaptureParticleBindings(SDL_GPUCommandBuffer *command, GM_SDLParticleBindings *bindings);
bool GM_SDLDrawParticleRange(SDL_GPUCommandBuffer *command, const GM_SDLParticleBindings *bindings,
    Uint32 first, Uint32 count);

#ifdef __cplusplus
}
#endif
#endif
