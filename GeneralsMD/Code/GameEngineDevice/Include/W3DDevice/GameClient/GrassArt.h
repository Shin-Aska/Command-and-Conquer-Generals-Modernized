#pragma once

// Mesh and impostor generation for 3D Grass. All randomness is local to the
// terrain site. No renderer state or simulation random stream is touched.
#include "FoliagePlacement.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace FoliagePlacement {
namespace GrassArt {
constexpr float Tau=6.2831853f;
using Pixel=unsigned;

struct Vec {
    float x, y, z;
    Vec operator*(float s) const { return {x*s, y*s, z*s}; }
    Vec operator+(Vec b) const { return {x+b.x, y+b.y, z+b.z}; }
    Vec operator-(Vec b) const { return {x-b.x, y-b.y, z-b.z}; }
};
inline Vec normalized(Vec a) {
    return a*(1.f/(std::max)(.00001f,sqrtf(a.x*a.x+a.y*a.y+a.z*a.z)));
}
inline float randomAt(int i,int j,int seed) { return unit(hash(i,j,seed)); }
inline float smooth(float x) { x=std::clamp(x,0.f,1.f); return x*x*(3-2*x); }
inline float patch(float x,float y,int salt) {
    const int i=int(floorf(x)), j=int(floorf(y));
    const float u=smooth(x-i), v=smooth(y-j);
    return (randomAt(i,j,salt)*(1-u)+randomAt(i+1,j,salt)*u)*(1-v)
         + (randomAt(i,j+1,salt)*(1-u)+randomAt(i+1,j+1,salt)*u)*v;
}

struct Shape {
    float height,width,lean,density;
    Vec root,tip;
};
constexpr Shape styles[]={
    {}, // NO_BLADES
    {1.38f,1.75f,1.45f,.72f,{.09f,.165f,.055f},{.38f,.63f,.32f}}, // woodland
    {.56f,1.07f,.8f,1.14f,{.185f,.34f,.10f},{.59f,.81f,.36f}}, // turf
    {1.12f,.90f,1.1f,.95f,{.16f,.26f,.055f},{.59f,.71f,.25f}}, // flowers
    {2.04f,.83f,.64f,.92f,{.20f,.24f,.065f},{.78f,.78f,.34f}}, // tall field
    {1.23f,.86f,1.33f,.63f,{.40f,.26f,.09f},{.99f,.83f,.46f}}, // dry grass
    {2.2f,1.f,1.f,.98f,{.095f,.16f,.04f},{.49f,.68f,.24f}}, // planted rows
};
static_assert(sizeof(styles)/sizeof(Shape)==ROW_CROP+1);

// In the top left 128x128 tile the right half holds a seed head. On the
// left the flower sits above two strips of grass. Leave the origin neutral
// for stems. The shader multiplies by 1.45, so 176 is unit modulation.
constexpr int atlasSide=256, tileSide=atlasSide/2;
struct UV {
    float u,v;
    bool blade() const { return u<64.f/atlasSide && v>=48.f/atlasSide && v<.5f; }
};
struct Vertex {
    Vec p;
    float facing,tip;
    Vec light;
    UV uv{};
    // The expanded mesh has only one UV pair. Use the unused diffuse
    // alpha for the sun cosine, reserving 255 for parts without blade glint.
    unsigned facingByte() const {
        if(!uv.blade()) return 255;
        return unsigned(127.5f+127.f*std::clamp(facing+.26f,-1.f,1.f));
    }
};
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<unsigned> indices;
    void quad(unsigned a,unsigned b,unsigned c,unsigned d) {
        indices.insert(indices.end(),{a,b,c,a,c,d});
    }
};

