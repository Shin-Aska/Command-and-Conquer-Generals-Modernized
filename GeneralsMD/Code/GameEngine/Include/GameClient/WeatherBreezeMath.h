// Render-only breeze timing. No random draws, game state or phase resets.
#pragma once
#include <cmath>

namespace WeatherBreezeMath {
// A max(script, weather) floor hides nearly every snow gust. Combine the
// two amplitudes without making a strong scripted wind twice as strong.
inline float windAngle(float script, float weather)
{
    if (weather<=0.f) return script;
    if (script<=0.f) return weather;
    return std::sqrt(script*script+weather*weather);
}

struct VegetationWind {
    float rate=1.f;
    float storm=0.f;
    // A sustained light wind can accumulate hours of offset. Keep the
    // small per-frame changes precise until the final shader sample.
    double leafOffset=0.0;
    unsigned lastFrame=0;

    // Rain can be dry while its weather clock and gusts continue. Use the
    // same fade for the bend direction and the speed of all vegetation.
    void update(float gust, float envelope, unsigned frame, float secondsPerFrame)
    {
        if (!(envelope>0.f && gust>0.f)) {
            *this=VegetationWind{};
            return;
        }
        rate=1.f+(gust-1.f)*envelope;
        // Keep the original leaf clock. Integrate only its change of speed,
        // once per advancing frame, even when the scene has several passes.
        if (frame<lastFrame) leafOffset=0.f;
        if (storm>0.f && frame>lastFrame) {
            // A seek or stalled frame has only one new wind sample. Limit
            // its contribution just as the particle motion limits its step.
            const float dt=float(frame-lastFrame)*secondsPerFrame;
            leafOffset+=(rate-1.f)*(dt>.1f ? .1f : dt);
        }
        if (envelope<storm) leafOffset*=envelope/storm;
        lastFrame=frame;
        storm=envelope;
    }
};

inline int period(int scriptPeriod, int stormPeriod, float envelope)
{
    if (!(envelope>0.0f)) return scriptPeriod;
    const int wet=scriptPeriod<stormPeriod ? scriptPeriod : stormPeriod;
    if (envelope>=1.0f) return wet;
    return int(scriptPeriod+(wet-scriptPeriod)*envelope+0.5f);
}
inline float step(float cachedStep, int cachedPeriod, int desiredPeriod)
{
    // Preserve legacy/off arithmetic exactly; never repeatedly rescale the cached random step.
    if (cachedPeriod<=0 || desiredPeriod<=0) return 0.0f;
    if (cachedPeriod==desiredPeriod) return cachedStep;
    const float ratio=float(cachedPeriod)/float(desiredPeriod);
    return cachedStep*ratio;
}
// A restored frame can render before the first wind sample. A zero period
// must never be cached, even when the next valid sample has the same version.
inline bool needsSwayTable(int cachedPeriod, int cachedVersion, int period, int version)
{
    return period>0 && (cachedPeriod<=0 || cachedVersion!=version);
}
inline float advanceSway(float phase, float increment, int entries)
{
    // The last entry is the interpolation endpoint, never a left sample.
    const float end=float(entries-1);
    const float next=phase+increment;
    if (entries<2 || !std::isfinite(next) || next<0.f) return 0.f;
    return next<end ? next : std::fmod(next,end);
}
}
