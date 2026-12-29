#include "Vegetation/VegetationSurface.h"
#include <atomic>
#include <cstring>
#include <stdexcept>
#include <climits>

namespace veg {
namespace {
constexpr int Life[]={30*32,30*36,30*14,30*19,INT_MAX,30*8,30*24,30*2};
constexpr int Hold[]={30*9,30*13,30*5,30*6,INT_MAX,30,30*8,15};
std::atomic<uint64_t> nextId{1};

// Evaluate the same bilinear noise as Scene.cpp at the brush texel centers.
// Neighboring samples reuse four corners. Even a full page needs at most
// a 10x10 lattice, kept on the stack only while painting a new footprint.
struct AshGrid {
    static constexpr float Scale=.19f;
    static constexpr int Span=int((Surface::Side-1)*Surface::Step*Scale)+3;
    struct Axis {int i;float f;};
    static int weights(Axis* out,int lo,int hi,float origin) {
        const int first=int(floorf((origin+lo*Surface::Step)*Scale));
        for(int i=lo;i<=hi;++i) {
            float p=(origin+i*Surface::Step)*Scale;
            int cell=int(floorf(p));
            out[i]={cell-first,art::smooth(p-cell)};
        }
        return first;
    }
    Axis x[Surface::Side],y[Surface::Side];
    float grid[Span][Span];
    void prepare(int x0,int x1,int y0,int y1,float ox,float oy) {
        const int i0=weights(x,x0,x1,ox),j0=weights(y,y0,y1,oy);
        for(int j=0;j<=y[y1].i+1;++j) for(int i=0;i<=x[x1].i+1;++i)
            grid[j][i]=art::randomAt(i0+i,j0+j,97);
    }
    float at(int i,int j) const {
        const Axis a=x[i],b=y[j];
        auto row=[&](int k){return grid[k][a.i]*(1-a.f)+grid[k][a.i+1]*a.f;};
        return row(b.i)*(1-b.f)+row(b.i+1)*b.f;
    }
};

float length2(float x,float y) {return x*x+y*y;}
// Round signed directions in [-127,127] with half steps away from zero.
// Doubling before truncation is exact, including just below +/-0.5.
int direction(float v) {
    const int twice=int(v*2);
    return (twice+(twice<0?-1:1))/2;
}
}

void UnitBends::begin(int now) {
    sampling=now!=frame;
    if(!sampling) return;
    previous=frame;
    frame=now;
    if(!count) return;
    for(unsigned i=0;i<count;) {
        if(frame-slots[i].painted>=Lifetime) slots[i]=slots[--count];
        else ++i;
    }
    // The last interval blends to wind before the owner releases its slot.
    strokes.erase(std::remove_if(strokes.begin(),strokes.end(),[&](const Stroke& s) {
        return frame-s.birth>=Lifetime-1;
    }),strokes.end());
    if(!count || frame-previous>2) maps[current].clear();
    current^=1;
    maps[current].clear();
    dirty=true;
}

bool UnitBends::accepts(uint32_t id) const {
    if(!sampling) return false;
    if(count<Capacity) return true;
    for(const auto& slot:slots) if(slot.id==id) return true;
    return false;
}

void UnitBends::move(uint32_t id,Vec at,Vec velocity,float vehicleHalfWidth) {
    if(!sampling || !moving(velocity.x,velocity.y)) return;
    unsigned i=0;
    while(i<count && slots[i].id!=id) ++i;
    if(i==Capacity) return;
    if(i==count) slots[count++]={id,at,-1,-1};
    auto& slot=slots[i];
    if(slot.seen==frame) return;
    const Vec delta=at-slot.at;
    const float d2=length2(delta.x,delta.y);
    // A new arrival touches only its current position. Never connect two
    // sightings through fog, a teleport, a long frame gap or a transport.
    const bool continuous=slot.seen>=0 && slot.seen==previous && frame-previous<=2 &&
        d2<=24*24 && fabsf(delta.z)<=10;
    slot.seen=frame;
    const float radius=reach(vehicleHalfWidth);
    // Accumulate small movements, keeping adjacent strokes overlapped.
    const float spacing=std::min(3.5f,radius*.3f);
    if(continuous && d2<spacing*spacing) return;
    const Vec path=continuous ? delta : velocity;
    const float length=sqrtf(length2(path.x,path.y));
    const Vec along{path.x/length,path.y/length,0};
    strokes.push_back({continuous?(slot.at+at)*.5f:at,along,continuous?length*.5f:0,
                       radius,frame,vehicleHalfWidth>0});
    slot.at=at;
    slot.painted=frame;
    dirty=true;
}

bool UnitBends::raster() {
    if(!dirty) return false;
    dirty=false;
    auto& map=maps[current];
    if(strokes.empty()) {map.clear();return true;}
    // Bound both upload size and vertex work, even with a very wide view.
    // These soft bends need half the resolution of tire marks. Snap the
    // origin to the world grid so a moving edge never drags the trail.
    Vec lo=strokes.front().center,hi=lo;
    for(const auto& s:strokes) {
        const float rx=s.radius+fabsf(s.along.x)*s.halfLength;
        const float ry=s.radius+fabsf(s.along.y)*s.halfLength;
        lo.x=std::min(lo.x,s.center.x-rx);hi.x=std::max(hi.x,s.center.x+rx);
        lo.y=std::min(lo.y,s.center.y-ry);hi.y=std::max(hi.y,s.center.y+ry);
    }
    float step=2*Surface::Step;
    while(std::max(hi.x-lo.x,hi.y-lo.y)>(MaxSide-4)*step) step*=2;
    map.step=step;
    map.x=(floorf(lo.x/step)-1)*step;
    map.y=(floorf(lo.y/step)-1)*step;
    map.width=int(ceilf((hi.x-map.x)/step))+1;
    map.height=int(ceilf((hi.y-map.y)/step))+1;
    map.pixels.assign(map.width*map.height,Surface::Neutral);
    for(const auto& s:strokes) {
        const float fade=1.f-art::smooth(float(frame-s.birth)/(Lifetime-1));
        const float tilt=s.vehicle?.80f:.56f;
        const float cx=(s.center.x-map.x)/step-.5f,cy=(s.center.y-map.y)/step-.5f;
        const float r=s.radius/step,h=s.halfLength/step;
        const float rx=r+fabsf(s.along.x)*h,ry=r+fabsf(s.along.y)*h;
        const float falloff=1.4f/(r*r);
        const int left=int(ceilf(cx-rx)),right=int(cx+rx),top=int(cy+ry);
        const float vx=s.along.x,vy=s.along.y;
        for(int j=int(ceilf(cy-ry));j<=top;++j) {
            auto* row=map.pixels.data()+j*map.width;
            const float dy=j-cy;
            for(int i=left;i<=right;++i) {
                const float dx=i-cx;
                const float d=std::clamp(dx*vx+dy*vy,-h,h);
                const float dist2=length2(dx-d*vx,dy-d*vy);
                const float weight=fade*art::smooth((r*r-dist2)*falloff);
                const float bend=127*tilt*weight;
                // Rank by coverage in the high byte so crossing paths
                // stay bounded and whole rows can be vectorized.
                const int red=int(128.5f+vx*bend),green=int(128.5f+vy*bend);
                const int alpha=int(weight*255+.5f),blue=s.vehicle?alpha:0;
                const Pixel p=red | (green<<8) | (blue<<16) | (Pixel(alpha)<<24);
                row[i]=std::max(row[i],p);
            }
        }
    }
    return true;
}

int Surface::Stamp::end() const {return kind==Foundation?INT_MAX:birth+Life[kind];}

Surface::Surface(int x,int y,int edge,std::vector<uint8_t> wet)
    : cellsX(x),cellsY(y),border(edge),id(nextId++),
      width((x+Cells-1)/Cells),height((y+Cells-1)/Cells),
      directory(size_t(width)*height),water(std::move(wet)) {
    if(!water.empty() && water.size()!=size_t(x)*y)
        throw std::invalid_argument("Water mask does not match the terrain");
}

void Surface::setVisibility(std::vector<uint8_t> cells) {
    if(!cells.empty() && cells.size()!=size_t(cellsX)*cellsY)
        throw std::invalid_argument("Observer mask does not match the terrain");
    visibility=std::move(cells);
    reset();
}

void Surface::reset() {
    std::fill(directory.begin(),directory.end(),0);
    pages.clear();free.clear();cacheBytes=0;occupied=rejected=sequence=0;
    ash.clear();ashVersion=++revision;
    exposure.clear();wilt.clear();wiltVersion=++revision;
    bends={};
    if(ash.capacity()>128) std::vector<AshTile>().swap(ash);
    if(pages.capacity()>64) std::vector<Page>().swap(pages);
    directoryVersion=++revision;dirty=false;next=INT_MAX;
}

// Test the footprint before reserving pages, including when a blast starts
// offshore. A wave can reach trees farther away than the actual burn.
bool Surface::touches(Vec p,float r,bool includeBed) const {
    if(!contains(p.x,p.y) || !(r>0) || !std::isfinite(r)) return false;
    const int origin=cell(p.y)*cellsX+cell(p.x);
    if(markable(origin,includeBed)) return true;
    const int x0=cell(std::max(world(0),p.x-r)),x1=cell(std::min(world(cellsX-2),p.x+r));
    const int y0=cell(std::max(world(0),p.y-r)),y1=cell(std::min(world(cellsY-2),p.y+r));
    for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x) {
        const int c=y*cellsX+x;
        if(!markable(c,includeBed)) continue;
        const float dx=std::max(0.f,fabsf(world(x)+.5f*CellSize-p.x)-.5f*CellSize);
        const float dy=std::max(0.f,fabsf(world(y)+.5f*CellSize-p.y)-.5f*CellSize);
        if(dx*dx+dy*dy<r*r) return true;
    }
    return false;
}