inline Pixel pigment(float r,float g,float b,bool opaque) {
    auto byte=[](float c) {return unsigned(255.f*std::clamp(c,0.f,1.f)+.5f);};
    return (opaque?0xff000000u:0u) | (byte(r)<<16) | (byte(g)<<8) | byte(b);
}
namespace Blade {
inline UV bladeUV(unsigned variant,float side,float t) {
    const float middle=16.f+32.f*(variant&1);
    return {(middle+side*((variant&2)?-14.f:14.f))/atlasSide,(56.f+56.f*t)/atlasSide};
}
inline UV seedUV(float side,float t) {
    return {(96.f+24.f*side)/atlasSide,(16.f+96.f*t)/atlasSide};
}
inline UV flowerUV(float x,float y) {
    return {(40.f+17.f*x)/atlasSide,(24.f+17.f*y)/atlasSide};
}
inline Pixel flowerPixel(int x,int y) {
    if(x<16) return 0xffb0b0b0u;
    const float u=(x-39.5f)/17.f,v=(y-23.5f)/17.f;
    const float r=sqrtf(u*u+v*v), phase=atan2f(v,u)*5/Tau;
    const float angle=(phase-roundf(phase))*Tau/5;
    const float along=(r*cosf(angle)-.56f)/.425f,side=r*sinf(angle)/.277f;
    const float grain=randomAt(x,y,751)-.5f;
    const bool petal=along*along+side*side<1+.09f*grain;
    const float light=.62f+.10f*r+.048f*cosf(23*angle)+.10f*grain;
    if(r<.25f+.05f*grain) return pigment(.66f+.29f*grain,.46f+.23f*grain,.16f,true);
    return pigment(light,light,light*.96f,petal || r<.32f);
}
inline Pixel bladePixel(int x,int y) {
    const int tile=x/32;
    const float u=(x%32-15.5f)/14.f,t=(y-55.5f)/56.f;
    // The two sides of the central crease catch different amounts of light.
    // Elongated fibres follow it all the way up the narrowing triangle.
    const float ridge=u+.035f*sinf(8*t+tile*3.f);
    const float rib=1-smooth(fabsf(ridge)/.13f);
    const float fold=smooth(.5f+ridge*5)-.5f;
    const float streak=patch(12*ridge,2*t,710+tile)-.5f;
    const float fleck=patch(4*u,12*t,720+tile)-.5f;
    const float grain=randomAt(x,y,730)-.5f;
    const float tone=.66f+.18f*fold+.18f*rib+.23f*streak+.12f*fleck+.06f*grain;
    const float dry=smooth((t-(tile?.68f:.93f))*3.8f);
    return pigment(tone+.06f*fleck+.09f*dry,tone+.012f,tone-.07f*fleck-.06f*dry,true);
}
inline Pixel seedPixel(int x,int y) {
    const float u=(x-95.5f)/24.f,t=(y-15.5f)/96.f;
    // Alternating, upward-pointing grains on a slender stem. Keep the
    // pigment outside the silhouette so filtered tips stay warm.
    bool solid=fabsf(u)<.095f*(1-.7f*t);
    float light=.53f;
    for(int k=0;k<12;++k) {
        const float base=.035f+.066f*k, h=(t-base)/.205f;
        if(h<0 || h>1) continue;
        const float size=(std::min)({1.f,(base+.07f)*4.f,(1-base)*1.45f});
        const float r=(k&1?u:-u)/size-.04f-.54f*h;
        const float width=.26f*sqrtf(4*h*(1-h));
        if(fabsf(r)>width) continue;
        solid=true;
        light=.48f+.19f*h+.12f*(1-fabsf(r)/.26f)+.07f*randomAt(k,0,740);
    }
    light+=.12f*(randomAt(x,y,741)-.5f);
    return pigment(light,light*.95f,light*.81f,solid && t>=0 && t<=1);
}
}

