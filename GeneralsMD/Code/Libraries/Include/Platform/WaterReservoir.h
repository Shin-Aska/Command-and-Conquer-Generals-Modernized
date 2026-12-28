// Distributed under the repository's GPL-3.0 terms. See LICENSE.md.
#pragma once

#include "Platform/WaterBridgeConnections.h"
#include "Platform/WaterCleanShore.h"
#include "Platform/WaterLocalWaveField.h"
#include "Platform/WaterShoreSource.h"
#include "Platform/WaterWaveCage.h"

// A dam can lower a flat reservoir one integral map unit at a time. Prepare
// one possible next elevation using private CPU data. No device, game state,
// settings, simulation steps or foam history are accessed by the worker.
namespace WaterReservoir {
using Polygons = std::vector<WaterOpticalContext::Polygon>;
using Bridges = std::vector<WaterBridgeConnections::Bridge>;

inline bool SingleLevel(const Polygons &polygons, float level) {
    if (polygons.size() != 1 || polygons[0].points.size() < 3 ||
        polygons[0].points.size() > WaterOpticalContext::MaxPoints || !std::isfinite(level)) return false;
    for (const auto &point : polygons[0].points) if (point.z != level) return false;
    return true;
}

inline void WaveSupport(const WaterOpticalContext::Field &field, int width, int height,
    std::vector<uint8_t> &support) {
    support = field.exposure;
    for (int y=0; y<height; ++y)
        for (int x=0; x<width; ++x) {
            const int i=y*width+x;
            if (field.wet[i]) support[i]=255;
            else
                for (int yy=(std::max)(0,y-1); yy<=(std::min)(height-1,y+1); ++yy)
                    for (int xx=(std::max)(0,x-1); xx<=(std::min)(width-1,x+1); ++xx)
                        if (field.wet[yy*width+xx] && !field.exposure[yy*width+xx]) support[i]=255;
        }
}

struct Level {
    // Keep a single in-flight solve bounded, even on an oversized custom map.
    static constexpr size_t CellLimit = 512u*512u;
    int width=0, height=0, border=0;
    float elevation=0;
    Polygons polygons;
    Bridges bridges;
    std::vector<uint8_t> heights;

    WaterOpticalContext::Field optical;
    WaterMediumDepth::Field medium;
    WaterWaveHeading::Vector prevailing{};
    bool source=false;
    WaterLocalWaveField::Field heading;
    std::vector<uint8_t> support;
    WaterWaveCage::Field cage;
    WaterShoreSource::Batch shore;
    WaterShoreHistory::Topology topology;

    bool Matches(int w, int h, int edge, const std::vector<uint8_t> &terrain,
        const Polygons &water, const Bridges &spans) const {
        if (width!=w || height!=h || border!=edge || heights!=terrain ||
            !WaterOpticalContext::SamePolygons(polygons,water) || bridges.size()!=spans.size()) return false;
        for (size_t i=0; i<bridges.size(); ++i) {
            const auto &a=bridges[i], &b=spans[i];
            if (a.from.x!=b.from.x || a.from.y!=b.from.y || a.to.x!=b.to.x ||
                a.to.y!=b.to.y || a.width!=b.width) return false;
        }
        return true;
    }

    bool Build(float spacing, float scale) {
        if (width<2 || height<2 || heights.size()>CellLimit || size_t(width)*height!=heights.size() ||
            !SingleLevel(polygons,elevation) ||
            !WaterOpticalContext::Build(heights.data(),width,height,border,spacing,scale,elevation,polygons,optical))
            return false;
        const auto *wet=optical.wet.data(), *links=optical.links.data();
        {
            WaterBodyAnalysis::Field body;
            if (!WaterBodyAnalysis::Build(wet,links,width,height,border,spacing,body)) return false;
            source=WaterBodyAnalysis::PreferSource(body,WaterBodyAnalysis::SourceKind::None,0,0,
                std::numeric_limits<float>::infinity());
        }
        if (source) {
            WaterWaveHeading::Field sea;
            if (!WaterMediumDepth::Build(heights.data(),wet,optical.shore.data(),width,height,spacing,scale,elevation,medium)
                || !WaterCleanShore::Build(medium,wet,spacing)
                || !WaterWaveHeading::Build(wet,optical.exposure.data(),width,height,border,spacing,sea,nullptr,nullptr,links))
                return false;
            prevailing=sea.prevailing;
        }
        std::vector<WaterBodyAnalysis::VisualConnection> connections;
        WaterBridgeConnections::Build(wet,links,width,height,border,spacing,bridges,connections);
        if (!WaterLocalWaveField::Build(wet,optical.exposure.data(),links,width,height,border,spacing,heading,connections,source))
            return false;
        WaveSupport(optical,width,height,support);
        if (!WaterWaveCage::Build(heights.data(),width,height,border,spacing,scale,elevation,optical,cage,support.data()))
            return false;
        using WaterShoreHistory::BuildResult;
        return shore.Build(heights.data(),width,height,border,spacing,scale,polygons,{{elevation,&optical}})==BuildResult::Ready
            && topology.Build(shore.Grid(),shore.Cells())==BuildResult::Ready;
    }
};
}
