#pragma once

// Rendering only. The wave guide and the heights that it has already raised
// are authoritative. Nothing here is sampled by TerrainLogic or saved as gameplay.
#include "Platform/WaterInteractions.h"
#include <vector>

namespace WaterFlood {
using Flow = WaterInteractions::Breach::Flow;

struct Vec {
    float x=0, y=0;
    Vec operator+(Vec b) const { return {x+b.x,y+b.y}; }
    Vec operator-(Vec b) const { return {x-b.x,y-b.y}; }
    Vec operator*(float s) const { return {x*s,y*s}; }
    Vec left() const { return {-y,x}; }
    float dot(Vec b) const { return x*b.x+y*b.y; }
    float norm2() const { return dot(*this); }
    Vec unit(Vec fallback) const {
        const float sq=norm2();
        return sq>1.e-6f ? *this*(1.f/std::sqrt(sq)) : fallback;
    }
};
inline float sat(float x) { return std::clamp(x,0.f,1.f); }
inline float ease(float x) { x=sat(x);return x*x*(3.f-2.f*x); }
inline float mix(float a,float b,float t) { return a+(b-a)*t; }

struct Grid {
    int w,h;                    // vertices, excluding the motion grid's padding
    Vec origin,axis;             // grid X in map space, grid Y is its left normal
    float cell,level;
    Vec world(float i,float j) const { return origin+axis*(i*cell)+axis.left()*(j*cell); }
    Vec local(Vec p) const {
        const Vec d=p-origin;
        return {axis.dot(d)/cell,axis.left().dot(d)/cell};
    }
    bool valid() const {
        return w>=2 && h>=2 && cell>0 && std::isfinite(cell) &&
               std::abs(axis.norm2()-1.f)<.001f && std::isfinite(level) &&
               std::isfinite(origin.x) && std::isfinite(origin.y);
    }
    bool same(const Grid &g) const {
        return w==g.w && h==g.h && cell==g.cell && level==g.level &&
               axis.x==g.axis.x && axis.y==g.axis.y && origin.x==g.origin.x && origin.y==g.origin.y;
    }
};

// A map's waypoints are sometimes just a straight chord across an entire winding valley.
// Move the intermediate centres towards the deep part of each cross-section. Smooth
// the offset separately from the path so tight terrain never reverses the current.
struct Channel {
    struct Sample { float run,lateral; Vec tangent; };
    struct Node { Vec at,tangent; float run; };
    // Consecutive short reaches of the guide. The distance to the box
    // bounds every segment within it, including on a hairpin bend.
    struct Reach {
        Vec low,high;
        size_t first,last;
        float distance2(Vec p) const {
            return (p-Vec{std::clamp(p.x,low.x,high.x),std::clamp(p.y,low.y,high.y)}).norm2();
        }
    };
    std::vector<Node> nodes;
    std::vector<Reach> reaches;