uint8_t Surface::seabed(float depth) {
    if(!std::isfinite(depth)) return 1;
    return uint8_t(1+int(254.f*art::smooth((36.f-depth)/33.f)+.5f));
}

// Soften the last dry texels next to the water mask. Use world coordinates
// for the gutters too, so neighboring atlas pages meet at the same value.
float Surface::shoreWeight(int index,float x,float y,bool includeBed) const {
    if(water.empty()) return 1.f;
    // Cold pigment continues through the waterline. Heat and tracks
    // still fade out on the dry side.
    if(includeBed && wet(index)) return (water[index]-1)*(1.f/254.f);
    auto edge=[&](int c) { return includeBed ? water[c]==1 : wet(c); };
    const int i=index%cellsX,j=index/cellsX;
    const float u=x-world(i),v=y-world(j);
    float d=CellSize;
    if(i && edge(index-1)) d=std::min(d,u);
    if(j && edge(index-cellsX)) d=std::min(d,v);
    if(i+1<cellsX && edge(index+1)) d=std::min(d,CellSize-u);
    if(j+1<cellsY && edge(index+cellsX)) d=std::min(d,CellSize-v);
    return art::smooth(d/CellSize);
}

// A continuous Fire Wall or barrage can hit the same patch thousands of times.
// Reuse its brush (including the gutter copies) rather than growing the stack
// until it crowds out crossing tracks. Leave the original ink fixed in space.
bool Surface::impact(Kind kind, Vec at, float radius, int now) {
    if((kind!=Scorch && kind!=Blast) || !touches(at,radius,kind==Blast)) return false;
    const auto address=directory[cell(at.y)/Cells*width+cell(at.x)/Cells];
    if(address&0xffff) {
        const float reach=std::min(5.f,radius*.45f);
        for(const auto& prior:pages[slot(address)].stamps) {
            if(prior.kind!=kind || prior.radius!=radius || prior.end()<=now ||
               length2(at.x-prior.p.x,at.y-prior.p.y)>reach*reach) continue;
            const Vec center=prior.p;
            const float r=radius+Step;
            const int left=std::max(0,cell(center.x-r)/Cells);
            const int bottom=std::max(0,cell(center.y-r)/Cells);
            const int right=std::min(width-1,cell(center.x+r)/Cells);
            const int top=std::min(height-1,cell(center.y+r)/Cells);
            for(int y=bottom;y<=top;++y) for(int x=left;x<=right;++x) {
                const auto addr=directory[y*width+x];
                if(!(addr&0xffff)) continue;
                auto& page=pages[slot(addr)];
                for(auto& stamp:page.stamps) {
                    if(stamp.kind!=kind || stamp.radius!=radius ||
                       stamp.p.x!=center.x || stamp.p.y!=center.y) continue;
                    // A fully dark mark already has the right pixels. A faded
                    // one needs its original colour restored on this update.
                    if(now-stamp.birth>=Hold[kind]) {page.nextFade=0;dirty=true;}
                    stamp.birth=now;
                    break;
                }
            }
            return true;
        }
    }
    return add({kind,at,{1,0,0},radius,0,now});
}

