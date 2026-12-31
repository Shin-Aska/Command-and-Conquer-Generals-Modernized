// One mesh per variant for every instance on the map.
#include "Vegetation/VegetationCover.h"

namespace veg::artwork {
namespace {
namespace shrub=fp::ShrubArt;
Vec along(float a) { return {cosf(a),sinf(a),0}; }
static_assert(ShrubCell==256 && fp::ATLAS_SHRUB_LEAFY==8 &&
              fp::ATLAS_SHRUB_SCRUB==9 && fp::ATLAS_SHRUB_BERRY==10);
constexpr Pixel tiles[]={
#include "ShrubTiles.inc"
};
static_assert(std::size(tiles)==FirstPattern*ShrubCell*ShrubCell);

Pixel premultiply(Pixel p) {
    const unsigned a=p>>24;
    const auto channel=[&](int i){return (((p>>i)&255)*a+127)/255;};
    return a<<24|channel(16)<<16|channel(8)<<8|channel(0);
}

Vec normal(Vec a,Vec b) {
    Vec n{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
    return art::normalized(n*(n.z<0?-1.f:1.f));
}

// The shared builder emits three rows per shoot, then the stem. The cutout
// for individual leaves lives in our fourth tile. A bare stem is solid.
struct Sink {
    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;
    float radius;
    bool leaves;

    void point(Vec p,int tile,float u,float v,Vec c,float,float) {
        p=p*(1.f/radius);
        const Vec n=art::normalized(Vec{p.x,p.y,.52f});
        if(tile!=shrub::leafTile)
            vertices.push_back(coverPoint(p,n,colour(c),tile-fp::ATLAS_SHRUB_LEAFY,u,v));
        else if(leaves)
            vertices.push_back(plantPoint(p,n,c,Pattern::Broad,u,v));
        else
            vertices.push_back(plantPoint(p,n,c,Pattern::Fibre,u,v));
    }
    void quad(unsigned a,unsigned b,unsigned c,unsigned d) {
        for(auto i:{a,b,c,a,c,d}) indices.push_back(uint16_t(i));
    }
};

// Small racemes above the uppermost leaves. Keep a few highlights on the
// shaded side instead of tinting the whole shrub purple.
void flowers(Sink& body,unsigned shoots) {
    constexpr Vec up{0,0,1};
    for(unsigned i=0;i<shoots;++i) {
        if(i%3==1) continue;
        const Vec tip=body.vertices[i*shrub::bodyVertices+7].position;
        const Vec axis=art::normalized(tip+up*.9f);
        for(int k=0;k<9;++k) {
            const float t=k/9.f;
            const Vec d=along(2.4f*k+i);
            const Vec a=tip+axis*(t*.25f-.03f)+d*(.054f*(1-t));
            const Vec wing=Vec{-d.y,d.x,0}*(.052f-.022f*t);
            const Vec mid=a+d*.05f+axis*.042f;
            const Vec n=art::normalized(up+d);
            const Vec tint=Vec{.86f,.52f,.91f}*(.65f+.40f*t);
            unsigned start=unsigned(body.vertices.size());
            body.vertices.push_back(plantPoint(a,n,tint,Pattern::Fibre,.5f,0));
            body.vertices.push_back(plantPoint(mid-wing,n,tint,Pattern::Fibre,0,.5f));
            body.vertices.push_back(plantPoint(mid+up*.044f,n,tint,Pattern::Fibre,.5f,1));
            body.vertices.push_back(plantPoint(mid+wing,n,tint,Pattern::Fibre,1,.5f));
            body.quad(start,start+1,start+2,start+3);
        }
    }
}
} // namespace

std::vector<Pixel> shrubAtlas() {
    std::vector<Pixel> pixels(ShrubWidth*ShrubHeight);
    // Source atlas uses straight alpha. Renderer::texture filters premultiplied
    // colours before converting each mip back to a straight-alpha cutout.
    for(unsigned y=0;y<ShrubCell;++y) for(unsigned x=0;x<FirstPattern*ShrubCell;++x)
        pixels[y*ShrubWidth+x]=premultiply(tiles[y*FirstPattern*ShrubCell+x]);
    for(unsigned k=FirstPattern;k<ShrubColumns*2;++k) {
        Pixel* leaf=pixels.data()+ShrubCell*((k/ShrubColumns)*ShrubWidth+k%ShrubColumns);
        shrub::bakeLeaf(leaf,ShrubWidth,Pattern(k-FirstPattern),ShrubGuard);
        for(unsigned y=0;y<ShrubCell;++y) for(unsigned x=0;x<ShrubCell;++x) {
            Pixel& p=leaf[y*ShrubWidth+x]; // The game generator packs ARGB.
            p=premultiply((p&0xff00ff00u)|((p&255)<<16)|((p>>16)&255));
        }
    }
    return pixels;
}

Mesh regionalPlant(Model type,bool alternate,CoverDetail* detail);

Mesh shrub(Model type,unsigned& permanent,bool alternate,CoverDetail* detail) {
    if(detail) *detail={};
    if(type>=SeaOats && type<Fern) {
        Mesh mesh=regionalPlant(type,alternate,detail);
        permanent=detail && detail->ranges[0].count ? detail->ranges[0].count : unsigned(mesh.indices.size());
        return mesh;
    }

    // Fixed sites in the original generator give a mix of habits, from low
    // spreading shrubs to upright stems. Actual roots and yaw come from the map.
    constexpr int seeds[]={0,4,21,10,7,1,3,2,8};
    static_assert(std::size(seeds)==SeaOats-Bush);
    const bool arid=type>=Brush;
    unsigned char cell[fp::CELL_BYTES]={};
    fp::ShrubSite site(seeds[type-Bush],3,cell);
    Sink body{{},{},site.radius(),false},leaves{{},{},site.radius(),true};
    std::vector<unsigned> order;
    shrub::grow(body,leaves,order,site,Vec{},arid,[](float,float){return 0.f;});
    if(type==Lilac || type==LilacTall)
        flowers(body,unsigned(body.vertices.size())/shrub::bodyVertices);
    permanent=unsigned(body.indices.size());

    // Preserve the original shuffled prefix for zoom LOD. Tilt both halves
    // of each leaf separately so the fold catches light as the camera turns.
    for(unsigned first:order) {
        const auto base=unsigned(body.vertices.size());
        const auto* leaf=leaves.vertices.data()+first;
        const Vec dir=leaf[4].position-leaf[1].position;
        const Vec left=normal(dir,leaf[1].position-leaf[0].position);
        const Vec right=normal(dir,leaf[2].position-leaf[1].position);
        const Vec normals[]={left,art::normalized(left+right),right};
        for(int j=0;j<shrub::leafVertices;++j) {
            Vertex v=leaf[j];
            v.attrib=normals[j%3];
            body.vertices.push_back(v);
        }
        body.quad(base,base+1,base+4,base+3);
        body.quad(base+1,base+2,base+5,base+4);
    }
    return {std::move(body.vertices),std::move(body.indices)};
}

unsigned shrubIndices(unsigned body,unsigned count,float span) {
    const float detail=art::smooth((360.f-span)/240.f);
    return body+unsigned((count-body)/shrub::leafIndices*detail+.5f)*shrub::leafIndices;
}
} // namespace veg::artwork