    template<class Ground>
    void trace(const Flow &f,const std::vector<Vec> &guide,float pool,Ground ground) {
        const Vec wall{f.at.x,f.at.y},forward{f.dx,f.dy};
        const float span=f.halfWidth;
        nodes.clear();
        nodes.push_back({wall,forward,0});
        Vec last=wall;
        float length=0;
        auto segment=[&](Vec to) {
            Vec delta=to-last;
            const float size=std::sqrt(delta.norm2());
            if(!(size>1.f) || !std::isfinite(size)) return;
            Vec dir=delta*(1.f/size);
            if(nodes.size()==1 && dir.dot(forward)<.12f) return;
            const float step=(std::max)(16.f,span*.28f);
            const float end=(std::min)(size,span*20.f-length);
            if(end<1.f) return;
            int count=(std::max)(1,int(std::ceil(end/step)));
            for(int i=1;i<=count;++i) {
                const float along=end*i/count;
                nodes.push_back({last+dir*along,dir,length+along});
            }
            length+=end;
            last=nodes.back().at;
        };
        for(auto point:guide) {
            if(nodes.size()==1 && (point-wall).dot(forward)<span*.16f) continue;
            segment(point);
        }
        // Keep the downstream end usable on maps that stop guiding before the grid ends.
        if(length<span*20.f) segment(last+nodes.back().tangent*(20.f*span-length));
        for(size_t i=1;i+1<nodes.size();++i)
            nodes[i].tangent=(nodes[i+1].at-nodes[i-1].at).unit(nodes[i].tangent);
        std::vector<float> offset(nodes.size(),0);
        for(size_t i=1;i<nodes.size();++i) {
            const auto &p=nodes[i];
            float weighted=0,weight=0;
            const Vec side=p.tangent.left();
            for(int j=-12;j<=12;++j) {
                const float dist=j*(span/6.f);
                const Vec q=p.at+side*dist;
                const float depth=pool-ground(q);
                const float wet=ease((depth-1.f)/(.15f*span))*(1.f-.0048f*j*j);
                weighted+=wet*dist;
                weight+=wet;
            }
            offset[i]=weighted/(weight+1.f)*ease(p.run/(span*1.65f));
        }
        for(int pass=0;pass<3;++pass) {
            float prev=0;
            for(size_t i=1;i+1<nodes.size();++i) {
                float old=offset[i];
                offset[i]=.25f*(prev+2.f*old+offset[i+1]);
                prev=old;
            }
        }
        for(size_t i=1;i<nodes.size();++i) {
            const float limit=(nodes[i].run-nodes[i-1].run)*.52f;
            offset[i]=std::clamp(offset[i],offset[i-1]-limit,offset[i-1]+limit);
            nodes[i].at=nodes[i].at+nodes[i].tangent.left()*offset[i];
        }
        for(size_t i=1;i<nodes.size();++i) {
            Vec d=nodes[i].at-nodes[i-1].at;
            nodes[i].run=nodes[i-1].run+std::sqrt(d.norm2());
            nodes[i].tangent=(i+1<nodes.size()? nodes[i+1].at-nodes[i-1].at : d).unit(nodes[i].tangent);
        }
        reaches.clear();
        for(size_t i=1;i<nodes.size();i+=8) {
            Reach r{nodes[i-1].at,nodes[i-1].at,i,(std::min)(i+8,nodes.size())};
            for(size_t j=i;j<r.last;++j) {
                const Vec q=nodes[j].at;
                r.low.x=(std::min)(r.low.x,q.x);r.low.y=(std::min)(r.low.y,q.y);
                r.high.x=(std::max)(r.high.x,q.x);r.high.y=(std::max)(r.high.y,q.y);
            }
            reaches.push_back(r);
        }
    }

    Sample project(Vec p) const {
        size_t closest=0,segment=0;
        float nearest=1.e30f,best=1.e30f,u=0;
        Vec offset{};
        for(size_t i=0;i<reaches.size();++i) {
            const float bound=reaches[i].distance2(p);
            if(bound<nearest) {nearest=bound;closest=i;}
        }
        auto consider=[&](const Reach &reach) {
            for(size_t i=reach.first;i<reach.last;++i) {
                const Vec a=nodes[i-1].at,ab=nodes[i].at-a,delta=p-a;
                const float s=ab.norm2();
                if(s<.01f) continue;
                const float t=sat(delta.dot(ab)/s);
                const Vec r=delta-ab*t;
                const float distance=r.norm2();
                if(distance<best || (distance==best && i<segment)) {
                    segment=i;best=distance;u=t;offset=r;
                }
            }
        };
        if(!reaches.empty()) consider(reaches[closest]);
        for(size_t i=0;i<reaches.size();++i)
            if(i!=closest && reaches[i].distance2(p)<=best+.01f) consider(reaches[i]);
        if(!segment) return {0,0,{1,0}};
        const Node &a=nodes[segment-1],&b=nodes[segment];
        const Vec tangent=(a.tangent*(1-u)+b.tangent*u).unit(a.tangent);
        return {mix(a.run,b.run,u)+offset.dot(tangent),offset.dot(tangent.left()),tangent};
    }
};

// A semi-Lagrangian foam density on the moving portion of the map. A time
// slice uses a separate destination, so the result never depends on sweep order.
class Transport {
public:
    struct Cell { Vec velocity; float source=0, wet=0; };
    int width=0, height=0;
    std::vector<Cell> cells;
    std::vector<float> density;
    static constexpr int Hz=12;