inline void flowerHead(Mesh& grass,Vec center,float radius,unsigned tint,float angle) {
    constexpr Vec petals[]={{1,.97f,.83f},{1,.73f,.13f},{.77f,.63f,.98f},{1,.96f,.89f}};
    const Vec color=petals[tint%4];
    const Vec u{cosf(angle),sinf(angle),.34f},v{-sinf(angle),cosf(angle),-.25f};
    const unsigned first=unsigned(grass.vertices.size());
    auto add=[&](float x,float y,float lift,Vec c) {
        const Vec p=center+(u*x+v*y+Vec{0,0,lift})*radius;
        grass.vertices.push_back({p,0,0,c,Blade::flowerUV(x,y)});
    };
    add(0,0,.18f,{1,.73f,.13f});
    for (int k=0;k<5;++k) {
        const float a=Tau*k/5;
        const float c=cosf(a),s=sinf(a);
        // Start between adjacent petals so both sides of the cutout fit.
        add(.275f*c+.20f*s,.275f*s-.20f*c,0,color*.74f+Vec{1,.68f,.13f}*.26f);
        add(c-.54f*s,s+.54f*c,.15f,color);
        add(c+.54f*s,s-.54f*c,.15f,color*.93f);
        const unsigned p=first+1+3*k,q=first+1+3*((k+1)%5);
        grass.indices.insert(grass.indices.end(),{first,p,q,p,p+1,p+2,p,p+1,q});
    }
}

inline void stalk(Mesh& grass,Vec base,Vec side,Vec head,bool flower,unsigned seed) {
    const Vec stem{.31f,.39f,.095f}, tip{.77f,.71f,.31f};
    unsigned k=unsigned(grass.vertices.size());
    grass.vertices.push_back({base-side,0,0,stem});
    grass.vertices.push_back({base+side,0,0,stem});
    grass.vertices.push_back({head+side*.55f,0,0,tip});
    grass.vertices.push_back({head-side*.55f,0,0,tip});
    grass.quad(k,k+1,k+2,k+3);
    if (flower) {
        flowerHead(grass,head,.32f+.19f*unit(seed),seed>>8,Tau*unit(seed));
    } else {
        const Vec axis=normalized(head-base), across=side*(2.4f+1.65f*unit(seed));
        const Vec middle=head+axis*.39f;
        const Vec straw{.96f,.84f,.51f};
        k+=4;
        grass.vertices.push_back({head,0,0,tip,Blade::seedUV(0,0)});
        grass.vertices.push_back({middle+across,0,0,straw,Blade::seedUV(1,.38f)});
        grass.vertices.push_back({head+axis*(.83f+.49f*unit(seed)),0,0,{1,.93f,.66f},Blade::seedUV(0,1)});
        grass.vertices.push_back({middle-across,0,0,straw,Blade::seedUV(-1,.38f)});
        grass.quad(k,k+1,k+2,k+3);
    }
}

