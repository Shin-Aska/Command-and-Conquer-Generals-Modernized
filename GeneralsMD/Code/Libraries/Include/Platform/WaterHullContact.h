/* Current-mesh contact footprint within reachable crests. Never gameplay/collision geometry. */
#pragma once
#include "Platform/WaterHullModel.h"
#include "Platform/WaterFftGeometry.h"

namespace WaterHullContact {
// Foam need not use the whole theoretical crest envelope. Keep its contour close to the
// visible lower hull while respecting the same floor clearance and displacement bound.
constexpr float ContactCrestCap=3.0f;
constexpr float MaxHoverHeight=6.f;

// Keep the water plane fixed while any part of a long hull is afloat.
// The deepest wet sample limits draft independently of shore wave damping.
struct HullSupport {
    float level,depth;
    void consider(float origin,float water,float sampleDepth) {
        if(!(sampleDepth>depth) || !std::isfinite(sampleDepth) ||
            !(origin>=water && origin-water<=MaxHoverHeight)) return;
        if(depth>0 && water!=level) return;
        level=water;
        depth=sampleDepth;
    }
};

// A landing craft rides on an air cushion above water.
// Project the rendered skirt down onto the surface while it is in hover
// range. Never move the model, open ramp or passengers to make contact.
inline bool SkirtPlane(float origin,float level,float &plane) {
    if(!std::isfinite(origin) || !std::isfinite(level) || origin-level>MaxHoverHeight || origin<level-1.0f) return false;
    plane=(std::max)(level,origin);
    return true;
}
inline float ReachableCrest(float terrainDepth,float terrainAttenuation=1.0f) {
    return (std::min)(ContactCrestCap,WaterFftGeometry::MaxVerticalDisplacement*
        WaterFftGeometry::SafeDamping(terrainAttenuation,terrainDepth));
}

// A rocking boat can skim the mean plane with just a corner of its keel, or
// miss it altogether. The same pose still has a substantial contour within
// reach of a crest. Keep that vessel on the modern path through the entire
// roll, without admitting a passing vehicle merely because it is above water.
inline const WaterHullModel::Polygon *Waterline(const WaterHullModel::Polygon& mean,
    const WaterHullModel::Polygon& contact,bool boat) {
    using WaterHullModel::Point;
    auto span=[](const WaterHullModel::Polygon& polygon) -> Point {
        if(polygon.count<3 || polygon.count>WaterHullModel::MaxVertices) return {};
        Point low=polygon.points[0],high=low;
        for(unsigned i=0;i<polygon.count;++i) {
            const Point p=polygon.points[i];
            if(!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
            low.x=(std::min)(low.x,p.x);low.y=(std::min)(low.y,p.y);
            high.x=(std::max)(high.x,p.x);high.y=(std::max)(high.y,p.y);
        }
        return {high.x-low.x,high.y-low.y};
    };
    const Point slice=span(mean);
    const bool usable=slice.x>=2 && slice.y>=1;
    if(boat) {
        const Point reach=span(contact);
        if(reach.x>=2 && reach.y>=1 && (!usable || slice.x<reach.x*.75f || slice.y<reach.y*.5f))
            return &contact;
    }
    return usable ? &mean : nullptr;
}

// Inputs use the current displayed vessel frame, with Z relative to mean water. Clip
// the actual triangle to the reachable slab before XY projection. Vertices inside the
// slab matter: only slicing its two endpoint planes would miss protrusions between them.
// The caller retains the independent mean-water contour for damping and wave deformation.
inline bool ProjectTriangle(WaterHullModel::Point3 a,WaterHullModel::Point3 b,
    WaterHullModel::Point3 c,float crestRise,std::vector<WaterHullModel::Point>& points) {
    using WaterHullModel::Point3;
    if(!std::isfinite(crestRise)||crestRise<0||crestRise>ContactCrestCap) return false;
    Point3 input[8]={a,b,c},output[8];unsigned count=3;
    for(unsigned i=0;i<count;++i)
        if(!std::isfinite(input[i].x)||!std::isfinite(input[i].y)||!std::isfinite(input[i].z)) return false;
    for(unsigned plane=0;plane<2 && count;++plane) {
        unsigned clipped=0;
        for(unsigned i=0;i<count;++i) {
            const Point3 u=input[i],v=input[(i+1)%count];
            const double du=plane?double(crestRise)-u.z:u.z,dv=plane?double(crestRise)-v.z:v.z;
            if(du>=0) {
                if(clipped==8) return false;
                output[clipped++]=u;
            }
            if((du<0 && dv>0)||(du>0 && dv<0)) {
                if(clipped==8) return false;
                const double t=du/(du-dv);
                output[clipped++]={float(u.x+(double(v.x)-u.x)*t),float(u.y+(double(v.y)-u.y)*t),
                    plane?crestRise:0.0f};
            }
        }
        count=clipped;
        for(unsigned i=0;i<count;++i) input[i]=output[i];
    }
    if(points.size()>WaterHullModel::MaxSlicePoints || count>WaterHullModel::MaxSlicePoints-points.size()) return false;
    for(unsigned i=0;i<count;++i) points.push_back({input[i].x,input[i].y});
    return true;
}
}