    void resize(int w,int h) {
        width=w;height=h;
        cells.resize(w*h);
        density.assign(w*h,0.f);
        previous.assign(w*h,0.f);
        tick=-1;
    }
    // Backtrace in field cells. A dry neighbour contributes zero and a dry
    // receiving cell is always cleared, including at the first side of a bend.
    float read(const std::vector<float> &v,float x,float y) const {
        x=std::clamp(x,0.f,float(width-1));y=std::clamp(y,0.f,float(height-1));
        const int i=(std::min)(int(x),width-2),j=(std::min)(int(y),height-2);
        const int k=j*width+i, l=k+width;
        return mix(mix(v[k],v[k+1],x-i),mix(v[l],v[l+1],x-i),y-j);
    }
    void advance(float age) {
        const int now=int((std::max)(0.f,age)*Hz);
        // No catch-up storm when a save, a hidden camera or a seek skips the
        // short lifetime of the foam. Rebuild the recent trail from the water.
        if(tick<0 || now<tick || now-tick>Hz*3) {
            tick=(std::max)(0,now-Hz*3);
            std::fill(density.begin(),density.end(),0.f);
            std::fill(previous.begin(),previous.end(),0.f);
        }
        for(;tick<now;++tick) {
            density.swap(previous);
            for(int j=0,k=0;j<height;++j) for(int i=0;i<width;++i,++k) {
                const auto &c=cells[k];
                if(c.wet<=0) {density[k]=0;continue;}
                const Vec back=c.velocity*(1.f/Hz);
                float carry=read(previous,i-back.x,j-back.y)*.938f;
                density[k]=sat(c.wet*(carry+c.source*(1.f-carry)));
            }
        }
    }
    float sample(float x,float y,float age) const {
        const float u=sat(age*Hz-tick);
        return mix(read(previous,x,y),read(density,x,y),u);
    }
    float at(int i,int j,float age) const {
        const int k=j*width+i;
        return mix(previous[k],density[k],sat(age*Hz-tick));
    }
private:
    int tick=-1;
    std::vector<float> previous;
};


// Cached at the grid resolution. Only the smaller transport field is stepped.
// No full-screen buffer and no feedback from visibility or from the frame rate.
class Field {
    struct Bed {
        Channel::Sample path;
        float ground, margin, rough,bankNoise;
    };
    Grid grid{};
    Flow last{};
    std::vector<Bed> bed;
    Transport foam;
    // Small local crests around floating debris. Never feed these back into
    // transport (or the next frame). Allocate only on the first contact.
    std::vector<unsigned char> contacts;
    float toX=0,toY=0,settled=0;
    int prepared=-1;
    bool fine=false;
    static float speed(float span) { return std::clamp(.56f*span,26.f,88.f); }
    Vec worldVelocity(Vec v) const {
        return (grid.axis*(v.x/toX)+grid.axis.left()*(v.y/toY))*grid.cell;
    }