bool Surface::add(const Stamp& mark) {
    const float offset=border*CellSize;
    const float dx=mark.kind==Foundation?0:fabsf(mark.dir.x*mark.length),dy=fabsf(mark.dir.y*mark.length);
    const float r=mark.radius+Step;
    const int left=std::max(0,int(floorf((mark.p.x+offset-dx-r)/Size)));
    const int bottom=std::max(0,int(floorf((mark.p.y+offset-dy-r)/Size)));
    const int right=std::min(width-1,int(floorf((mark.p.x+offset+dx+r)/Size)));
    const int top=std::min(height-1,int(floorf((mark.p.y+offset+dy+r)/Size)));
    // Reserve the whole footprint or nothing. A depot must never have a hole.
    unsigned need=0;
    for(int y=bottom;y<=top;++y) for(int x=left;x<=right;++x) {
        auto address=directory[y*width+x];
        if(!(address&0xffff)) ++need;
        else if(pages[slot(address)].stamps.size()>=MaxStamps) {++rejected;return false;}
    }
    if(occupied+need>MaxPages || right<left || top<bottom) {++rejected;return false;}
    for(int y=bottom;y<=top;++y) for(int x=left;x<=right;++x) {
        const int index=y*width+x;
        auto& address=directory[index];
        if(!(address&0xffff)) {
            unsigned n;
            if(free.empty()) {n=unsigned(pages.size());pages.emplace_back();}
            else {n=free.back();free.pop_back();}
            pages[n].index=index;
            address|=(n%Columns+1) | ((n/Columns+1)<<8);
            directoryVersion=++revision;
            ++occupied;
        }
        auto& page=pages[slot(address)];
        // A catch-up can span the whole lifetime of a new mark on a
        // sleeping page (e.g. a foundation). Retire it before compositing.
        page.nextFade=std::min(page.nextFade,mark.end());
        // Geometry, jitter and the water test never change while a stamp
        // fades. Cache compact coverage for busy pages, bounded independently
        // of map size. Beyond the budget repaint on demand using one scratch.
        paint(index,mark);
        auto& brush=page.stamps.emplace_back();
        static_cast<Stamp&>(brush)=mark;
        if(x==left && y==bottom) brush.sequence=++sequence;
        if(cacheBytes+scratch.size()*sizeof(Ink)<=4*1024*1024) {
            brush.ink=scratch;
            brush.cached=true;
            cacheBytes+=brush.ink.capacity()*sizeof(Ink);
        }
    }
    dirty=true;
    return true;
}

