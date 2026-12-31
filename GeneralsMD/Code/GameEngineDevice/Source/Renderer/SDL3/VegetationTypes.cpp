#include "Vegetation/VegetationTypes.h"

namespace veg {
// Each template is an index list. Vertex IDs 0..34 encode blade number and
// base/middle/tip. The remaining IDs address the stalk, grain or flower.
unsigned topology(int kind,int x,int y,bool heads,float flowers) {
    unsigned result=kind;
    if(kind==fp::WOODLAND) result|=3<<3;
    if(kind==fp::TALL_FIELD)
        for(int k=0;k<5;++k) if(art::randomAt(x,y,112+k)<.4f) result|=8u<<k;
    const float chance=kind==fp::FLOWERS?.035f+.45f*flowers:kind==fp::TALL_FIELD?.48f:
                       kind==fp::DRY_GRASS?.13f:0;
    if(heads && art::randomAt(x,y,106)<chance) result|=256;
    return result;
}

std::vector<uint16_t> templateIndices(unsigned shape) {
    const unsigned kind=shape&7;
    std::vector<uint16_t> result;
    if(kind==fp::ROW_CROP) {
        for(int k=0;k<art::Crop::leaves;++k)
            for(unsigned n:art::Crop::indices) result.push_back(uint16_t(k*art::Crop::vertices+n));
        return result;
    }
    auto add=[&](int base,std::initializer_list<int> tri){
        for (int v:tri) result.push_back(uint16_t(base+v));
    };
    for(int k=0;k<(kind==fp::DRY_GRASS?7:5);k++) {
        if(k<5 && (shape&(8<<k))) add(k*5,{0,1,3,0,3,2,2,3,4});
        else add(k*5,{0,1,4});
    }
    if(shape&256) {
        add(35,{0,1,2,0,2,3});
        if(kind==fp::FLOWERS) for(int i=0;i<5;++i) {
            int p=1+3*i,q=1+3*((i+1)%5);
            add(39,{0,p,q,p,p+1,p+2,p,p+1,q});
        }
        else add(39,{0,1,2,0,2,3});
    }
    return result;
}

// A small periodic 3D field shared by all fires. Channels are independent
// so the two horizontal flow components don't trace the density contours.
std::vector<Pixel> flowNoise() {
    constexpr int n=NoiseSide;
    struct Value { float channel[4]{}; };
    std::vector<Value> field(n*n*n);
    std::vector<Pixel> result(NoiseAtlas*NoiseAtlas);
    for(int octave=4;octave<=32;octave*=2) {
        std::vector<Value> lattice(octave*octave*octave);
        for(int k=0;k<int(lattice.size());++k) {
            uint32_t word=fp::hash(k,octave,672);
            for(int i=0;i<4;++i) lattice[k].channel[i]=float((word>>(i*8))&255)/255-.5f;
        }
        const float amplitude=octave==4?.86f:octave==8?.47f:octave==16?.254f:.135f;
        const int step=n/octave;
        for(int z=0;z<n;++z) for(int y=0;y<n;++y) for(int x=0;x<n;++x) {
            auto fraction=[&](int i){return art::smooth((i%step+.5f)/step);};
            float u=fraction(x),v=fraction(y),w=fraction(z);
            auto at=[&](int a,int b,int c)->const Value& {
                return lattice[(((z/step+c)%octave)*octave+(y/step+b)%octave)*octave+(x/step+a)%octave];
            };
            auto& sum=field[(z*n+y)*n+x];
            for(int k=0;k<4;++k) {
                auto row=[&](int b,int c) {return (1-u)*at(0,b,c).channel[k]+u*at(1,b,c).channel[k];};
                auto plane=[&](int c) {return row(0,c)*(1-v)+row(1,c)*v;};
                sum.channel[k]+=amplitude*((1-w)*plane(0)+w*plane(1));
            }
        }
    }
    // One wrapping texel on every edge preserves trilinear interpolation
    // between slices in an ordinary 2D texture.
    for(int z=0;z<n;++z) for(int y=0;y<n+2;++y) for(int x=0;x<n+2;++x) {
        int i=(z*n+(y+n-1)%n)*n+(x+n-1)%n;
        const auto& c=field[i].channel;
        int pixel=(z/8*(n+2)+y)*NoiseAtlas+z%8*(n+2)+x;
        result[pixel]=colour({c[0]+.5f,c[1]+.5f,c[2]+.5f},unsigned(std::clamp(c[3]+.5f,0.f,1.f)*255+.5f));
    }
    return result;
}

} // namespace veg