    template<class Ground>
    void prepare(const Grid &g,const Flow &f,float rise,bool ultra,Ground ground) {
        grid=g;fine=ultra;settled=rise;
        Channel channel;
        channel.trace(f,guide,g.level+rise,ground);
        bed.resize(g.w*g.h);
        for(int j=0,k=0;j<g.h;++j) for(int i=0;i<g.w;++i,++k) {
            Vec p=g.world(float(i),float(j));
            auto path=channel.project(p);
            // The western or eastern limit of a rotated map patch can be
            // under deep water. Round the exposed sides inwards, never past
            // the authored footprint. The moving front remains independent.
            const float dx=float((std::min)(i,g.w-1-i)),dy=float((std::min)(j,g.h-1-j));
            const float margin=(std::min)(dx,dy);
            const float rough=std::sin(path.run*.046f+path.lateral*.082f)*.65f+
                              std::sin(path.run*.119f-path.lateral*.14f)*.35f;
            const float edge=std::sin(path.run*.023f+path.lateral*.028f)*.65f+
                             std::sin(path.run*.041f-path.lateral*.033f)*.35f;
            bed[k]={path,ground(p),margin,rough,edge};
        }
        const int cap=ultra?256:128;
        const float scale=(std::min)(1.f,float(cap-1)/(std::max)(g.w-1,g.h-1));
        const int w=(std::max)(2,1+int(.5f+(g.w-1)*scale));
        const int h=(std::max)(2,1+int(.5f+(g.h-1)*scale));
        foam.resize(w,h);
        toX=float(w-1)/(g.w-1);toY=float(h-1)/(g.h-1);
        prepared=-1;
    }

    template<class Height>
    void drive(const Flow &f,Height height) {
        const float span=f.halfWidth;
        const Vec side=grid.axis.left();
        for(int j=0,k=0;j<foam.height;++j) for(int i=0;i<foam.width;++i,++k) {
            const int x=int(.5f+i/toX),y=int(.5f+j/toY);
            const auto &b=bed[y*grid.w+x];
            auto &c=foam.cells[k];
            const float rise=height(x,y);
            const float depth=grid.level+rise-b.ground;
            c.wet=ease((depth-.15f)/1.7f)*ease(rise/2.f);
            if(c.wet<=0) continue;
            const float run=b.path.run/span, cross=b.path.lateral/span;
            const float shore=1.f-ease(depth/((std::max)(8.f,grid.cell*1.65f)));
            const float bank=(std::max)(shore,1.f-ease(b.margin/3.5f));
            const float dx=run-.72f;
            const float impact=1.f-ease((dx*dx+cross*cross*2.f)*1.95f);
            const float edge=1.f-ease((std::abs(cross)-1.6f)*.82f);
            const float front=ease((rise-settled-1.5f)/(.47f*settled+1.f));
            const float burst=.5f+.5f*std::sin(.093f*b.path.run-.11f*b.path.lateral-3.1f*f.age);
            // Let the fast core spread from the plunge pool. Bank shear
            // turns the slow margins into alternating pockets of backflow.
            Vec along=b.path.tangent;
            const float speedScale=1.05f-.28f*sat(std::abs(cross))-.94f*bank;
            Vec v=along*speedScale+along.left()*(impact*cross*1.45f+.14f*b.rough);
            if(bank>0) {
                const float phase=b.path.run*.052f+b.path.lateral*.021f-f.age*.85f;
                v=v+along*(bank*.35f*std::cos(phase))+along.left()*(bank*.29f*std::sin(phase));
            }
            // Follow local contours near shallow, sloping ground. A velocity
            // pointing into the slope loses its uphill component first.
            if(shore>0 && x>0 && x+1<grid.w && y>0 && y+1<grid.h) {
                const int m=y*grid.w+x;
                const Vec bankNormal=(grid.axis*(bed[m+1].ground-bed[m-1].ground)+
                                      side*(bed[m+grid.w].ground-bed[m-grid.w].ground)).unit({});
                v=v-bankNormal*(shore*v.dot(bankNormal));
            }
            v=v*(speed(span)/grid.cell);
            c.velocity={v.dot(grid.axis)*toX,v.dot(side)*toY};
            c.source=sat((.38f*impact+.24f*front+bank*(.036f+.12f*burst)+
                        .013f*sat(2.f*b.rough))*(.42f+.58f*burst)*edge*f.strength);
        }
    }

public:
    std::vector<Vec> guide;
    struct Surface { float run,lateral,foam,offset; };