// A stamp can touch many atlas pages. Rebuild it from one set of brush
// parameters, in the original paint order, without saving any pixels.
void Surface::collectStamps(std::vector<Stamp>& out) const {
    std::vector<const Brush*> order;
    for(const auto& page:pages) for(const auto& m:page.stamps)
        if(m.sequence && m.kind!=Foundation) order.push_back(&m);
    std::sort(order.begin(),order.end(),[](const Brush* a,const Brush* b) {
        return a->sequence<b->sequence;
    });
    out.clear();
    out.reserve(order.size());
    for(const auto* m:order) out.push_back(*m);
}

void Surface::remove(Vec p,int now) {
    for(auto& page:pages) for(auto& m:page.stamps) {
        if(m.kind!=Foundation || m.p.x!=p.x || m.p.y!=p.y) continue;
        m.kind=Clearing;m.birth=now;
        page.nextFade=0;
        dirty=true;
    }
}

void Surface::cool(Vec p,float r,int now) {
    for(auto& page:pages) for(auto& m:page.stamps) {
        if(m.kind==Burn && length2(m.p.x-p.x,m.p.y-p.y)<=r*r && now-m.birth<100) {
            m.birth=now-100;
            page.nextHeat=0;
            // Cooling ages the soot too. A seek can cross the new fade
            // threshold before the next heat-only refresh.
            page.nextFade=std::min(page.nextFade,m.birth+Hold[Burn]);
            dirty=true;
        }
    }
}

