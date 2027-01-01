// Distributed under the repository's GPL-3.0 terms; see LICENSE.md.
#pragma once

// Render-side SDL water preferences shared by pipeline preload and water draws.
namespace WaterPerformanceSettings {
enum Refraction { Full = 0, Simple = 1, Off = 2 };
struct Configuration {
    bool sceneReflections = true;
    unsigned shadingDivisor = 1; // per axis, independent of wave simulation and reflection detail
    unsigned requestedFftResolution = 256;
    unsigned activeFftResolution = requestedFftResolution; // an FFT draw publishes the actual ocean size
    Refraction refraction = Full;
    bool sceneColourRequired = true; // SceneColourRequired() for the effective reflection mode
    int reflectionDetail = 1; // scene reflection detail; 0 Low, 1 High
};
inline Configuration &Applied() {
    static Configuration configuration;
    return configuration;
}
// Water samples scene colour for refraction and for screen-space reflection (c95.w=1).
// Path-traced and planar reflections read their own captures.
inline bool SceneColourRequired(Refraction refraction, bool screenSpaceReflection) {
    return refraction != Off || screenSpaceReflection;
}
inline void Apply(bool reflections, int waveDetail, int refraction, int reflectionDetail = 1, int shadingResolution = 0) {
    Configuration &configuration = Applied();
    configuration.sceneReflections = reflections;
    configuration.shadingDivisor = shadingResolution == 1 ? 2 : shadingResolution == 2 ? 4 : 1;
    const unsigned resolution = waveDetail == 0 ? 64 : waveDetail == 1 ? 128 : 256;
    // Flood grids and spillways can draw before any FFT ocean exists. Start
    // with the preloaded shader size, then keep any fallback across frames.
    if (configuration.requestedFftResolution != resolution) {
        configuration.requestedFftResolution = resolution;
        configuration.activeFftResolution = resolution;
    }
    configuration.refraction = refraction == Simple ? Simple : refraction == Off ? Off : Full;
    configuration.reflectionDetail = reflectionDetail == 0 ? 0 : 1;
}
}