    template<class Height,class Ground>
    bool update(const Grid &g,const Flow &f,float preferred,bool ultra,Height height,Ground ground,bool raised=true) {
        contacts.clear();
        if(!g.valid() || !(f.strength>0) || f.outlet || !(f.halfWidth>0) || !(f.age>=0) ||
           !std::isfinite(f.age) || !std::isfinite(f.halfWidth)) return false;
        // The fall starts before the first push. Defer channel construction
        // until the guide supplies its actual target height.
        if(!raised) {
            grid=g;last=f;bed.clear();prepared=-1;
            return true;
        }
        const float rise=preferred>0 ? preferred : f.halfWidth*.24f;
        if(bed.empty() || !grid.same(g) || fine!=ultra || f.at.x!=last.at.x || f.at.y!=last.at.y ||
           f.dx!=last.dx || f.dy!=last.dy || f.halfWidth!=last.halfWidth || settled!=rise)
            prepare(g,f,rise,ultra,ground);
        const int now=int(f.age*Transport::Hz);
        if(prepared!=now) {
            drive(f,height);
            foam.advance(f.age);
            prepared=now;
        }
        last=f;
        return true;
    }

    // Interpolate a centred slope, never the faceted derivative of one
    // triangle across the steep front. Green and blue carry aircraft wakes.
    unsigned encodeSlope(unsigned diffuse,float dzX,float dzY) const {
        const Vec s=(grid.axis*dzX+grid.axis.left()*dzY)*(.5f/grid.cell);
        auto code=[](float v) {return unsigned(std::clamp(128.5f+63.f*v,1.f,255.f));};
        return (diffuse&0xffffu) | (code(s.x)<<16) | (code(s.y)<<24);
    }

    Surface sample(int x,int y,float rise,float velocity=0) const {
        if(bed.empty()) return {};
        const Bed &b=bed[y*grid.w+x];
        const float run=b.path.run,lateral=b.path.lateral;
        Surface result{run,lateral,0,0};
        const float depth=grid.level+rise-b.ground;
        if(rise<=.05f || depth<=0) return result;
        float margin=1,taper=0;
        if(b.margin<10.f) {
            const float edgeWidth=std::clamp(1.3f+depth/grid.cell*1.55f+1.24f*b.bankNoise,1.35f,8.5f);
            const float inset=(.60f+.48f*b.bankNoise+.27f*b.rough)*ease(depth/grid.cell);
            margin=ease((b.margin-inset)/edgeWidth);
            taper=(1.f-margin)*(std::min)(rise+grid.cell*.38f,depth+1.1f)*ease(rise/4.f);
        }
        result.foam=(foam.width==grid.w && foam.height==grid.h) ?
            foam.at(x,y,last.age) : foam.sample(x*toX,y*toY,last.age);
        if(!contacts.empty()) {
            const float contact=contacts[y*grid.w+x]/255.f;
            result.foam+=contact*(1.f-result.foam);
        }
        // Long rollers, displaced in the same map-space coordinates as
        // the foam streaks. Fade both into the last film at either bank.
        const float span=last.halfWidth;
        const float core=1.f-ease((std::abs(lateral)/span-1.65f)*.76f);
        const float amp=last.strength*margin*core*ease(depth/9.f)*ease(rise/12.f)*
            (.48f+.52f*ease((55.f-last.age)/39.f))*ease(run/span*2.f);
        const float phase=(run-speed(span)*last.age)/(std::max)(11.f,grid.cell);
        const float side=lateral/(std::max)(11.f,grid.cell);
        result.offset=amp*(1.48f*std::sin(.82f*phase+.3f*side+b.rough)+
                       .91f*std::sin(1.11f*phase-.67f*side+last.age*.82f)) - taper;
        if(last.age>=4.f && rise<=settled && velocity<=.25f && depth>=13.f) return result;
        const float front=ease((velocity-.25f)/2.8f)*ease(rise/13.f);
        const float wash=(1.f-ease(depth/13.f))*ease(depth/3.f);
        const float ripple=std::sin(lateral*.058f-run*.018f+last.age*2.7f+b.rough);
        result.offset+=margin*((.9f*wash+2.7f*front)*ripple+3.1f*front*b.bankNoise);
        // The guide raises a broad row in one tick. Roll its shoulders
        // down towards the banks and let the first water fan out from
        // the opening instead of lifting a full-width wall at once.
        const float lane=std::abs(lateral)/span;
        const float shoulder=ease((lane+.15f*b.bankNoise+.08f*ripple-.18f)/1.12f);
        const float peak=(std::max)(0.f,rise-settled);
        result.offset-=margin*peak*(.12f+.55f*shoulder);
        const float opening=.24f+.32f*ease(run/(2.f*span))+1.68f*ease((last.age-.9f)/3.1f);
        const float reveal=1.f-ease((lane+.09f*b.bankNoise-opening)/.72f)*(1.f-ease((last.age-2.f)/2.f));
        result.offset=(rise+result.offset)*reveal-rise;
        result.foam=reveal*sat(result.foam+front*(.32f+.17f*ripple));
        return result;
    }