// One softly filtered texel per 40 world units. Nine overlapping clouds
// cost a single vertex sample. Repaint only when a field changes, including
// early cleanup and the final seconds while the living plants straighten.
void Surface::setExposure(const std::vector<Exposure>& fields) {
    if(fields==exposure) return;
    exposure=fields;
    wiltVersion=++revision;
    if(fields.empty()) {wilt.clear();return;}
    wilt.assign(directory.size(),0);
    for(const auto& f:fields) {
        if(!contains(f.x,f.y) || !(f.radius>0 && f.radius<=300) || f.kind>WeaponMark::Gamma) continue;
        const float cx=(f.x-world(0))/Size-.5f,cy=(f.y-world(0))/Size-.5f,r=f.radius/Size;
        // A puff smaller than a texel can land between all four samples.
        // Filter a minimum footprint and attenuate by its actual reach.
        const float support=std::max(r,1.f);
        const int left=std::max(0,int(floorf(cx-support))),right=std::min(width-1,int(ceilf(cx+support)));
        const int top=std::max(0,int(floorf(cy-support))),bottom=std::min(height-1,int(ceilf(cy+support)));
        const unsigned shift=8*unsigned(f.kind);
        for(int y=top;y<=bottom;++y) for(int x=left;x<=right;++x) {
            const float dx=x-cx,dy=y-cy;
            const float weight=art::smooth((1-(dx*dx+dy*dy)/(support*support))*2.8f)*(r/support);
            auto& texel=wilt[y*width+x];
            const auto value=unsigned(weight*std::min(f.strength,255u)+.5f);
            if(value>((texel>>shift)&255)) texel=(texel&~(255u<<shift))|(value<<shift);
        }
    }
}

bool Surface::fallout(Vec center,float radius) {
    return radius>=100 && radius<=300 && burn(center,radius,BurnShape::Fallout);
}

bool Surface::imprint(const WeaponMark& mark) {
    return mark.kind<=WeaponMark::Heat && mark.radius>=4 && mark.radius<=96 &&
        burn({mark.x,mark.y,0},mark.radius,
             mark.kind==WeaponMark::Beam || mark.kind==WeaponMark::Heat ? BurnShape::Beam : BurnShape::Crater);
}

// Bake once per visible strike. RG locates the crater, B kills plants and A
// ranks overlapping strikes by distance from their cores. The same world
// samples are written into both gutters. No timers or per-frame repaint.
bool Surface::burn(Vec center,float radius,BurnShape shape) {
    const bool beam=shape==BurnShape::Beam,nuclear=shape==BurnShape::Fallout;
    if(!contains(center.x,center.y)) return false;
    constexpr float step=Size/AshInterior;
    const float span=radius+step;
    const int x0=std::max(0,cell(center.x-span)/Cells),x1=std::min(width-1,cell(center.x+span)/Cells);
    const int y0=std::max(0,cell(center.y-span)/Cells),y1=std::min(height-1,cell(center.y+span)/Cells);
    const auto before=ashVersion;
    for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x) {
        const int index=y*width+x;
        auto& address=directory[index];
        AshTile* tile=address>>16?&ash[(address>>16)-1]:nullptr;
        for(int j=0;j<AshSide;++j) for(int i=0;i<AshSide;++i) {
            const int u=x*AshInterior+i-1,v=y*AshInterior+j-1;
            if(u<0 || v<0 || u>=2*(cellsX-1) || v>=2*(cellsY-1)) continue;
            const int c=(v/2)*cellsX+u/2;
            if(!markable(c,true)) continue;
            const float wx=world(0)+(u+.5f)*step,wy=world(0)+(v+.5f)*step;
            const float dx=(wx-center.x)/radius;
            const float dy=(wy-center.y)/radius;
            const float r=sqrtf(dx*dx+dy*dy);
            if(r>=1) continue;
            const float edge=.12f*art::randomAt(u/3,v/3,66)+.08f*art::randomAt(u,v,97);
            float soot=art::smooth((1-r-edge*(beam?.55f:1.f))*5.5f)*shoreWeight(c,wx,wy,true);
            // Sand shows through between adjacent craters. Keep a narrower
            // continuous channel for the beam and the full nuclear footprint.
            if(wet(c) && !nuclear) {
                const float rim=art::smooth((r+edge-.18f)*1.25f);
                soot*=beam ? .84f-.65f*rim : .73f-.51f*rim;
            }
            // No impact lip on a laser cut. Keep its center smooth when
            // several pulses overlap along a curve.
            const Pixel mark=colour({beam?.5f:.5f+.5f*dx,beam?.5f:.5f+.5f*dy,soot},
                unsigned((beam?174:255)*(1-r)+.5f));
            if(!(mark&0xff0000)) continue;
            if(!tile) {
                if(ash.size()>=0xffff) {++rejected;return ashVersion!=before;}
                ash.push_back({index,0,{}});
                tile=&ash.back();
                address|=Pixel(ash.size())<<16;
                directoryVersion=++revision;
            }
            auto& pixel=tile->pixels[j*AshSide+i];
            // A/B rank the burn. Break equal ranks consistently with R/G
            // so overlapped strikes replay identically in any save order.
            if(mark<=pixel) continue;
            pixel=mark;
            if(tile->version<=before) tile->version=ashVersion=++revision;
        }
    }
    return ashVersion!=before;
}