// Six leaves share one root. Two cross sections give each leaf a folded
// midrib and rounded shoulders. The outer leaves spread, the heart stands up.
// The instanced vertex shader uses the same layout and site seeds.
namespace Crop {
constexpr int leaves=6, vertices=8;
constexpr unsigned indices[]={0,1,2, 0,2,3, 1,4,5, 1,5,2, 2,5,6, 2,6,3, 4,7,5, 5,7,6};
constexpr int indexCount=leaves*sizeof(indices)/sizeof(indices[0]);

// Three leaf variations. Keep the pigment past the cutout so mips have no dark halo.
inline Pixel leafPixel(int x,int y) {
    const int tile=x/tileSide+2*(y/tileSide);
    const float u=((x%tileSide+.5f)/tileSide-.5f)/.4f;
    const float t=((y%tileSide+.5f)/tileSide-.08f)/.72f;
    const float side=fabsf(u);
    const float broad=patch(3*u,8*t,500+tile)-.5f;
    const float fleck=patch(10*u,24*t,510+tile)-.5f;
    const float grain=randomAt(x,y,521)-.5f;
    // Veins leave the midrib at alternating heights and curl toward the tip.
    const float phase=(4.9f+.43f*tile)*t-side*(.73f+.53f*side)
        +(u>0?.38f:0.f)+.15f*broad+.045f*fleck;
    const float branch=1-smooth(fabsf(phase-roundf(phase))/.125f);
    const float rib=1-smooth(side/(.071f-.044f*t));
    const float edge=.04f+(.60f+.53f*t)*powf((std::max)(0.f,sinf(.5f*Tau*t)),.63f)
        *smooth(t/.29f)+.028f*sinf(Tau*phase)+.055f*fleck;
    const float margin=smooth((side-edge+.13f)*8.f);
    const float vein=.39f*rib+.29f*branch*(1-.67f*side);
    const float tone=.66f+.24f*broad+.15f*fleck+.11f*grain
        -.044f*sinf(Tau*phase)+.07f*margin;
    return pigment(tone+vein+.10f*broad-.024f,tone+.74f*vein+.025f,
                   tone+.90f*vein-.13f*broad+.05f,t>=0 && t<=1 && side<edge);
}

// Match the leaf coordinates in the instanced shader. The mesh extends a
// little beyond the cutout so the tip can round off between vertices.
inline UV leafUV(unsigned tile,float across,float along) {
    return {((tile&1)+.5f+.4f*across)*.5f, ((tile>>1)+.08f+.72f*along)*.5f};
}

inline void grow(Mesh& mesh,int i,int j,Vec anchor,float height,Vec root,Vec tip,Vec sun) {
    const float spin=randomAt(i,j,36);
    const unsigned seed=unsigned(i)*0x8da6b343u ^ unsigned(j)*0xd8163841u;
    for(int k=0;k<leaves;++k) {
        const float angle=Tau*(spin+k*.382f+.04f*randomAt(i,j,41+k));
        const Vec dir{cosf(angle),sinf(angle),0},side{-dir.y,dir.x,0};
        const float lift=(k<4?.05f:.70f)+.25f*randomAt(i,j,51+k);
        const float h=height*(.86f+.26f*randomAt(i,j,61+k));
        const float reach=h*(1.12f-.72f*lift);
        const float width=h*(.31f+.10f*randomAt(i,j,71+k));
        const float light=.82f+.27f*randomAt(i,j,91+k);
        const float facing=(sun.z-(dir.x*sun.x+dir.y*sun.y)*lift)*.52f-.24f;
        const unsigned first=unsigned(mesh.vertices.size());
        const unsigned tile=1+(seed+k)%3;
        auto point=[&](Vec p,float across,float along,Vec colour) {
            const UV uv=leafUV(tile,across,along);
            mesh.vertices.push_back({p,0,0,colour*(light*(1+.38f*facing)),uv});
        };
        point(anchor,0,0,root);
        for(int band=0;band<2;++band) {
            const Vec mid=anchor+dir*(reach*(band?.78f:.39f))+Vec{0,0,h*(band?.59f+.29f*lift:.41f+.12f*lift)};
            const Vec colour=band ? root*.09f+tip*.91f : root*.44f+tip*.56f;
            const Vec span=side*(width*(band?.83f:1.f));
            const float t=band?.79f:.35f;
            point(mid-span,-1,t,colour*.91f);
            point(mid+Vec{0,0,h*.08f},0,t,colour*1.04f);
            point(mid+span,1,t,colour);
        }
        point(anchor+dir*reach+Vec{0,0,h*(.42f+.65f*lift)},0,1.16f,tip);
        for(unsigned n:indices) mesh.indices.push_back(first+n);
    }
}
}

inline Pixel atlasPixel(int x,int y) {
    if(x>=tileSide || y>=tileSide) return Crop::leafPixel(x,y);
    if(x>=64) return Blade::seedPixel(x,y);
    return y<48 ? Blade::flowerPixel(x,y) : Blade::bladePixel(x,y);
}
inline std::vector<Pixel> bladeAtlas() {
    std::vector<Pixel> pixels(atlasSide*atlasSide);
    for(int y=0;y<atlasSide;++y) for(int x=0;x<atlasSide;++x)
        pixels[y*atlasSide+x]=atlasPixel(x,y);
    return pixels;
}

