// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace WaterRiverFlow {
// Match drawRiverWater: each row advances V by mean bank length / end width.
// Starting at the incoming phase keeps shared vertices identical at a join.
template<class Polygon>
float EndPhase(const Polygon &p)
{
    const int n = int(p.points.size()), start = p.riverStart;
    auto distance = [](const auto &a, const auto &b) {
        const float x = float(a.x) - b.x, y = float(a.y) - b.y, z = float(a.z) - b.z;
        return std::sqrt(x*x + y*y + z*z);
    };
    float along = p.riverAlong;
    for (int row = 1; row < n/2; ++row) {
        const int a = (start + 1 + row) % n, b = (start + n - row) % n;
        const float length = 0.5f * (distance(p.points[(a+n-1)%n], p.points[a]) +
                                      distance(p.points[(b+1)%n], p.points[b]));
        along += length / (std::max)(distance(p.points[a], p.points[b]), 1.0f);
    }
    return along;
}

// WorldBuilder stores the upstream bank pair at riverStart. Follow connected
// pairs even when the map lists the downstream pieces first. A reversed pair
// or a different water level is a different boundary.
template<class Polygon>
void Link(std::vector<Polygon> &polygons)
{
    using Banks = std::array<int,6>;
    auto banks = [](const Polygon &p, int row) -> Banks {
        const int n = int(p.points.size());
        const auto &a = p.points[(p.riverStart + 1 + row) % n];
        const auto &b = p.points[(p.riverStart + n - row) % n];
        return {a.x,a.y,a.z,b.x,b.y,b.z};
    };
    std::map<Banks,size_t> ends;
    std::vector<size_t> rivers;
    for (size_t i=0; i<polygons.size(); ++i) {
        auto &p = polygons[i];
        p.riverAlong = 0;
        const int n = int(p.points.size());
        if (!p.river || n<4 || p.riverStart<0 || p.riverStart>=n-1) continue;
        ends.emplace(banks(p,n/2-1), i);
        rivers.push_back(i);
    }
    std::vector<std::vector<size_t>> next(polygons.size());
    std::vector<size_t> pending;
    for (size_t i : rivers) {
        const auto upstream = ends.find(banks(polygons[i],0));
        if (upstream == ends.end()) pending.push_back(i);
        else next[upstream->second].push_back(i);
    }
    // Only chains with a source propagate. Closed loops retain local phases.
    while (!pending.empty()) {
        const size_t i = pending.back();
        pending.pop_back();
        if (next[i].empty()) continue;
        const float phase = EndPhase(polygons[i]);
        for (size_t j : next[i]) {
            polygons[j].riverAlong = phase;
            pending.push_back(j);
        }
    }
}
} // namespace WaterRiverFlow