float Surface::burnAt(Vec p) const {
    // A submerged stain is only pigment. It cannot consume a tree.
    if(!contains(p.x,p.y) || wet(cell(p.y)*cellsX+cell(p.x))) return 0;
    const int x=cell(p.x)/Cells,y=cell(p.y)/Cells;
    const auto entry=directory[y*width+x]>>16;
    if(!entry) return 0;
    const int u=int((p.x-world(x*Cells))*(AshInterior/Size))+1;
    const int v=int((p.y-world(y*Cells))*(AshInterior/Size))+1;
    return ((ash[entry-1].pixels[v*AshSide+u]>>16)&255)/255.f;
}

void Surface::setSnow(bool enabled,int now) {
    if(snow==enabled) return;
    snow=enabled;
    // Only the tint of old tread marks changes. Recompose their pages from
    // the cached stamps, including any darker soil beneath the tyre path.
    for(auto& p:pages) if(p.index>=0)
        for(const auto& stamp:p.stamps) if(stamp.kind==Track) {
            p.nextFade=now;dirty=true;
            break;
        }
    update(now);
}

void Surface::update(int now) {
    if(bends.raster()) bends.maps[bends.current].version=++revision;
    if(!dirty && now<next) return;
    dirty=false;next=INT_MAX;
    for(unsigned n=0;n<pages.size();++n) {
        auto& page=pages[n];
        if(page.index<0) continue;
        if(now>=page.nextFade) {
            // A fading or removed brush can uncover older marks underneath.
            // Reapply the whole stack in insertion order only in this case.
            page.applied=0;
            auto& marks=page.stamps;
            marks.erase(std::remove_if(marks.begin(),marks.end(),[&](const Brush& m){
                if(now<m.end()) return false;
                cacheBytes-=m.ink.capacity()*sizeof(Ink);
                return true;
            }),marks.end());
            if(marks.empty()) {
                directory[page.index]&=0xffff0000u;page.index=-1;
                directoryVersion=++revision;
                --occupied;
                free.push_back(n);
                continue;
            }
        }
        if(now>=page.due() || page.applied!=page.stamps.size()) raster(page,now);
        next=std::min(next,page.due());
    }
    if(!occupied && !pages.empty()) {
        pages.clear();free.clear();
        if(pages.capacity()>64) std::vector<Page>().swap(pages);
    }
}

