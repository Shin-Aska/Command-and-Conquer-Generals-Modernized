// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

// A ford is an active, invisible bridge at water level. Ordinary shallow banks
// and the water under a visible bridge must never advertise a route.
namespace WaterFord {
inline bool InvisibleBridge(std::string_view name)
{
    constexpr std::string_view prefix = "InvisibleBridge";
    if (name.substr(0, prefix.size()) != prefix) return false;
    name.remove_prefix(prefix.size());
    if (name.empty()) return true;
    // Enhanced supplies InvisibleBridge1x through InvisibleBridge12x.
    return (name.size() == 2 && name[0] >= '1' && name[0] <= '9' && name[1] == 'x') ||
           name == "10x" || name == "11x" || name == "12x";
}

inline int PlaneSize(std::string_view digits)
{
    if (digits.empty() || digits.size() > 4 || digits.front() == '0') return 0;
    int size = 0;
    for (char c : digits) {
        if (c < '0' || c > '9') return 0;
        size = size * 10 + (c - '0');
    }
    switch (size) {
        case 256: case 512: case 768: case 1024: case 2048: case 4096: case 6144: case 8192: return size;
        default: return 0;
    }
}

// These inert templates cover whole lakes and rivers. Neither the reflection
// plane nor its paired collision volume is a physical obstacle to waves.
inline bool EnhancedWaterHelper(std::string_view name)
{
    if (name.substr(0, 8) == "WaterBox") return PlaneSize(name.substr(8)) != 0;
    if (name.substr(0, 10) != "WaterPlane") return false;
    name.remove_prefix(10);
    const auto suffix = name.find('_');
    if (suffix != name.npos) {
        const auto sky = name.substr(suffix);
        if (sky != "_Sunset" && sky != "_Overcast" && sky != "_DarkOvercast" && sky != "_StarFields") return false;
    }
    return PlaneSize(name.substr(0, suffix)) != 0;
}

// Enhanced's reflection planes use a separate WTR model for each size and sky.
// Do not mistake the paired, model-less WaterBox collision volume for a surface.
inline int ReflectionSize(std::string_view model)
{
    if (model.substr(0, 3) != "WTR") return 0;
    model.remove_prefix(3);
    const auto suffix = model.find('_');
    if (suffix != model.npos) {
        const auto sky = model.substr(suffix);
        if (sky != "_M" && sky != "_CN" && sky != "_OV" && sky != "_DOV" && sky != "_SS" && sky != "_SF")
            return 0;
        model = model.substr(0, suffix);
    }
    return PlaneSize(model);
}

struct Deck {
    float x, y, z, endZ, ux, uy, length, width;

    float centerX() const { return x + .5f * (ux * length + uy * width); }
    float centerY() const { return y + .5f * (uy * length - ux * width); }

    bool operator==(const Deck &other) const {
        return x == other.x && y == other.y && z == other.z && endZ == other.endZ &&
            ux == other.ux && uy == other.uy && length == other.length && width == other.width;
    }
};

// Use the actual corners. Some bridge meshes are asymmetric about the line
// drawn in WorldBuilder. Only flat water uses the deck to orient ripples.
template<class Point>
inline bool MakeDeck(const Point &fromLeft, const Point &fromRight, const Point &toLeft, Deck &out)
{
    const float dx = toLeft.x - fromLeft.x, dy = toLeft.y - fromLeft.y;
    const float length = std::hypot(dx, dy);
    if (!std::isfinite(length) || length < 1.f || !std::isfinite(fromLeft.z) || !std::isfinite(toLeft.z))
        return false;
    const float ux = dx / length, uy = dy / length;
    const float width = (fromRight.x - fromLeft.x) * uy - (fromRight.y - fromLeft.y) * ux;
    if (!std::isfinite(width) || width < 1.f) return false;
    out = {fromLeft.x, fromLeft.y, fromLeft.z, toLeft.z, ux, uy, length, width};
    return true;
}

// The height sampler always reads level zero. Level one stores the deck's
// cross axis, elevation in terrain units and coverage for the pixel shader.
// Stamp only the bounding rectangles. An uncovered texel is all zeros.
inline void Rasterize(const std::vector<Deck> &decks, int side, float spacing, float border,
    float heightScale, std::vector<uint32_t> &field)
{
    field.clear();
    if (decks.empty() || side <= 0 || spacing <= 0 || heightScale <= 0) return;
    field.resize(size_t(side) * side);
    for (const Deck &d : decks) {
        const float cx = d.centerX(), cy = d.centerY();
        const float rx = .5f * (std::abs(d.ux) * d.length + std::abs(d.uy) * d.width);
        const float ry = .5f * (std::abs(d.uy) * d.length + std::abs(d.ux) * d.width);
        auto cell = [&](float v) { return int(std::clamp((v + border) / spacing, 0.f, float(side - 1))); };
        const int x0 = cell(cx - rx), x1 = cell(cx + rx), y0 = cell(cy - ry), y1 = cell(cy + ry);
        const uint32_t direction = (uint32_t(128.5f + 127.f * d.uy) << 16) |
                                   (uint32_t(128.5f - 127.f * d.ux) << 8);
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const float px = (x + .5f) * spacing - border - d.x;
            const float py = (y + .5f) * spacing - border - d.y;
            const float along = px * d.ux + py * d.uy, across = px * d.uy - py * d.ux;
            if (along < 0 || along > d.length || across < 0 || across > d.width) continue;
            const float z = d.z + (d.endZ - d.z) * (along / d.length);
            field[size_t(y) * side + x] = 0xff000000u | direction |
                uint32_t(std::clamp(z / heightScale + .5f, 0.f, 255.f));
        }
    }
}
} // namespace WaterFord