// Reuse the real blade geometry for both the close mesh and the distant tuft textures.
inline void growClump(Mesh& grass,int kind,int i,int j,Vec anchor,float height,
               Vec rootColor,Vec tipColor,bool heads,float flowers,Vec sun={-.55f,-.31f,.78f}) {
    if(kind==ROW_CROP) return Crop::grow(grass,i,j,anchor,height,rootColor,tipColor,sun);
    const auto& style=styles[kind];
    const auto [x,y,rootZ]=anchor;
    const int count=5+(kind==DRY_GRASS ? 2 : 0);
    for (int k=0;k<count;++k) {
        const float a=Tau*(randomAt(i,j,36)+k*.382f+.10f*randomAt(i,j,41+k));
        const float c=cosf(a),s=sinf(a);
        const float h=height*(.50f+.68f*randomAt(i,j,51+k));
        const float r=.33f*randomAt(i,j,61+k),w=(.10f+.09f*randomAt(i,j,71+k))*style.width;
        const float lean=h*(.14f+.42f*randomAt(i,j,81+k))*style.lean;
        const Vec base{x+r*c,y+r*s,rootZ};
        const Vec side{-s*w,c*w,0};
        const unsigned variant=hash(i,j,91+k);
        const float brightness=.80f+.34f*unit(variant);
        const Vec root=rootColor*brightness,tip=tipColor*brightness;
        const Vec normal=normalized({-c*h,-s*h,lean});
        const float facing=sun.x*normal.x+sun.y*normal.y+sun.z*normal.z-.26f;
        unsigned n=unsigned(grass.vertices.size());
        grass.vertices.push_back({base+side,facing,0,root,Blade::bladeUV(variant,1,0)});
        grass.vertices.push_back({base-side,facing,0,root,Blade::bladeUV(variant,-1,0)});
        // Two bent blades give the clump its silhouette. Keep the rest
        // single triangles, including in the texture baked for the field.
        if ((kind==WOODLAND && k<2) || (kind==TALL_FIELD && randomAt(i,j,112+k)<.4f)) {
            const Vec mid=base+Vec{lean*c*.23f,lean*s*.23f,h*.66f};
            const Vec color=root*.31f+tip*.69f;
            grass.vertices.push_back({mid+side*.69f,facing,.48f,color,Blade::bladeUV(variant,.69f,.66f)});
            grass.vertices.push_back({mid-side*.69f,facing,.48f,color,Blade::bladeUV(variant,-.69f,.66f)});
            grass.quad(n,n+1,n+3,n+2);
            n+=2;
        }
        grass.vertices.push_back({base+Vec{lean*c,lean*s,h},facing,1,tip,Blade::bladeUV(variant,0,1)});
        grass.indices.insert(grass.indices.end(),{n,n+1,n+2});
    }
    const bool flower=kind==FLOWERS;
    if (!heads || (!flower && kind!=TALL_FIELD && kind!=DRY_GRASS)) return;
    const float chance=flower ? (.035f+.45f*flowers) : (kind==TALL_FIELD ? .48f : .13f);
    if (randomAt(i,j,106)<chance) {
        const float angle=Tau*randomAt(i,j,107),c=cosf(angle),s=sinf(angle);
        const float h=height*(1.13f+.33f*randomAt(i,j,108));
        const Vec base{x,y,rootZ};
        stalk(grass,base,Vec{-s,c,0}*.047f,base+Vec{c*h*.2f,s*h*.2f,h},
              flower,hash(i,j,109));
    }
}