void Surface::paint(int index,const Stamp& m) {
    scratch.clear();
    const float ox=world(index%width*Cells)-Step*.5f;
    const float oy=world(index/width*Cells)-Step*.5f;
    const bool box=m.kind==Foundation || m.kind==Clearing;
    const float rx=box?m.radius:m.radius+fabsf(m.dir.x*m.length);
    const float ry=box?m.length:m.radius+fabsf(m.dir.y*m.length);
    // Sample centers are on an integer grid plus half a texel. Intersect it
    // with the terrain once, including the one-texel gutter on all four sides.
    constexpr int scale=Interior/Cells;
    static_assert(scale*Cells==Interior);
    const int tx=index%width*Interior-1,ty=index/width*Interior-1;
    const int x0=std::max({0,-tx,int(ceilf((m.p.x-rx-ox)/Step))});
    const int y0=std::max({0,-ty,int(ceilf((m.p.y-ry-oy)/Step))});
    const int x1=std::min({Side-1,(cellsX-1)*scale-1-tx,int(floorf((m.p.x+rx-ox)/Step))});
    const int y1=std::min({Side-1,(cellsY-1)*scale-1-ty,int(floorf((m.p.y+ry-oy)/Step))});
    if(x0>x1 || y0>y1) return;
    AshGrid ashTile;
    if(m.kind==Burn || m.kind==Blast || m.kind==Scorch) ashTile.prepare(x0,x1,y0,y1,ox,oy);
    const int worldX=tx-border*scale,worldY=ty-border*scale;
    for(int j=y0;j<=y1;++j) for(int i=x0;i<=x1;++i) {
        const float x=ox+Step*i,y=oy+Step*j;
        const int cell=((ty+j)/scale)*cellsX+(tx+i)/scale;
        if(!markable(cell,m.kind==Blast)) continue;
        float ax=x-m.p.x,ay=y-m.p.y;
        Vec dir=m.dir;
        float bend,soot;
        if(m.kind==Foundation || m.kind==Clearing) {
            if(fabsf(ax)>m.radius || fabsf(ay)>m.length) continue;
            bend=.98f;soot=.36f;
        } else if(m.kind==Gust) {
            float r=sqrtf(length2(ax,ay));
            if(r>=m.radius) continue;
            if(r>.001f) dir={ax/r,ay/r,0};
            bend=.85f*art::smooth((1-r/m.radius)*4);
            soot=0;
        } else if(m.kind==Track || m.kind==Trunk) {
            float along=ax*dir.x+ay*dir.y;
            float beyond=along-std::clamp(along,-m.length,m.length);
            float across=ay*dir.x-ax*dir.y;
            float dist=sqrtf(length2(beyond,across))/m.radius;
            if(dist>=1) continue;
            bend=art::smooth((1-dist)*2.8f);
            float lug=fmodf(fabsf(x*dir.x+y*dir.y+across*.32f),3.2f);
            soot=(m.kind==Track?(lug<1.65f?.67f:.43f):.28f)*bend;
        } else {
            const float r=sqrtf(length2(ax,ay));
            if(r>=m.radius) continue;
            if(r>.001f) dir={ax/r,ay/r,0};
            float irregular=art::randomAt(worldX+i,worldY+j,13);
            float ash=ashTile.at(i,j);
            float d=r/m.radius+.18f*irregular+.18f*(ash-.5f);
            bend=art::smooth((1.035f-d)*3.7f);
            soot=(.52f+.24f*irregular+.24f*ash)*art::smooth((.99f-d)*2.8f);
            // A blast leaves disturbed sediment on the bed for the same
            // lifetime as the adjoining sand. Only dry ground bends.
            soot*=shoreWeight(cell,x,y,m.kind==Blast);
            if(wet(cell)) bend=0;
            if(m.kind==Scorch) {
                // Preserve unburned blades and soil variation between passes.
                float fuel=.26f+.65f*ash+.09f*irregular;
                soot*=fuel;
                bend*=.24f+.75f*fuel;
            }
        }
        if(bend<=0 && soot<=0) continue;
        scratch.push_back({uint16_t(j*Side+i),uint16_t(bend*bend*(127*127)),
                           int8_t(direction(127*bend*dir.x)),int8_t(direction(127*bend*dir.y)),
                           uint8_t(soot*255+.5f),uint8_t(bend*.72f*255+.5f)});
    }
}

