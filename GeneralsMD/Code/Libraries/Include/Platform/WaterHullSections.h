// Lower-hull contact for detailed boat models that cannot fit the exact visual packet.
#pragma once

#include "Platform/WaterHullModel.h"
#include "Platform/WaterHullVisual.h"

namespace WaterHullSections {
using WaterHullVisual::Point3;
using WaterHullModel::Polygon;

// Join convex waterlines in edge-angle order. Each edge contributes one triangle.
// Unequal vertex counts or different starting vertices cannot twist the sides.
inline bool Join(WaterHullVisual::Builder& mesh,const Polygon& a,float za,const Polygon& b,float zb) {
    auto start=[](const Polygon& poly) {
        unsigned first=0;
        for(unsigned i=1;i<poly.count;++i) {
            const auto p=poly.points[i],q=poly.points[first];
            if(p.y<q.y || (p.y==q.y && p.x<q.x)) first=i;
        }
        return first;
    };
    auto vertex=[](const Polygon& poly,unsigned i,float z) {
        const auto p=poly.points[i%poly.count];
        return Point3{p.x,p.y,z};
    };
    auto precedes=[](Point3 p,Point3 q,Point3 u,Point3 v) {
        const double ax=q.x-p.x,ay=q.y-p.y,bx=v.x-u.x,by=v.y-u.y;
        const bool lowerA=ay<0 || (ay==0 && ax<0), lowerB=by<0 || (by==0 && bx<0);
        return lowerA==lowerB ? ax*by>=ay*bx : !lowerA;
    };
    unsigned i=start(a),j=start(b);
    const unsigned endA=i+a.count,endB=j+b.count;
    while(i<endA || j<endB) {
        const auto p=vertex(a,i,za),q=vertex(a,i+1,za),u=vertex(b,j,zb),v=vertex(b,j+1,zb);
        if(j==endB || (i<endA && precedes(p,q,u,v))) {
            if(!mesh.AddTriangle(p,q,u)) return false;
            ++i;
        } else {
            if(!mesh.AddTriangle(p,v,u)) return false;
            ++j;
        }
    }
    return true;
}

class Builder {
    struct Face { Point3 p[3]; };
    std::vector<Face> faces;
    WaterHullVisual::Builder exact;
    float bound,low,high;
    bool allowSections,fit=true,valid=true;
    unsigned inspected=0;
public:
    Builder(float extent,bool boat):exact(-extent,extent),bound(extent),low(extent),high(-extent),
        allowSections(boat) {}

    bool AddTriangle(Point3 a,Point3 b,Point3 c) {
        if(!valid || ++inspected>WaterHullVisual::MaxSourceTriangles ||
            !WaterHullVisual::Finite(a) || !WaterHullVisual::Finite(b) || !WaterHullVisual::Finite(c))
            return valid=false;
        if(fit) fit=exact.AddTriangle(a,b,c);
        if(!allowSections) return valid=fit;
        const float lo=(std::min)({a.z,b.z,c.z}),hi=(std::max)({a.z,b.z,c.z});
        if(hi< -bound || lo>bound) return true;
        faces.push_back({{a,b,c}});
        low=(std::min)(low,lo);
        high=(std::max)(high,hi);
        return true;
    }

    bool Finish(WaterHullVisual::Packet& out) const {
        out={};
        if(!valid) return false;
        if(fit) return exact.Finish(out);
        // Re-slice the complete posed mesh. Never use the prefix that happened to
        // fit. Concentrate sections around the mean, where the surface is damped.
        constexpr unsigned sections=5;
        static_assert(sections-2<=WaterHullVisual::MaxSplits);
        static_assert(sections*WaterHullModel::MaxVertices<=WaterHullVisual::MaxVertices);
        static_assert((sections-1)*2*WaterHullModel::MaxVertices<=WaterHullVisual::MaxTriangles);
        const float bottom=(std::max)(low,-bound),top=(std::min)(high,bound);
        if(!(top>bottom)) return false;
        const float planes[sections]={bottom,-bound*.25f,0,bound*.25f,top};
        WaterHullVisual::Builder mesh(-bound,bound);
        Polygon last;
        float lastHeight=0;
        struct Split {float height;unsigned offset;};
        Split splits[sections-2];
        unsigned splitCount=0,triangles=0;
        std::vector<WaterHullModel::Point> hits;
        for(float z:planes) {
            if(z<bottom || z>top || (last.count && z<=lastHeight)) continue;
            hits.clear();
            for(const auto& face:faces) {
                const auto& p=face.p;
                if((p[0].z<z && p[1].z<z && p[2].z<z) ||
                   (p[0].z>z && p[1].z>z && p[2].z>z)) continue;
                auto relative=[z](Point3 v) {return WaterHullModel::Point3{v.x,v.y,v.z-z};};
                if(!WaterHullModel::SliceTriangle(relative(p[0]),relative(p[1]),relative(p[2]),hits)) return false;
            }
            const Polygon line=WaterHullModel::BuildPolygon(hits);
            if(line.count<3) {last={};continue;}
            if(last.count) {
                if(!Join(mesh,last,lastHeight,line,z)) return false;
                if(triangles) splits[splitCount++]={lastHeight,triangles};
                triangles+=last.count+line.count;
            }
            last=line;
            lastHeight=z;
        }
        if(!triangles || !mesh.Finish(out)) return false;
        // If a degenerate face was discarded, fall back to scanning the packet.
        if(out.metadata[1]==float(triangles)) {
            constexpr unsigned start=WaterHullVisual::SplitCount;
            out.data[start][3]=float(splitCount);
            for(unsigned j=0;j<splitCount;++j) {
                out.data[start+1+2*j][3]=splits[j].height;
                out.data[start+2+2*j][3]=float(splits[j].offset);
            }
        }
        return true;
    }
};
}
