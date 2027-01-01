#pragma once

// One plant generator for the terrain renderer and the standalone preview.
// Mesh sinks own the vertex format. The body and the outer leaves can use
// separate textures, buffers and draw budgets without changing the shoots.
#include "FoliagePlacement.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace FoliagePlacement {
namespace ShrubArt {
constexpr float Tau=6.2831853f;
constexpr int leafTile=25;
constexpr int maxShoots=9, bodyVertices=15, bodyIndices=36;
constexpr int leafVertices=6, leafIndices=12;
using Leaves::smooth;
inline float randomAt(int x,int y,int key) { return unit(hash(x,y,key)); }

// The last two surfaces already have a mesh silhouette. Keep their entire
// tile opaque, including at the fold and at the coarse mesh's outer corners.
enum class Pattern { Broad, Needle, Pinna, Veined, Fibre };
constexpr int leafSide=256;
constexpr bool cutout(Pattern p) { return p<=Pattern::Pinna; }

// Bake in leaf space once. The large patches and veins survive mipmapping,
// while the smaller mottling disappears first as the camera pulls back.
inline void bakeLeaf(unsigned *pixels,int stride,Pattern pattern=Pattern::Broad,int guard=7) {
    const bool needle=pattern==Pattern::Needle, fern=pattern==Pattern::Pinna;
    const bool fibre=pattern==Pattern::Fibre;
    const int seed=313+int(pattern)*5;
    auto channel=[](float c){return unsigned(std::clamp(c,0.f,1.f)*255.f+.5f);};
    const int length=leafSide-2*guard-1;
    for (int y=0;y<leafSide;++y) {
        const float row=(y-guard)/float(length);
        const float t=std::clamp(row,0.f,1.f);
        const float arch=(std::max)(0.f,sinf(.5f*Tau*t));
        const float width=needle ? .85f*powf(arch,.53f)*(1.24f-.56f*t) :
                          fern ? .91f*powf(arch,.56f)*(1.26f-.62f*t) :
                          .9f*powf(arch,.74f)*(1.13f-.26f*t);
        for (int x=0;x<leafSide;++x) {
            const float u=2.f*(x-guard)/length-1.f;
            const float patch=shrubNoise(3.4f*u,7*t,seed)-.5f;
            const float fleck=shrubNoise(11*u,26*t,seed+1)-.5f;
            const float grain=randomAt(x,y,seed+2)-.5f;
            const float side=fabsf(u+.075f*arch*sinf(5*t)+.033f*patch);
            const float vein=(fern?8.4f:6.2f)*t-side*(.78f+.68f*side)
                +(u>0?.42f:0.f)+.14f*patch+.07f*fleck;
            const float rib=1-smooth(side/(.083f-.048f*t));
            const float branch=1-smooth(fabsf(vein-roundf(vein))/.13f);
            const float tooth=fern?.097f:needle?.009f:.035f;
            const float edge=width+tooth*sinf(Tau*vein)+.052f*fleck;
            const float rim=cutout(pattern)?smooth((side-edge+.12f)*9.f):0.f;
            const float streak=shrubNoise(17*u+patch,3*t,seed+3)-.5f;
            const float relief=needle || fibre ? .23f*streak+(needle?.21f*rib:0.f) :
                .34f*rib+.255f*branch*(1-.62f*side)-.052f*sinf(Tau*vein);
            const float tone=(fibre?.89f:.77f+.07f*t)+.25f*patch+.18f*fleck+.12f*grain
                +.065f*rim+relief;
            const float warmth=.13f*patch+.038f*rim+.065f*relief;
            const unsigned alpha=!cutout(pattern) || (row>0 && row<1 && fabsf(u)<1 && side<edge) ? 255 : 0;
            pixels[y*stride+x]=(alpha<<24)|(channel(tone+warmth)<<16)
                |(channel(tone-.014f)<<8)|channel(tone-.057f-warmth);
        }
    }
}

// The shaded inner leaves give the plant body even at tactical zoom. Give the
// exposed shoots their own stems and folded leaves, visible from any azimuth.
template<class Mesh, class Vec>
void spray(Mesh& mesh,Mesh& leaves,std::vector<unsigned>& leafStarts,Vec root,Vec out,float length,float height,float halfWidth,
           float twist,int tile,Vec tint,float phase,unsigned seed) {
    const Vec across{-out.y,out.x,0};
    const Vec normal=normalized(out+Vec{0,0,.78f});
    const float sun=std::clamp(.78f*normal.z-.55f*normal.x-.31f*normal.y,0.f,1.f);
    const auto shape=[&](float t) {
        return root+out*(length*t*(.52f+.48f*t))+Vec{0,0,height*t*(1.42f-.42f*t)};
    };
    const float bend=.31f*height+.13f*length;
    for (int row=0;row<3;++row) {
        const float t=row*.5f;
        const float v=row==0 ? .97f : row==1 ? .60f : .18f;
        const Vec mid=shape(t*.94f);
        for (int col=-1;col<=1;++col) {
            const float side=halfWidth*col;
            const Vec pos=mid+across*side+out*(side*twist*t)
                +Vec{0,0,t*(side*twist-.30f*fabsf(side))};
            const float light=(.63f+.40f*t+.10f*sun)*(1.f-.095f*abs(col)+.09f*col*twist);
            const unsigned n=unsigned(mesh.vertices.size());
            mesh.point(pos,tile,.5f+col*((seed&1) ? -.46f : .46f),v,tint*light,bend*t*t,phase);
            if (row && col>-1) mesh.quad(n-4,n-3,n,n-1);
        }
    }

    const bool dry=tile==ATLAS_SHRUB_SCRUB;
    const Vec bark{.26f,.19f,.095f};
    for (int segment=0;segment<3;++segment) {
        const float t=.38f+.31f*segment;
        const Vec side=across*(.026f*halfWidth*(1.45f-t));
        const unsigned n=unsigned(mesh.vertices.size());
        mesh.point(shape(t)-side,leafTile,.35f,.12f+.7f*t,bark,bend*t*t,phase);
        mesh.point(shape(t)+side,leafTile,.65f,.12f+.7f*t,bark,bend*t*t,phase);
        if (segment) mesh.quad(n-2,n-1,n+1,n);
    }
    const Vec leaf=dry ? Vec{.58f,.445f,.20f} : Vec{.33f,.468f,.156f};
    for (int k=0;k<8;++k) {
        const auto roll=[&](int salt){return randomAt(int(seed&65535),k,salt);};
        const float t=.44f+.079f*k;
        const float angle=2.40f*k+6.28f*twist+.5f*roll(448);
        const float size=halfWidth*(.31f+.27f*roll(449))*(dry ? .71f : 1.f);
        const Vec dir=normalized(out*(.39f+cosf(angle))+across*sinf(angle)+Vec{0,0,roll(450)-.16f});
        const Vec side=normalized(Vec{-dir.y,dir.x,roll(451)-.5f})*(size*(.23f+.14f*roll(452)));
        const float warmth=roll(455)-.5f;
        const Vec light=Vec{leaf.x*(1+.35f*warmth),leaf.y,leaf.z*(1-.38f*warmth)}
            *((.79f+.44f*roll(453)+.16f*sun)*(.55f+.64f*t));
        const float cup=.048f+.091f*roll(456), twist=.18f*(roll(457)-.5f);
        leafStarts.push_back(unsigned(leaves.vertices.size()));
        std::swap(leafStarts.back(),leafStarts[hash(seed&65535,k,454)%leafStarts.size()]);
        for (int end=0;end<=1;++end) for (int edge=-1;edge<=1;++edge) {
            const Vec p=shape(t)+dir*(size*end)+side*float(edge)
                -Vec{0,0,size*(cup*abs(edge)+end*twist*edge)};
            const float h=t+end*.045f;
            const float shade=(.71f+.55f*end)*(1.1f-.20f*abs(edge)+.09f*edge);
            leaves.point(p,leafTile,.5f+.5f*edge,float(end),light*shade,bend*h*h,phase);
        }
    }
}

template<class Mesh, class Vec, class Height>
void grow(Mesh& mesh,Mesh& leaves,std::vector<unsigned>& leafStarts,const ShrubSite& site,
          Vec origin,bool arid,Height ground) {
    const int tx=site.x,ty=site.y;
    const float wx=site.wx,wy=site.wy,tree=site.tree;
    const auto pick=[&](int key){ return site.pick(key); };
    const bool dry=site.dry(arid);
    const bool berries=!dry && !arid && pick(2)<.11f;
    const float radius=site.radius();
    const float height=radius*(1.05f+.60f*pick(4))*(dry ? .88f : 1.f);
    const float phase=Tau*(wx*.94f+wy*.342f)/220;
    const float yaw=site.tuft.yaw*4;
    const float warmth=.55f*pick(5)+.45f*shrubNoise(wx/35,wy/35,625);
    const Vec tint=Vec{.86f+.24f*warmth,1.f+.09f*warmth,1.23f-.20f*warmth}
        *((.91f+.18f*pick(6))*(1-.10f*tree));
    const int shoots=dry ? 5 : 7+int(pick(7)*3);
    for (int k=0;k<shoots;++k) {
        const int seed=16+8*k;
        const float angle=yaw+2.399963f*k+.44f*pick(seed);
        const Vec dir{cosf(angle),sinf(angle),0};
        const float reach=(k<3 ? .14f : .52f)+.39f*pick(seed+1);
        const float h=height*(1.1f-.43f*reach)*(.81f+.33f*pick(seed+2));
        const float width=radius*(.45f+.26f*pick(seed+3));
        Vec p=origin+dir*(radius*.19f*reach);
        p.z=ground(p.x,p.y)-.22f;
        const int tile=dry ? ATLAS_SHRUB_SCRUB :
            berries && k<2 ? ATLAS_SHRUB_BERRY : ATLAS_SHRUB_LEAFY;
        spray(mesh,leaves,leafStarts,p,dir,radius*reach,h,width,pick(seed+4)-.5f,tile,
              tint*(.91f+.19f*pick(seed+5)),phase+.28f*pick(seed+6),hash(tx,ty,seed+7));
    }
}

} // namespace ShrubArt
} // namespace FoliagePlacement