// Bake a few views of each grass type once. The empty pixels stay black,
// so ordinary mip generation averages premultiplied colour and coverage.
namespace Tufts {
constexpr int size=64,variants=8;
// Row zero holds one crop plant per card. The last two rows of the
// existing 8 by 8 atlas have their own silhouettes.
// The right half of Meadow has seed heads, the left half has bare tips.
constexpr int Meadow=DRY_GRASS+1, Fine=Meadow+1, layers=(Fine+1)*variants;
constexpr Vec meadowTip{.535f,.738f,.302f};
constexpr float width=3.75f;
inline int rowFor(int kind) { return kind==ROW_CROP ? 0 : kind; }

// One unused float per corner. The integer part holds X in 1/64 units,
// the fraction holds Y in [-4,4). Decoded by the grass vertex shader.
inline float packOffset(float dx,float dy) {
    return floorf(dx*64.f+.5f) + (.5f+dy*.125f);
}

inline float scale(int kind) { return kind==TALL_FIELD ? 1.87f : kind==FLOWERS || kind==DRY_GRASS ? 1.72f : 1.48f; }

inline float growTuft(Mesh& mesh,int layer) {
    const int kind=layer/variants;
    if(kind==0) {
        const auto& crop=styles[ROW_CROP];
        Crop::grow(mesh,layer,0,{0,0,0},1.62f,crop.root,crop.tip,{-.55f,-.31f,.78f});
        return 1.62f*scale(ROW_CROP);
    }
    const auto& style=styles[kind];
    const float h=(kind==TURF ? 2.5f : 2.f)*style.height;
    for (int n=0;n<8;++n) {
        const int seed=layer*13+n;
        const auto value=[&](int salt){return randomAt(seed,layer,salt);};
        const float x=.36f*(n-3.5f)+.46f*(value(11)-.5f);
        // Stagger the roots and taper the outside stems. Even short turf
        // should form irregular patches rather than lines of equal height.
        const float base=h*(.50f*value(12)-.15f);
        const float stem=h*(.81f+.45f*value(13)-.15f*x*x);
        growClump(mesh,kind,seed,layer,{x,0,base},stem,
                  style.root*.82f+style.tip*.15f,style.tip,true,layer%variants>=variants/2 ? 1.f : 0.f);
    }
    return h*scale(kind);
}

inline float growMeadow(Mesh& mesh,int layer) {
    const bool fine=layer/variants==Fine;
    const bool seeded=!fine && layer%variants>=variants/2;
    const float h=fine?1.65f:3.25f;
    const int stems=fine?11:9;
    for(int n=0;n<stems;++n) {
        const int key=layer*103+7*n;
        auto rnd=[&](int salt){return randomAt(key,layer,salt);};
        const float x=3.06f*((n+rnd(11))/stems-.5f);
        const Vec base{x,.30f*(rnd(14)-.5f),h*(.36f*rnd(13)-.145f)};
        const float tall=h*(.83f+.49f*rnd(12)-.133f*x*x);
        const float drift=(rnd(25)-.48f)*.39f;
        const float tint=.8f+.28f*rnd(35);
        const Vec low=Vec{.137f,.237f,.066f}*tint, high=meadowTip*tint;
        // A wide foot and a narrower middle give each blade an arched tip.
        for(int k=0;k<5;++k) {
            const float d=(rnd(28+k)-.5f)*1.25f;
            const float above=tall*(.62f+.59f*rnd(44+k));
            const float w=(fine?.065f:.082f)+.06f*rnd(57+k);
            const float reach=(drift+d*.55f)*above;
            const Vec foot=base+Vec{d*.23f,0,0};
            const float glow=.76f+.37f*rnd(85+k);
            const unsigned f=unsigned(mesh.vertices.size());
            auto add=[&](float dx,float dz,Vec colour) {
                mesh.vertices.push_back({foot+Vec{dx,0,dz},0,0,colour*glow});
            };
            add(-w,0,low);
            add(w,0,low);
            add(reach*.26f+w*.70f,above*.65f,low*.33f+high*.67f);
            add(reach*.26f-w*.70f,above*.65f,low*.33f+high*.67f);
            add(reach,above,high*1.08f);
            mesh.quad(f,f+1,f+2,f+3);
            mesh.indices.insert(mesh.indices.end(),{f+3,f+2,f+4});
        }
        if(seeded && rnd(61)>.43f) {
            const Vec p=base+Vec{.12f+.42f*drift,0,tall*1.13f};
            const Vec side{.042f,0,0}, axis{.21f+.11f*drift,0,.72f+.33f*rnd(36)};
            const unsigned f=unsigned(mesh.vertices.size());
            auto add=[&](Vec v,Vec c,UV uv=UV{}){mesh.vertices.push_back({v,0,0,c,uv});};
            add(base-side,low);
            add(base+side,low);
            add(p+side,{.68f,.65f,.33f});
            add(p-side,{.68f,.65f,.33f});
            mesh.quad(f,f+1,f+2,f+3);
            add(p,{.75f,.62f,.25f},Blade::seedUV(0,0));
            add(p+axis*.36f+side*2.9f,{.93f,.77f,.43f},Blade::seedUV(1,.38f));
            add(p+axis,{.965f,.85f,.56f},Blade::seedUV(0,1));
            add(p+axis*.36f-side*2.9f,{.87f,.73f,.36f},Blade::seedUV(-1,.38f));
            mesh.quad(f+4,f+5,f+6,f+7);
        }
    }
    return h*1.78f;
}

inline std::vector<Pixel> bake(int layer) {
    Mesh mesh;
    const bool crop=layer/variants==0;
    const float extent=layer/variants>=Meadow ? growMeadow(mesh,layer) : growTuft(mesh,layer);
    // A small orthographic projection keeps the wind-blown tips and open
    // gaps between stems. It runs once when creating the atlas.
    for (auto& v:mesh.vertices) {
        v.p.x=(.5f+v.p.x/width)*size;
        v.p.y=(v.p.z+.26f*v.p.y)*size/extent;
        if(!crop) v.light=v.light*(1+.39f*v.facing+.13f*v.tip);
    }
    std::vector<Pixel> pixels(size*size);
    auto edge=[](Vec a,Vec b,float x,float y){return (x-a.x)*(b.y-a.y)-(y-a.y)*(b.x-a.x);};
    for (size_t i=0;i<mesh.indices.size();i+=3) {
        const auto& a=mesh.vertices[mesh.indices[i]];
        const auto& b=mesh.vertices[mesh.indices[i+1]];
        const auto& c=mesh.vertices[mesh.indices[i+2]];
        const float area=edge(a.p,b.p,c.p.x,c.p.y);
        if (fabsf(area)<.001f) continue;
        const int x0=(std::max)(0,int((std::min)({a.p.x,b.p.x,c.p.x})));
        const int x1=(std::min)(size-1,int((std::max)({a.p.x,b.p.x,c.p.x})));
        const int y0=(std::max)(0,int((std::min)({a.p.y,b.p.y,c.p.y})));
        const int y1=(std::min)(size-1,int((std::max)({a.p.y,b.p.y,c.p.y})));
        for (int y=y0;y<=y1;++y) for (int x=x0;x<=x1;++x) {
            const float u=edge(b.p,c.p,x+.5f,y+.5f)/area,v=edge(c.p,a.p,x+.5f,y+.5f)/area;
            if (u<0 || v<0 || u+v>1) continue;
            Vec color=a.light*u+b.light*v+c.light*(1-u-v);
            // Blades are only a pixel or two across in a tuft. Keep their
            // mean tint, but retain seed, flower and crop outlines.
            if(a.uv.u>0 && !a.uv.blade()) {
                const int tx=int(atlasSide*(a.uv.u*u+b.uv.u*v+c.uv.u*(1-u-v)));
                const int ty=int(atlasSide*(a.uv.v*u+b.uv.v*v+c.uv.v*(1-u-v)));
                const Pixel leaf=atlasPixel(tx,ty);
                if(!(leaf>>24)) continue;
                color=Vec{color.x*((leaf>>16)&255),color.y*((leaf>>8)&255),color.z*(leaf&255)}*(1.45f/255);
            }
            const float coverage=smooth((std::min)({x,size-1-x,size-1-y,y})/16.f);
            auto channel=[&](float f){return unsigned(std::clamp(f,0.f,1.f)*coverage*255+.5f);};
            pixels[y*size+x]=channel(1)<<24|channel(color.x)<<16|channel(color.y)<<8|channel(color.z);
        }
    }
    return pixels;
}
}


} // namespace GrassArt
} // namespace FoliagePlacement