void Surface::raster(Page& page,int now) {
    // RGB holds bend and soot for many seconds. A cooling fire only changes
    // the maximum heat in A, except that 255 always denotes a foundation.
    // Keep prior RGB while the stack is append-only, even on a replay seek.
    const bool cooling=now>=page.nextHeat;
    std::array<Pixel,Side*Side> pixels;
    if(!page.applied) pixels.fill(Neutral);
    else if(cooling) {
        for(size_t i=0;i<pixels.size();++i) {
            const Pixel p=page.pixels[i];
            pixels[i]=(p>>24)==255?p:p&0xffffff;
        }
    } else pixels=page.pixels;
    page.nextFade=page.nextHeat=INT_MAX;
    for(unsigned k=0;k<page.stamps.size();++k) {
        const auto& m=page.stamps[k];
        const int age=now-m.birth;
        float fade=1,heat=0;
        if(m.kind!=Foundation) {
            const int hold=Hold[m.kind],life=Life[m.kind];
            if(age<hold) page.nextFade=std::min(page.nextFade,m.birth+hold);
            else {
                // Align changes to common simulation ticks. Changes to several
                // overlapping burns then need only one rebuild of this page.
                // A replay seek and a frame-by-frame run must agree bit for bit.
                fade=art::smooth(float(life-(age-now%6))/(life-hold));
                page.nextFade=std::min({page.nextFade,now+6-now%6,m.end()});
            }
            if(m.kind==Burn && age<100) {
                heat=art::smooth((100-age+now%3)/58.f);
                if(age>=42) page.nextHeat=std::min({page.nextHeat,now+3-now%3,m.birth+100});
                else page.nextHeat=std::min(page.nextHeat,m.birth+42);
            }
        }
        const bool existing=k<page.applied;
        if(existing && (!cooling || heat==0)) continue;
        if(!m.cached) paint(page.index,m);
        const auto& ink=m.cached?m.ink:scratch;
        auto glow=[heat](unsigned v) {return heat==1?v:unsigned(v*heat+.5f);};
        if(existing) {
            for(const auto& sample:ink) {
                auto& pixel=pixels[sample.offset];
                pixel=std::max(pixel,(pixel&0xffffff)|(glow(sample.glow)<<24));
            }
            continue;
        }
        if(m.kind==Foundation) {
            for(const auto& sample:ink) pixels[sample.offset]=0xff008080;
            continue;
        }
        // Before fading starts the cached bytes are already final.
        const bool held=fade==1;
        // Pressure still flattens blades. Compressing powder exposes much
        // less soil than melting it, and cannot paint over an older scar.
        const float stain=((snow || m.onSnow) && m.kind==Track)?.21f*fade:fade;
        for(const auto& sample:ink) {
            auto& pixel=pixels[sample.offset];
            if((pixel>>24)==255) continue;
            int r=int(pixel&255)-128,g=int((pixel>>8)&255)-128;
            if((held?sample.power:sample.power*fade*fade)>=r*r+g*g) {
                r=held?sample.x:direction(sample.x*fade);
                g=held?sample.y:direction(sample.y*fade);
            }
            unsigned b=std::max((pixel>>16)&255u,stain==1?sample.soot:unsigned(sample.soot*stain+.5f));
            unsigned a=pixel>>24;
            if(heat>0) a=std::max(a,glow(sample.glow));
            pixel=unsigned(r+128)|(unsigned(g+128)<<8)|(b<<16)|(a<<24);
        }
    }
    page.applied=unsigned(page.stamps.size());
    if(page.version && pixels==page.pixels) return;
    page.previous=page.version;
    // Track a single dirty box per page. An uploader that skipped this
    // revision (e.g. an off-camera page) will request a full copy instead.
    if(page.previous) {
        page.x0=page.y0=Side;
        page.x1=page.y1=0;
        for(int y=0;y<Side;++y) {
            const auto* a=pixels.data()+y*Side;
            const auto* b=page.pixels.data()+y*Side;
            if(!std::memcmp(a,b,Side*sizeof(Pixel))) continue;
            page.y0=std::min(page.y0,y);page.y1=y+1;
            int left=0,right=Side;
            while(left<page.x0 && a[left]==b[left]) ++left;
            while(right>page.x1 && a[right-1]==b[right-1]) --right;
            page.x0=std::min(page.x0,left);
            page.x1=std::max(page.x1,right);
        }
    }
    page.version=++revision;
    page.pixels=pixels;
}

Pixel Surface::sample(Vec p) const {
    if(!contains(p.x,p.y)) return Neutral;
    const int x=cell(p.x)/Cells,y=cell(p.y)/Cells;
    auto addr=directory[y*width+x];
    if(!(addr&0xffff)) return Neutral;
    const auto& page=pages[slot(addr)];
    const int u=std::clamp(int((p.x-world(x*Cells))/Step)+1,1,Interior);
    const int v=std::clamp(int((p.y-world(y*Cells))/Step)+1,1,Interior);
    return page.pixels[v*Side+u];
}
} // namespace veg