    // Read the same transport as the foam. Its velocity is in reduced-grid
    // cells per second. Convert back through both scales and the map rotation.
    // Read the *current* mesh height as the wave advances between foam steps.
    struct Current {
        Vec velocity;
        float z=0,depth=0,rise=0;
        bool wet() const { return depth>.5f && rise>1.f; }
        // Short plants yield before the current can uproot a tree.
        Vec bend() const {
            if(!wet() || !(velocity.norm2()>4.f)) return {};
            const float speed=std::sqrt(velocity.norm2());
            return velocity*(ease((speed-2.f)/22.f)/speed);
        }
    };
    bool flowing() const { return !bed.empty() && prepared>=0; }

    // One texel per foam node, at most 256 on the long side. The two rows
    // map world XY to the grid's unit square, even on a rotated dam.
    struct FoliageGrid {
        int width,height;
        float rows[2][4];
    };
    FoliageGrid foliageGrid() const {
        if(!flowing()) return {};
        const Vec x=grid.axis*(1.f/((grid.w-1)*grid.cell));
        const Vec y=grid.axis.left()*(1.f/((grid.h-1)*grid.cell));
        return {foam.width,foam.height,{{x.x,x.y,-x.dot(grid.origin),1.f/foam.width},
                                        {y.x,y.y,-y.dot(grid.origin),1.f/foam.height}}};
    }

    // Same node, wetness and map-space velocity as drive()/current(). Keep
    // surface height on dry nodes too, so interpolation stops at the bank.
    // A8R8G8B8 stores signed XY in RG and world height in BA (1/64 unit).
    template<class MeshPoint,class Visible>
    void foliage(const MeshPoint *mesh,unsigned *pixels,int stride,Visible visible) const {
        if(!flowing() || !mesh || !pixels || stride<foam.width) return;
        for(int j=0;j<foam.height;++j) for(int i=0;i<foam.width;++i) {
            const int x=int(.5f+i/toX),y=int(.5f+j/toY);
            const auto &node=mesh[(y+1)*(grid.w+2)+1+x];
            const float rise=node.height+sample(x,y,node.height,node.velocity).offset;
            const float z=grid.level+rise;
            const auto &c=foam.cells[j*foam.width+i];
            const Current water{worldVelocity(c.velocity*c.wet),z,z-bed[y*grid.w+x].ground,rise};
            Vec bend=water.bend();
            if(bend.norm2()>0 && !visible(grid.world(x,y))) bend={};
            const unsigned height=unsigned(std::clamp(z*64.f+32768.5f,0.f,65535.f));
            pixels[j*stride+i]=((height&255)<<24) | (unsigned(128.5f+127.f*bend.x)<<16) |
                               (unsigned(128.5f+127.f*bend.y)<<8) | (height>>8);
        }
    }

