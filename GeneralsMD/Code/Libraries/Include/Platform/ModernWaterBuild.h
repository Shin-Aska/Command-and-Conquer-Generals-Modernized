// Modern water is available on SDL Vulkan and native Direct3D 11.
// Distributed under the repository's GPL-3.0 terms; see LICENSE.md.
#pragma once

#if defined(__linux__) || defined(_WIN32)
#define ZH_MODERN_WATER 1
#else
#define ZH_MODERN_WATER 0
#endif

#if defined(ZH_RENDERER_SDL_VULKAN) || defined(ZH_SDL_GPU_VULKAN) || defined(__linux__)
#define ZH_VULKAN_WATER 1
#else
#define ZH_VULKAN_WATER 0
#endif

namespace ModernWater {

// Whether this run's device draws the Modern water: the SDL GPU device, or Direct3D 11 presenting.
// W3DWater.cpp answers for the game; the tests that link no device take HazardCloudUnsupported.cpp's no.
bool Supported();

// The water surface and its effects follow Original Graphics as soon as Options is accepted.
bool UsesOriginalGraphics();

} // namespace ModernWater
