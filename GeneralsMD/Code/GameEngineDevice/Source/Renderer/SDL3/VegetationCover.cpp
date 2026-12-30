// One mesh per variant for every instance on the map.
#include "Vegetation/VegetationCover.h"
#include "W3DDevice/GameClient/ShrubArt.h"

namespace veg::artwork {
namespace {
namespace shrub=fp::ShrubArt;
Vec along(float a) { return {cosf(a),sinf(a),0}; }
constexpr unsigned Cell=256;
static_assert(2*Cell==ShrubSide && fp::ATLAS_SHRUB_LEAFY==8 &&
              fp::ATLAS_SHRUB_SCRUB==9 && fp::ATLAS_SHRUB_BERRY==10);
constexpr Pixel tiles[]={
#include "ShrubTiles.inc"
};
static_assert(std::size(tiles)==3*Cell*Cell);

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
        const bool stem=tile==shrub::leafTile && !leaves;
        const int k=tile==shrub::leafTile?3:tile-fp::ATLAS_SHRUB_LEAFY;
        p=p*(1.f/radius);
        const Vec n=art::normalized(Vec{p.x,p.y,.52f});
        vertices.push_back({p,n,colour(c,stem?0:255),
            ((k&1)*Cell+.5f+u*(Cell-1))/ShrubSide,((k>>1)*Cell+.5f+v*(Cell-1))/ShrubSide});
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
            const Pixel tint=colour(Vec{.86f,.52f,.91f}*(.65f+.40f*t),0);
            unsigned start=unsigned(body.vertices.size());
            for(Vec p:{a,mid-wing,mid+up*.044f,mid+wing})
                body.vertices.push_back({p,n,tint,0,0});
            body.quad(start,start+1,start+2,start+3);
        }
    }
}
} // namespace

std::vector<Pixel> shrubAtlas() {
    std::vector<Pixel> pixels(ShrubSide*ShrubSide);
    // Source atlas uses straight alpha. Renderer::texture filters premultiplied
    // colours before converting each mip back to a straight-alpha cutout.
    for(unsigned k=0;k<3;++k) for(unsigned y=0;y<Cell;++y) for(unsigned x=0;x<Cell;++x)
        pixels[((k>>1)*Cell+y)*ShrubSide+(k&1)*Cell+x]=premultiply(tiles[(y*3+k)*Cell+x]);
    Pixel* leaf=pixels.data()+Cell*(ShrubSide+1);
    shrub::bakeLeaf(leaf,ShrubSide);
    for(unsigned y=0;y<Cell;++y) for(unsigned x=0;x<Cell;++x) {
        Pixel& p=leaf[y*ShrubSide+x]; // The game generator packs ARGB.
        p=premultiply((p&0xff00ff00u)|((p&255)<<16)|((p>>16)&255));
    }
    return pixels;
}

// Arc each frond out of the crown. The blades taper to pointed ends and
// share the individual shrub leaf cutout rather than a green solid face.
Mesh fern() {
    Sink frond{{},{},1,true};
    constexpr Vec z{0,0,1};
    for(int i=0;i<7;++i) {
        const auto roll=[&](int k){return art::randomAt(i,k,814);};
        const Vec d=along(i*2.4f),side={-d.y,d.x,0};
        const float reach=.62f+.39f*roll(0),lift=.15f+.27f*roll(1),arc=.24f+.27f*roll(2);
        const Vec colour=Vec{.32f,.495f,.16f}*(.76f+.45f*roll(3));
        auto spine=[&](float t) {
            return d*(reach*t*(.52f+.48f*t))+z*(sinf(t*art::Tau*.5f)*arc+lift*t-.04f);
        };
        for(int j=0;j<8;++j) {
            const float t=j/8.f;
            const Vec a=spine(t),b=spine(t+.125f),rib=side*(.014f-.009f*t);
            unsigned start=unsigned(frond.vertices.size());
            for(auto p:{a-rib,a+rib,b+rib*.91f,b-rib*.91f})
                frond.vertices.push_back({p,z,veg::colour(colour*.82f,0),0,0});
            frond.quad(start,start+1,start+2,start+3);
            if(!j) continue;
            for(float sign:{-1.f,1.f}) {
                const float size=(.08f+.195f*sinf(t*art::Tau*.5f))*(.82f+.32f*roll(j+5));
                const Vec tip=b+side*(sign*size*(1-t*.45f))+d*(.095f*t)+z*(size*.16f);
                const Vec width=art::normalized(Vec{a.y-tip.y,tip.x-a.x,sign*.05f})*(size*.24f);
                start=unsigned(frond.vertices.size());
                for(int end=0;end<2;++end) for(float s:{-1.f,1.f})
                    frond.point((end?tip:a)+width*s,shrub::leafTile,.5f+.5f*s,float(end),
                                colour*(.74f+.51f*end+.18f*t),0,0);
                frond.quad(start,start+1,start+3,start+2);
            }
        }
    }
    return {std::move(frond.vertices),std::move(frond.indices)};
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