    template<class MeshPoint>
    Current current(Vec p,const MeshPoint *mesh) const {
        if(!flowing() || !mesh) return {};
        const Vec a=grid.local(p);
        if(!(a.x>=0 && a.x<grid.w-1 && a.y>=0 && a.y<grid.h-1)) return {};
        const int x=int(a.x),y=int(a.y);
        const Vec q={a.x*toX,a.y*toY};
        const int i=(std::min)(int(q.x),foam.width-2),j=(std::min)(int(q.y),foam.height-2);
        Current result;
        for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
            const auto &c=foam.cells[(j+dy)*foam.width+i+dx];
            if(c.wet>0) {
                const float weight=(dx?q.x-i:1.f-(q.x-i))*(dy?q.y-j:1.f-(q.y-j))*c.wet;
                result.velocity=result.velocity+c.velocity*weight;
            }
            const int u=x+dx,v=y+dy;
            const auto &node=mesh[(v+1)*(grid.w+2)+1+u];
            const float weight=(dx?a.x-x:1.f-(a.x-x))*(dy?a.y-y:1.f-(a.y-y));
            const float rise=node.height+sample(u,v,node.height,node.velocity).offset;
            result.rise+=rise*weight;
            result.depth+=(grid.level+rise-bed[v*grid.w+u].ground)*weight;
        }
        result.z=grid.level+result.rise;
        result.velocity=result.wet() ? worldVelocity(result.velocity) : Vec{};
        return result;
    }

    // Rasterise a short patch of disturbed foam in the existing water
    // vertices. The shader breaks it into streaks with the local current.
    void contact(Vec at,Vec direction,float radius,float strength) {
        if(!flowing() || !(strength>0) || !(radius>0)) return;
        const Vec a=grid.local(at);
        if(!(a.x>=0 && a.x<grid.w-1 && a.y>=0 && a.y<grid.h-1)) return;
        if(contacts.empty()) contacts.assign(bed.size(),0);
        const Vec axis=direction.unit(grid.axis);
        const float span=std::clamp(radius/grid.cell,1.15f,6.f);
        const int reach=int(std::ceil(span*1.9f));
        const int x0=(std::max)(0,int(a.x)-reach),x1=(std::min)(grid.w-1,int(a.x)+reach);
        const int y0=(std::max)(0,int(a.y)-reach),y1=(std::min)(grid.h-1,int(a.y)+reach);
        for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x) {
            const Vec d=(grid.world(float(x),float(y))-at)*(1.f/(span*grid.cell));
            const float cross=d.dot(axis.left()),along=(d.dot(axis)-.4f)*.7f;
            const float crest=sat(strength)*ease(1.f-(cross*cross+along*along));
            auto &wet=contacts[y*grid.w+x];
            wet=(std::max)(wet,static_cast<unsigned char>(crest*255.f));
        }
    }

    // A ribbon of connected triangles at the actual lake lip. A ballistic
    // profile accelerates the sheet down to the local pool. The bottom
    // follows the rising water and the reveal travels with the first surge.
    struct FallPoint { Vec xy; float z,across,down,glint; };
    template<class Height>
    FallPoint fall(float u,float v,Height height) const {
        const Vec wall{last.at.x,last.at.y},forward{last.dx,last.dy},side=forward.left();
        const float span=last.halfWidth;
        const float t=last.age;
        const float k=v*sat(t*1.15f);
        const float crease=std::sin(u*11.f+t*2.7f-k*6.f)+.55f*std::sin(u*22.f-t*3.f-k*13.f);
        const float run=(-.155f+(.9f+.047f*crease-.09f*u*u)*k)*span;
        const float cross=(.035f+u*(.355f+.192f*k*k)+.025f*k*crease)*span;
        const Vec pos=wall+forward*run+side*cross;
        const Vec base=grid.local(wall+forward*(.74f*span)+side*cross);
        const float x=std::clamp(base.x,0.f,float(grid.w-1)),y=std::clamp(base.y,0.f,float(grid.h-1));
        const int i=(std::min)(int(x),grid.w-2),j=(std::min)(int(y),grid.h-2);
        const float pool=mix(mix(height(i,j),height(i+1,j),x-i),
                             mix(height(i,j+1),height(i+1,j+1),x-i),y-j);
        const float lower=(std::min)(last.at.z-1.f,grid.level+pool);
        const float z=mix(last.at.z+.36f,lower-.026f*span,k*k)+span*.011f*k*(1.f-k)*crease;
        return {pos,z,u,k,crease};
    }
};
} // namespace WaterFlood
