// Distributed under the repository's GPL-3.0 terms; see LICENSE.md.
#pragma once

// Percent of each scene dimension. Window size and UI coordinates stay in output pixels.
namespace RenderScale {
constexpr int Minimum = 50;
constexpr int Native = 100;
constexpr int Step = 5;

inline int Normalize(int percent)
{
    if (percent <= Minimum) return Minimum;
    if (percent >= Native) return Native;
    return ((percent + Step / 2) / Step) * Step;
}

inline unsigned Dimension(unsigned output, int percent)
{
    // Round once, including odd window sizes. Both the Display page and GPU use this size.
    return unsigned((static_cast<unsigned long long>(output) * Normalize(percent) + 50) / 100);
}
}
