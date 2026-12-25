// Render-only breeze timing. No random draws, game state or phase resets.
#pragma once
#include <cmath>

namespace WeatherBreezeMath {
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
