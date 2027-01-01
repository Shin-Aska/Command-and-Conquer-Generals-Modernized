// Generals Modernized - isolated vegetation experiment. No game executable, map or profile needed.
// From the repository root, with Windows MinGW GCC 16 (#embed packs the atlas into the executable):
// g++ -std=gnu++17 -O2 -static -mwindows GeneralsMD/Code/Tools/vegetation_preview.cpp -o vegetation_preview.exe -ld3d11 -ld3dcompiler -ldxgi -lgdi32
// Run interactively, or use --capture view.bmp and/or --bench for an offscreen test.
//
// Reads installed W3D, Textures and Terrain BIGs. Pass --data <steamapps/common or game folder>
// for a non-default library. With no archives the generated snow shrubs are still available.
// --trees <family or model> selects a group or individual tree. The meadow is a synthetic fixture.
// --time <seconds> fixes the pose for captures. --no-foliage and --no-units isolate the layers.
// Click a grass style or use 4 through 0. P pins a style on the left. Example:
// --grass mixed --pin tall --close --time 2 --capture comparison.bmp
// Default to the installed Defcon 6 terrain when available. O opens its clickable
// overview. M switches back to the gallery. --map defcon6 --at 81 232 uses cell coordinates.
// Compare the same animated grass with and without lighting. D/A/S/H toggle sunlight,
// dense roots, contact shadows and moving highlights. L restores the old vegetation test.
// --baseline | --enhanced selects a full view. --effects dash selects all four, or
// use a subset of these letters or "none". Shift+B or --bench-orbit orbits the camera.
// --leaves compares the same lit canopy with and without the three leaf effects.
// T/F/V switch transmission, flutter and colour variation. E returns to the previous test.
// --coverage --wide compares the original grass radius with the adaptive field.
// --density compares adaptive grass to the denser prototype. Tab or --reference
// puts the original high-density gallery on the left. Try --gallery --grass mixed
// --meadow-view. W selects wide, X zooms out to the stop (--distance 285).
// Grass comparisons share the current leafy ground cover on both sides.
// --shrubs keeps dense adaptive grass on both sides. 1 / 2 / 3 selects old cover,
// new cover or both. 6 jumps to a close-up, 9 to the old draw limit. X or
// --tactical zooms out in place. M opens the meadow, U or --units adds traffic.
// Add -DGROUND_FOLIAGE_PREVIEW to the build above to start in this comparison.
// Use --adapter N for a specific DXGI adapter (zero-based).
// Example: --gallery --leaves --trees oak --no-units --leaf-effects tfv --time 2 --capture leaves.bmp
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "../GameEngineDevice/Include/W3DDevice/GameClient/FoliagePlacement.h"
#include "../GameEngineDevice/Include/W3DDevice/GameClient/ShrubArt.h"
#include "../GameEngineDevice/Include/W3DDevice/GameClient/GrassDetail.h"
#include "../GameEngineDevice/Include/W3DDevice/GameClient/CloudShadowBake.h"

namespace {
using Microsoft::WRL::ComPtr;
namespace fp = FoliagePlacement;
constexpr int Width = 1600, Height = 900, Header = 54, Menu = 54, Footer = 48+Menu;
constexpr int ViewHeight = Height - Header - Footer;
constexpr int AtlasW = 256 * fp::ATLAS_COLUMNS, AtlasH = 256 * fp::ATLAS_ROWS;
constexpr float Tau = 6.2831853f;

struct Vec {
    float x, y, z;
    Vec operator*(float s) const { return {x*s, y*s, z*s}; }
    Vec operator+(Vec b) const { return {x+b.x, y+b.y, z+b.z}; }
    Vec operator-(Vec b) const { return {x-b.x, y-b.y, z-b.z}; }
};
Vec cross(Vec a, Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
float length(Vec a) { return sqrtf(a.x*a.x+a.y*a.y+a.z*a.z); }
float dot(Vec a,Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Vec normalized(Vec a) { return a*(1/std::max(.00001f,length(a))); }
float sunlight(Vec n) { return std::clamp(.78f*n.z-.55f*n.x-.31f*n.y,0.f,1.f); }
float lerp(float a, float b, float t) { return a + (b-a)*t; }
float smooth(float x) { x = std::clamp(x, 0.f, 1.f); return x*x*(3-2*x); }
float randomAt(int i, int j, int seed) { return fp::unit(fp::hash(i,j,seed)); }
float noise(float x, float y, int seed) {
    const int i = int(floorf(x)), j = int(floorf(y));
    const float t = smooth(x-i);
    return lerp(lerp(randomAt(i,j,seed), randomAt(i+1,j,seed), t),
                lerp(randomAt(i,j+1,seed), randomAt(i+1,j+1,seed), t), smooth(y-j));
}
float galleryHeight(float x, float y) {
    return 3.5f*sinf(.033f*x+.024f*y) + 2.3f*cosf(.05f*y-.03f*x) + 1.8f*noise(x/26,y/26,7);
}
float trail(float y) { return 12*sinf(y*.032f+.5f) + 4*sinf(y*.057f); }
float pathDistance(float x, float y) { return fabsf(x-trail(y)) + 3*noise(x/6,y/6,8)-3.5f; }
float dryness(float x, float y) { return smooth((noise(x/32,y/32,43)-.37f)*2.7f); }
float clump(float x, float y) { return noise(x/14,y/14,92); }

// Standard tufts and the fallback shrubs use the project's unmodified BGRA texture.
using Pixel = unsigned;
namespace Shrubs {
using fp::ShrubArt::leafTile;
void bakeLeaf(std::vector<Pixel>& pixels);
}
std::vector<Pixel> foliagePixels() {
    static constexpr unsigned char tga[] = {
#embed "../Data/Art/Textures/ReforgedFoliage.tga"
    };
    constexpr int header = 18+tga[0];
    static_assert(tga[1]==0 && tga[2]==2 && tga[16]==32 && !(tga[17]&16) &&
                  tga[12]+256*tga[13]==AtlasW && tga[14]+256*tga[15]==AtlasH &&
                  sizeof(tga)>=header+AtlasW*AtlasH*4, "Expected the project's 32-bit foliage atlas");
    std::vector<Pixel> pixels(AtlasW*AtlasH);
    for (int y=0; y<AtlasH; ++y) {
        const int row = tga[17]&32 ? y : AtlasH-1-y;
        std::memcpy(pixels.data()+row*AtlasW,tga+header+y*AtlasW*4,AtlasW*4);
    }
    Shrubs::bakeLeaf(pixels);
    return pixels;
}

struct Vertex { Vec p; float u,v; Vec light; float bend,phase; };
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<unsigned> indices;
    void point(Vec p, int cell, float u, float v, Vec light, float bend=0, float phase=0) {
        const float s = (256*(cell%fp::ATLAS_COLUMNS) + .5f + 255*u)/AtlasW;
        const float t = (256*(cell/fp::ATLAS_COLUMNS) + .5f + 255*v)/AtlasH;
        vertices.push_back({p,s,t,light,bend,phase});
    }
    void quad(unsigned a, unsigned b, unsigned c, unsigned d) {
        indices.insert(indices.end(), {a,b,c,a,c,d});
    }
};

enum GrassType { Meadow, Woodland, Turf, Flowers, Tall, Dry, Mixed, GrassCount };
constexpr int TabStart=16, TabWidth=194, PinStart=TabStart+GrassCount*TabWidth;
constexpr char GrassKeys[]="4567890";
struct GrassStyle {
    const char *key, *name, *texture;
    // Blade shape, coverage and movement are independent of the ground's colour.
    float height,width,lean,density,wind;
    Vec root,tip;
};
constexpr GrassStyle styles[GrassCount]={
    {"meadow","Meadow","",1,1,1,1,1,{.17f,.235f,.082f},{.52f,.655f,.255f}},
    {"woodland","Woodland","tmgras15a.tga",1.38f,1.75f,1.45f,.72f,.65f,{.09f,.165f,.055f},{.38f,.63f,.32f}},
    {"turf","Short turf","tmgras19a.tga",.56f,1.07f,.8f,1.14f,.62f,{.185f,.34f,.10f},{.59f,.81f,.36f}},
    {"flowers","Wildflowers","tmgras27a.tga",1.12f,.90f,1.1f,.95f,1,{.16f,.26f,.055f},{.59f,.71f,.25f}},
    {"tall","Tall field","tmgras28a.tga",2.04f,.83f,.64f,.92f,1.13f,{.20f,.24f,.065f},{.78f,.78f,.34f}},
    {"dry","Dry grass","tmgras36a.tga",1.23f,.86f,1.33f,.63f,.79f,{.40f,.26f,.09f},{.99f,.83f,.46f}},
    {"mixed","Mixed grass","",1,1,1,1,1,{},{.64f,.73f,.3f}}
};
int findGrass(const std::string& key) {
    for (int i=0;i<GrassCount;++i) if (key==styles[i].key) return i;
    throw std::runtime_error("Choose meadow, woodland, turf, flowers, tall, dry or mixed");
}

// A continuous field of adjoining patches for the mixed preset. Store the same value
// on the terrain mesh and dither between the two neighbouring species at each clump.
float grassBlend(float x,float y) {
    const float v=std::clamp(2.f+1.72f*sinf(.045f*x-.023f*y)+.34f*cosf(.099f*y+1.1f)
                            +1.45f*(noise(x/20,y/20,104)-.5f),0.f,float(Dry-Woodland));
    return floorf(v)+smooth((v-floorf(v)-.19f)/.62f);
}

// Only read the preview's models, animation and textures. The installed archives stay untouched.
namespace fs = std::filesystem;
using Bytes = std::string_view;
using Files = std::map<std::string,std::string>;
std::string lower(std::string s) {
    for (auto& c:s) c=char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
template<class T> T read(Bytes data, size_t offset) {
    if (offset>data.size() || sizeof(T)>data.size()-offset) throw std::runtime_error("Short art asset");
    T out;
    std::memcpy(&out,data.data()+offset,sizeof(out));
    return out;
}
void loadBig(const fs::path& path, Files& files, const std::vector<std::string>& textures={}) {
    std::ifstream in(path,std::ios::binary);
    if (!in) return;
    char magic[4];
    auto big32=[&]() {
        unsigned char b[4];
        if (!in.read(reinterpret_cast<char*>(b),4)) throw std::runtime_error("Short BIG index");
        return (unsigned(b[0])<<24)|(b[1]<<16)|(b[2]<<8)|b[3];
    };
    if (!in.read(magic,4) || memcmp(magic,"BIGF",4)) return;
    in.ignore(4);
    const unsigned count=big32();
    const auto size=fs::file_size(path);
    if (count>100000 || big32()>size) throw std::runtime_error("Invalid BIG index");
    for (unsigned n=0;n<count;++n) {
        const unsigned offset=big32(), bytes=big32();
        char name[512];
        if (!in.getline(name,sizeof(name),'\0') || offset>size || bytes>size-offset)
            throw std::runtime_error("Invalid BIG entry");
        auto key=lower(name);
        std::replace(key.begin(),key.end(),'\\','/');
        static constexpr Bytes unitFiles[]={
            "art/w3d/airngr_skn.w3d","art/w3d/airngr_skl.w3d","art/w3d/airngr_rna.w3d",
            "art/w3d/avhummer.w3d","art/w3d/avambulance.w3d","art/textures/zhca_airanger.tga",
            "art/textures/avhummer.dds","art/textures/avambulance.dds","art/textures/housecolor2.dds"
        };
        bool wanted=key=="maps/defcon6/defcon6.map" || key=="data/ini/terrain.ini" ||
                    key=="data/ini/object/natureprop.ini" ||
                    key.find("art/w3d/pt")==0 || key.find("art/textures/pt")==0 ||
                    std::find(std::begin(unitFiles),std::end(unitFiles),key)!=std::end(unitFiles);
        if (key.find("art/terrain/")==0) {
            for (int i=Woodland;i<=Dry;++i)
                if (key.compare(12,std::string::npos,styles[i].texture)==0) wanted=true;
            if (std::find(textures.begin(),textures.end(),key.substr(12))!=textures.end()) wanted=true;
        }
        if (!wanted || bytes>1024*1024) continue;
        const auto next=in.tellg();
        in.seekg(offset);
        std::string data(bytes,0);
        if (!in.read(data.data(),bytes)) throw std::runtime_error("Short BIG member");
        files[key.substr(key.rfind('/')+1)]=std::move(data);
        in.seekg(next);
    }
}
// The isolated reader follows Tools/RandomMapLab/mapstyle.py and WorldHeightMap.cpp.
// It reads only the height, paint and object chunks of the installed skirmish map.
struct Cursor {
    Bytes data;
    Bytes take(size_t n) {
        if (n>data.size()) throw std::runtime_error("Truncated map");
        Bytes result=data.substr(0,n);
        data.remove_prefix(n);
        return result;
    }
    template<class T> T get() { return read<T>(take(sizeof(T)),0); }
    unsigned byte() { return get<unsigned char>(); }
    unsigned word() { return get<unsigned short>(); }
    unsigned number() { return get<unsigned>(); }
    std::string name() { return std::string(take(word())); }
};

std::string unpackMap(Bytes packed) {
    if (packed.substr(0,4)=="CkMp") return std::string(packed);
    Cursor in{packed};
    if (in.take(4)!=Bytes("EAR\0",4)) throw std::runtime_error("Unsupported map container");
    const unsigned size=in.number();
    if (size>16*1024*1024 || in.byte()!=0x10 || in.byte()!=0xfb)
        throw std::runtime_error("Unexpected map compression");
    const unsigned high=in.byte(),mid=in.byte(),low=in.byte();
    if (size!=(high<<16 | mid<<8 | low)) throw std::runtime_error("Invalid map size");
    std::string out;
    out.reserve(size);
    while (true) {
        const unsigned a=in.byte();
        unsigned literals=a&3,run=0,back=0;
        if (a<128) {
            back=1+((a&96)<<3)+in.byte();
            run=3+((a>>2)&7);
        } else if (a<192) {
            const unsigned b=in.byte();
            literals=b>>6;
            back=1+((b&63)<<8)+in.byte();
            run=4+(a&63);
        } else if (a<224) {
            const unsigned b=in.byte(),c=in.byte();
            back=1+((a&16)<<12)+(b<<8)+c;
            run=5+((a&12)<<6)+in.byte();
        } else if (a<252) literals=4+4*(a&31);
        if (out.size()+literals+run>size) throw std::runtime_error("Map exceeds its declared size");
        out.append(in.take(literals));
        if (a>=252) break;
        if (back>out.size()) throw std::runtime_error("Invalid map back reference");
        for (unsigned i=0;i<run;++i) out.push_back(out[out.size()-back]);
    }
    if (out.size()!=size) throw std::runtime_error("Short map");
    return out;
}

// Read the two name tables that connect a map's terrain and vegetation to installed art.
std::map<std::string,std::string> iniNames(const std::string& ini,Bytes section,Bytes key) {
    std::map<std::string,std::string> result;
    std::istringstream lines(ini);
    std::string line,current;
    while (std::getline(lines,line)) {
        line=lower(line.substr(0,line.find(';')));
        std::replace(line.begin(),line.end(),'=',' ');
        std::istringstream fields(line);
        std::string token,value;
        if (!(fields>>token>>value)) continue;
        if (token==section || (section=="object" && (token=="childobject" || token=="objectreskin")))
            current=value;
        else if (token==key && !current.empty()) result.emplace(current,value);
    }
    return result;
}

struct MapTerrain {
    struct Layer {
        std::string name,file;
        int first,count,width,style=-1;
        Vec mean{};
    };
    struct Blend { unsigned tile=0, mask=0; bool flip=false; };
    struct Cell {
        unsigned short tile[3]={};
        unsigned char mask[2]={},elevation=0;
        bool flip=false,blocked=false;
    };
    struct Plant { std::string model; float x,y,yaw; };
    struct Paint {
        Vec color{};
        float grass=0;
        int style=-1,material=-1;
    };
    // The map stores a quadrant of a 64-pixel tile per ten-unit cell.
    static constexpr int texels=32, pitch=texels+2;
    std::vector<Cell> cells;
    std::vector<Layer> materials;
    std::vector<int> owner;
    std::vector<Pixel> texelsBGRA;
    std::vector<Plant> plants;
    int width=0,height=0,border=0,nx=0,ny=0,focusX=0,focusY=0;
    float baseZ=0;
    bool available=false;

    void heights(Cursor r,unsigned version) {
        if (version!=4) throw std::runtime_error("Expected v4 heights");
        width=r.number(); height=r.number(); border=r.number();
        const unsigned bounds=r.number();
        if (width<4 || height<4 || width>1024 || height>1024 || border<0 || border>=std::min(width,height)/2 ||
            !bounds || bounds>32) throw std::runtime_error("Bad map dimensions");
        nx=r.number(); ny=r.number();
        // The authored top/right margins may be smaller than the origin border.
        if (nx<2 || ny<2 || nx>=width-border || ny>=height-border)
            throw std::runtime_error("Bad playable extent");
        r.take((bounds-1)*8);
        if (r.number()!=unsigned(width*height)) throw std::runtime_error("Bad map height count");
        cells.resize(width*height);
        for (auto& cell:cells) cell.elevation=r.byte();
    }
    void paintTable(Cursor r,unsigned version) {
        if (version!=8 || cells.empty() || r.number()!=cells.size())
            throw std::runtime_error("Expected v8 terrain cells");
        for (auto& cell:cells) cell.tile[0]=r.word();
        for (auto& cell:cells) cell.tile[1]=r.word();
        for (auto& cell:cells) cell.tile[2]=r.word();
        for (auto& cell:cells) cell.blocked=r.word()!=0;
        const int stride=(width+7)/8;
        auto cliff=r.take(stride*height);
        const unsigned tiles=r.number(),n=r.number();
        r.number(); // cliff UV count, no custom cliff mapping on Defcon 6
        const unsigned classes=r.number();
        if (!tiles || tiles>512 || n>65536 || classes>128) throw std::runtime_error("Bad terrain table");
        owner.assign(tiles*4,-1);
        for (unsigned i=0;i<classes;++i) {
            const unsigned first=r.number(),count=r.number(),across=r.number();
            r.number();
            if (first>=tiles || count>tiles-first || !across || across>10 || across*across!=count)
                throw std::runtime_error("Bad tile range");
            materials.push_back({r.name(),{},int(first),int(count),int(across)});
            std::fill_n(owner.begin()+first*4,count*4,int(i));
        }
        r.number();
        const unsigned edges=r.number();
        for (unsigned i=0;i<edges;++i) { r.take(12); r.name(); }
        std::vector<Blend> blends(std::max(1u,n));
        for (unsigned i=1;i<n;++i) {
            auto& b=blends[i];
            b.tile=r.number();
            const bool horizontal=r.byte(),vertical=r.byte(),right=r.byte(),left=r.byte();
            const unsigned flags=r.byte();
            const bool inv=flags&1,wide=r.byte();
            // Bits correspond to SW, SE, NE, NW. Use the same triangle split for
            // the height mesh, pixel shader weights and grass root sampling.
            if (horizontal) b.mask=inv ? 9 : 6;
            if (vertical) b.mask=inv ? 3 : 12;
            if (right) b.mask=inv ? (wide ? 7 : 2) : (wide ? 14 : 4);
            if (left) b.mask=inv ? (wide ? 11 : 1) : (wide ? 13 : 8);
            b.flip=(right && !inv) || (left && inv) || ((horizontal || vertical) && (flags&2));
            if (b.tile>=owner.size() || r.get<int>()!=-1) throw std::runtime_error("Unsupported blend tile");
            r.number();
        }
        size_t overlays=0,extras=0;
        for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
            auto& c=cells[y*width+x];
            if (c.tile[0]>=owner.size() || owner[c.tile[0]]<0) throw std::runtime_error("Bad base tile");
            overlays+=c.tile[1]!=0; extras+=c.tile[2]!=0;
            for (int i=0;i<2;++i) {
                const auto& b=blends.at(c.tile[i+1]);
                c.tile[i+1]=b.mask ? b.tile : c.tile[0];
                if (owner[c.tile[i+1]]<0) throw std::runtime_error("Unassigned blend tile");
                c.mask[i]=b.mask;
                c.flip|=b.flip;
            }
            c.blocked|=(cliff[y*stride+x/8]&(1<<(x&7)))!=0;
            if (x+1<width && y+1<height) {
                auto z=corners(c);
                auto mm=std::minmax_element(z.begin(),z.end());
                c.blocked|=*mm.second-*mm.first>9.8f;
            }
        }
        printf("Defcon 6: %d x %d playable, %zu paint layers, %zu blends, %zu extra blends\n",
               nx,ny,materials.size(),overlays,extras);
    }
    std::vector<std::string> parse(const Files& files) {
        const auto raw=unpackMap(files.at("defcon6.map"));
        Cursor r{raw};
        if (r.take(4)!="CkMp") throw std::runtime_error("Invalid map signature");
        std::map<unsigned,std::string> keys;
        for (unsigned count=r.number();count;--count) {
            std::string key(r.take(r.byte()));
            keys[r.number()]=key;
        }
        auto walk=[&](Cursor data,auto visit) {
            while (!data.data.empty()) {
                auto name=keys.at(data.number());
                const unsigned ver=data.word();
                visit(name,ver,Cursor{data.take(data.number())});
            }
        };
        const auto props=iniNames(files.at("natureprop.ini"),"object","modelname");
        walk(r,[&](const std::string& name,unsigned ver,Cursor section) {
            if (name=="HeightMapData") heights(section,ver);
            if (name=="BlendTileData") paintTable(section,ver);
            if (name=="ObjectsList") walk(section,[&](const std::string& what,unsigned,Cursor obj) {
                if (what!="Object") return;
                const Vec p=obj.get<Vec>();
                const float angle=obj.get<float>();
                obj.number();
                const auto type=lower(obj.name());
                auto found=props.find(type);
                if (found!=props.end() && (type.find("tree")==0 || type.find("bush")==0) &&
                    std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(angle))
                    plants.push_back({found->second,p.x,p.y,angle});
            });
        });
        if (materials.empty()) throw std::runtime_error("Missing terrain paint");
        const auto names=iniNames(files.at("terrain.ini"),"terrain","texture");
        std::vector<std::string> textures;
        for (auto& m:materials) {
            auto entry=names.find(lower(m.name));
            if (entry==names.end()) throw std::runtime_error("Unknown terrain "+m.name);
            m.file=entry->second;
            textures.push_back(m.file);
        }
        return textures;
    }

    static Vec rgb(Pixel p) {
        return Vec{float((p>>16)&255),float((p>>8)&255),float(p&255)}*(1.f/255);
    }
    void textures(const Files& files) {
        texelsBGRA.resize(owner.size()*pitch*pitch);
        for (auto& m:materials) {
            const auto it=files.find(m.file);
            if (it==files.end()) throw std::runtime_error("Missing terrain texture "+m.file);
            Bytes d=it->second;
            const int side=m.width*64,offset=18+read<unsigned char>(d,0);
            if (d.size()<18 || d[1] || d[2]!=2 || read<unsigned short>(d,12)!=side ||
                read<unsigned short>(d,14)!=side || (d[16]!=24 && d[16]!=32) ||
                d.size()<size_t(offset+side*side*(d[16]/8))) throw std::runtime_error("Bad terrain art "+m.file);
            auto texel=[&](int x,int y) {
                x=(x+side)%side; y=(y+side)%side;
                if (d[17]&32) y=side-1-y;
                if (d[17]&16) x=side-1-x;
                const auto* p=reinterpret_cast<const unsigned char*>(d.data()+offset+(y*side+x)*(d[16]/8));
                return 0xff000000u|(p[2]<<16)|(p[1]<<8)|p[0];
            };
            for (int q=0;q<m.count*4;++q) {
                const int x0=(q/4%m.width)*64+(q&1)*32, y0=(q/4/m.width)*64+((q>>1)&1)*32;
                auto* dst=texelsBGRA.data()+(m.first*4+q)*pitch*pitch;
                for (int y=0;y<pitch;++y) for (int x=0;x<pitch;++x)
                    dst[y*pitch+x]=texel(x0+x-1,y0+y-1);
            }
            for (int y=0;y<side;y+=4) for (int x=0;x<side;x+=4) m.mean=m.mean+rgb(texel(x,y));
            m.mean=m.mean*(16.f/(side*side));
            // Only a grass material can grow blades. Use the texture's cast for
            // the shape, then sample its painted coordinates for each plant's colour.
            const Vec c=m.mean;
            if (fp::nameHas(m.name.c_str(),"grass")) {
                if (c.x-c.y>.012f && c.z>.33f) m.style=Dry;
                else if (c.y<.44f) m.style=Woodland;
                else if (c.y-c.x>.05f) m.style=Flowers;
                else if (c.z<.29f) m.style=Tall;
                else m.style=Turf;
            }
            printf("  %s (%s) -> %s\n",m.name.c_str(),m.file.c_str(),m.style<0 ? "bare" : styles[m.style].name);
        }
        printf("%zu placed trees and shrubs\n",plants.size());
        available=true;
    }
    const Cell& cell(int i,int j) const {
        return cells[std::clamp(j+border,0,height-2)*width+std::clamp(i+border,0,width-2)];
    }
    std::array<float,4> corners(const Cell& c) const {
        const auto* p=&c;
        return {p[0].elevation*.625f,p[1].elevation*.625f,p[width+1].elevation*.625f,p[width].elevation*.625f};
    }
    static float interpolate(const Cell& c,float u,float v,const std::array<float,4>& z) {
        if (c.flip) return u+v<=1 ? z[0]*(1-u-v)+z[1]*u+z[3]*v :
            z[2]*(u+v-1)+z[3]*(1-u)+z[1]*(1-v);
        return u>=v ? z[0]*(1-u)+z[1]*(u-v)+z[2]*v : z[0]*(1-v)+z[2]*u+z[3]*(v-u);
    }
    static float opacity(const Cell& c,int mask,float u,float v) {
        return interpolate(c,u,v,{float(mask&1),float((mask>>1)&1),float((mask>>2)&1),float(mask>>3)});
    }
    void focus(int x,int y) {
        focusX=std::clamp(x,1,nx-1); focusY=std::clamp(y,1,ny-1);
        baseZ=cell(focusX,focusY).elevation*.625f;
    }
    float elevation(float x,float y) const {
        const int i=int(floorf(x/10)),j=int(floorf(y/10));
        auto& c=cell(focusX+i,focusY+j);
        return interpolate(c,x/10-i,y/10-j,corners(c))-baseZ;
    }
    Paint sample(float x,float y,float pick=-1) const {
        const int i=int(floorf(x/10)),j=int(floorf(y/10));
        const int ix=focusX+i,iy=focusY+j;
        const auto& c=cell(ix,iy);
        const float u=x/10-i,v=y/10-j;
        const float a=opacity(c,c.mask[0],u,v),b=opacity(c,c.mask[1],u,v);
        const float w[]={(1-a)*(1-b),a*(1-b),b};
        Paint p;
        float best=-1,green=0;
        for (int k=0;k<3;++k) if (w[k]>0) {
            const int tile=c.tile[k], material=owner[tile];
            const auto& m=materials[material];
            const auto pixel=texelsBGRA[tile*pitch*pitch+(1+int(v*texels))*pitch+1+int(u*texels)];
            p.color=p.color+(rgb(pixel)*.64f+m.mean*.36f)*w[k];
            if (w[k]>best) { best=w[k]; p.material=material; }
            if (m.style>=0) {
                p.grass+=w[k];
                if (w[k]>green) { p.style=m.style; green=w[k]; }
            }
        }
        // Among grass layers, distribute clumps in proportion to their local paint
        // weights. A hard switch at 50% would leave a visible seam between species.
        if (pick>=0 && p.grass>0) {
            float remaining=pick*p.grass;
            for (int k=0;k<3;++k) {
                const int style=materials[owner[c.tile[k]]].style;
                if (style<0) continue;
                remaining-=w[k];
                if (remaining<0) { p.style=style; break; }
            }
        }
        if (c.blocked || ix<0 || iy<0 || ix>=nx || iy>=ny) p.grass=0;
        return p;
    }

    Mesh land(bool wholeMap=false) const {
        Mesh mesh;
        // The tactical shrub view can see past the regular inspection area.
        const int limit=wholeMap ? std::max(width,height) : 64;
        for (int y=std::max(-limit,-border-focusY);y<std::min(limit,height-border-focusY-1);++y)
            for (int x=std::max(-limit,-border-focusX);x<std::min(limit,width-border-focusX-1);++x) {
                const auto& c=cell(focusX+x,focusY+y);
                const auto z=corners(c);
                const unsigned first=unsigned(mesh.vertices.size());
                for (int k=0;k<4;++k) {
                    const float u=(k==1 || k==2),v=k>=2;
                    mesh.vertices.push_back({{(x+u)*10,(y+v)*10,z[k]-baseZ},u,v,
                        {float(c.tile[0]),float(c.tile[1]),float(c.tile[2])},
                        float((c.mask[0]>>k)&1),float((c.mask[1]>>k)&1)});
                }
                if (c.flip) mesh.quad(first+1,first+2,first+3,first);
                else mesh.quad(first,first+1,first+2,first+3);
            }
        return mesh;
    }
};

// All scene builders and unit poses query the same surface in local coordinates.
const MapTerrain* activeMap=nullptr;
struct Site { int x,y; const char* label; };
constexpr Site grassSites[]={{81,232,"West grove"},{166,101,"Grass blends"},{54,15,"Pine forest"},
                             {264,249,"Cliff edge"},{186,307,"Dry clearing"},{182,152,"Center"}};
constexpr Site shrubSites[]={{89,233,"West grove"},{115,196,"Crossroads"},{49,12,"Pine edge"},
                             {262,248,"Cliff edge"},{186,307,"Dry clearing"},{166,101,"Camera ring"}};
static_assert(std::size(grassSites)==std::size(shrubSites));
constexpr int SiteCount=int(std::size(grassSites));
constexpr int shrubViewStart=1050,shrubViewWidth=178;
constexpr int MapLeft=58,MapTop=48,MapScale=2;
float ground(float x,float y) {
    return activeMap ? activeMap->elevation(x,y) : galleryHeight(x,y);
}

Files installedArt(fs::path root, MapTerrain& map) {
    Files files;
    if (root.empty()) {
        const auto pf=_wgetenv(L"ProgramFiles(x86)");
        if (pf) root=fs::path(pf)/"Steam/steamapps/common";
    }
    const bool baseHere=fs::exists(root/"W3D.big"), zhHere=fs::exists(root/"W3DZH.big");
    const auto common=(baseHere || zhHere) ? root.parent_path() : root;
    const auto base=baseHere ? root : fs::exists(root/"ZH_Generals/W3D.big") ? root/"ZH_Generals" :
        common/"Command and Conquer Generals";
    const auto zh=zhHere ? root : common/"Command & Conquer Generals - Zero Hour";
    loadBig(base/"W3D.big",files);
    loadBig(base/"Textures.big",files);
    loadBig(zh/"W3DZH.big",files);
    loadBig(zh/"TexturesZH.big",files);
    loadBig(zh/"MapsZH.big",files);
    loadBig(zh/"INIZH.big",files);
    std::vector<std::string> textures;
    if (files.count("defcon6.map") && files.count("terrain.ini") && files.count("natureprop.ini"))
        textures=map.parse(files);
    loadBig(base/"Terrain.big",files,textures);
    loadBig(zh/"TerrainZH.big",files,textures);
    if (!textures.empty() && std::all_of(textures.begin(),textures.end(),[&](const auto& name){return files.count(name)!=0;}))
        map.textures(files);
    return files;
}

// Each installed grass texture is four by four terrain cells, 64 texels per ten units.
// Retain the CPU copy to sample the same texels when building a new grass mesh.
struct GrassTiles {
    static constexpr int side=256, count=Dry-Woodland+1;
    std::array<std::vector<Pixel>,count> pixels;
    int loaded=0;
    void load(const Files& files) {
        for (int i=Woodland;i<=Dry;++i) {
            const auto& s=styles[i];
            auto& tile=pixels[i-Woodland];
            const Vec c=s.root*.34f+s.tip*.66f;
            tile.assign(side*side,0xff000000u|(unsigned(c.x*255)<<16)|(unsigned(c.y*255)<<8)|unsigned(c.z*255));
            auto found=files.find(s.texture);
            if (found==files.end()) continue;
            Bytes src=found->second;
            if (src.size()<18 || src[1] || src[2]!=2 || read<unsigned short>(src,12)!=side ||
                read<unsigned short>(src,14)!=side || (src[16]!=24 && src[16]!=32)) continue;
            const unsigned start=18+read<unsigned char>(src,0), stride=src[16]/8;
            if (src.size()<start+side*side*stride) continue;
            for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
                const int row=(src[17]&32) ? y : side-1-y, col=(src[17]&16) ? side-1-x : x;
                const auto* bgr=reinterpret_cast<const unsigned char*>(src.data()+start+stride*(row*side+col));
                tile[y*side+x]=0xff000000u|(bgr[2]<<16)|(bgr[1]<<8)|bgr[0];
            }
            ++loaded;
        }
        printf("Loaded %d of %d terrain textures for grass\n",loaded,count);
    }
    Vec sample(int type,float x,float y) const {
        auto cell=[](float v) { return int(floorf(v*side/40))&(side-1); };
        const Pixel p=pixels[type-Woodland][cell(-y)*side+cell(x)];
        return Vec{float((p>>16)&255),float((p>>8)&255),float(p&255)}*(1.f/255);
    }
};

// The shipped tree textures are BC3. Keep the first four mip levels in one GPU texture.
struct TreeAtlas {
    static constexpr unsigned width=2048, height=1024, levels=4;
    struct Tile { unsigned x,y,size; };
    std::map<std::string,Tile> tiles;
    std::array<std::vector<char>,levels> mips;
    // Read a BC3 alpha index directly from the top mip. This is only used when
    // loading the models, never when placing trees or animating the scene.
    bool gap(float u,float v) const {
        const unsigned x=std::min(unsigned(u*width),width-1), y=std::min(unsigned(v*height),height-1);
        const auto* block=reinterpret_cast<const unsigned char*>(mips[0].data())+16*((y/4)*(width/4)+x/4);
        unsigned long long bits;
        std::memcpy(&bits,block,sizeof(bits));
        const int a=block[0], b=block[1], i=(bits>>(16+3*((y%4)*4+x%4)))&7;
        if (i<2) return block[i]<112;
        if (a<=b && i>=6) return i==6;
        const int steps=a>b ? 7 : 5;
        return (steps+1-i)*a+(i-1)*b < 112*steps;
    }
    Tile add(const Files& files, const std::string& name) {
        auto found=tiles.find(name);
        if (found!=tiles.end()) return found->second;
        auto file=files.find(name);
        if (file==files.end()) throw std::runtime_error("Missing "+name);
        Bytes d=file->second;
        const unsigned size=read<unsigned>(d,16), i=unsigned(tiles.size());
        if (i>=128 || (size!=32 && size!=64 && size!=128) || read<unsigned>(d,12)!=size || read<unsigned>(d,28)<levels ||
            d.substr(0,4)!="DDS " || d.size()<128 || d.substr(84,4)!="DXT5")
            throw std::runtime_error("Unsupported tree texture "+name);
        Tile tile{(i%16)*128,(i/16)*128,size};
        size_t offset=128;
        for (unsigned l=0;l<levels;++l) {
            const unsigned w=width>>l, n=size>>l, stride=w*4;
            if (d.size()-offset<n*n) throw std::runtime_error("Short DDS mip chain");
            if (mips[l].empty()) mips[l].resize(w*(height>>l));
            for (unsigned y=0;y<n/4;++y)
                std::memcpy(mips[l].data()+((tile.y>>(l+2))+y)*stride+(tile.x>>l)*4,
                            d.data()+offset+y*n*4,n*4);
            offset+=n*n;
        }
        tiles.emplace(name,tile);
        return tile;
    }
};

template<class F> void chunks(Bytes data, F visit) {
    while (!data.empty()) {
        unsigned type=read<unsigned>(data,0), size=read<unsigned>(data,4)&0x7fffffffu;
        data.remove_prefix(8);
        if (size>data.size()) throw std::runtime_error("Invalid W3D chunk length");
        visit(type,data.substr(0,size));
        data.remove_prefix(size);
    }
}
std::string field(Bytes d) { return std::string(d.substr(0,d.find('\0'))); }
struct ModelPart {
    Bytes positions,normals,uv,triangles,influences;
    std::string part,texture;
    explicit ModelPart(Bytes data) {
        chunks(data,[&](unsigned id, Bytes b) {
            if (id==0x1f) part=field(b.substr(8,16));
            if (id==2) positions=b;
            if (id==3) normals=b;
            if (id==0x0e) influences=b;
            if (id==0x20) triangles=b;
            if (id==0x30) chunks(b,[&](unsigned t, Bytes entry) {
                if (t==0x31) chunks(entry,[&](unsigned k, Bytes value) {
                    if (k==0x32) texture=lower(field(value));
                });
            });
            if (id==0x38) chunks(b,[&](unsigned t, Bytes stage) {
                if (t==0x48) chunks(stage,[&](unsigned k, Bytes value) { if (k==0x4a) uv=value; });
            });
        });
    }
    unsigned count() const {
        const unsigned n=unsigned(positions.size()/sizeof(Vec));
        if (!n || n>2048 || positions.size()!=n*sizeof(Vec) || normals.size()!=positions.size() ||
            uv.size()!=n*8 || triangles.empty() || triangles.size()%32!=0 || triangles.size()>4096*32)
            throw std::runtime_error("Unsupported mesh "+part);
        return n;
    }
    void appendTriangles(Mesh& out, unsigned first) const {
        const unsigned n=count();
        for (size_t t=0;t<triangles.size();t+=32) for (int k=0;k<3;++k) {
            unsigned index=read<unsigned>(triangles,t+k*4);
            if (index>=n) throw std::runtime_error("Invalid triangle");
            out.indices.push_back(first+index);
        }
    }
};

struct TreeModel {
    std::string name, family;
    Mesh mesh; // light stores the unrotated vertex normal until a tree is placed
    float height=0;
    std::vector<unsigned char> leaves;

    // A single mesh often uses adjacent patches of the same texture for bark
    // and foliage. Test the interior of each triangle, not its transparent corners.
    void markLeaves(const TreeAtlas& atlas) {
        leaves.assign(mesh.vertices.size(),0);
        for (size_t i=0;i<mesh.indices.size();i+=3) {
            const auto* ids=mesh.indices.data()+i;
            const auto &a=mesh.vertices[ids[0]], &b=mesh.vertices[ids[1]], &c=mesh.vertices[ids[2]];
            // A few bark strips cross the texture seam and pick up empty
            // pixels. Faces rising from the base should stay with the trunk.
            if (std::min({a.p.z,b.p.z,c.p.z})<height*.05f &&
                std::max({a.p.z,b.p.z,c.p.z})>height*.35f) continue;
            int gaps=0;
            for (int j=0;j<6;++j) for (int k=0;k<6-j;++k) {
                const float s=(j+1.f/3)/6, t=(k+1.f/3)/6;
                if (atlas.gap(a.u+s*(b.u-a.u)+t*(c.u-a.u),a.v+s*(b.v-a.v)+t*(c.v-a.v))) ++gaps;
            }
            if (gaps>=2 && gaps<21) for (int k=0;k<3;++k) leaves[ids[k]]=1;
        }
    }
};
std::string familyFor(const std::string& name) {
    // Match the model prefixes, keeping autumn and winter variants available for inspection.
    static constexpr const char* families[][2] = {
        {"ptoakfall","Autumn oak"},{"ptoak","Oak"},{"ptxoak","Oak"},{"ptxmaple","Maple"},
        {"ptmaple","Maple"},{"ptxbirch","Birch"},{"ptxwilow","Willow"},{"ptblossom","Cherry blossom"},
        {"ptdogwod","Dogwood"},{"ptorangetr","Orange"},{"ptpalm","Palm"},{"ptxpalm","Palm"},
        {"ptcypress","Cypress"},{"ptxarbvt","Arborvitae"},{"ptxbon","Bonsai"},{"ptxbamb","Bamboo"},
        {"ptpine","Pine"},{"ptspruce","Spruce"},{"ptxpine","Spruce"},{"ptxfir","Fir"},{"ptfir","Fir"}
    };
    if (name.size()>=2 && name.compare(name.size()-2,2,"_b")==0) return {};
    for (const auto& f:families) if (name.find(f[0])==0) return f[1];
    return {};
}

// W3D's static plant meshes use one material per part. Palms also carry separate fronds.
// Follow the pivot translations and convert V once, as in MeshModelClass's texture loader.
TreeModel readModel(const Files& files, const std::string& file, TreeAtlas& atlas) {
    TreeModel tree;
    tree.name=file.substr(0,file.size()-4);
    tree.family=familyFor(tree.name);
    std::map<std::string,Vec> offsets;
    std::vector<Vec> pivots;
    chunks(files.at(file),[&](unsigned type, Bytes data) {
        if (type==0x100) {
            chunks(data,[&](unsigned id, Bytes b) {
                if (id!=0x102) return;
                for (size_t i=0; i<b.size(); i+=60) {
                    const unsigned parent=read<unsigned>(b,i+16);
                    Vec v=read<Vec>(b,i+20);
                    if (parent<pivots.size()) v=v+pivots[parent];
                    offsets[field(b.substr(i,16))]=v;
                    pivots.push_back(v);
                }
            });
        }
        if (type!=0) return;
        const ModelPart mesh(data);
        const unsigned count=mesh.count();
        auto tile=atlas.add(files,mesh.texture.substr(0,mesh.texture.rfind('.'))+".dds");
        const unsigned first=unsigned(tree.mesh.vertices.size());
        for (unsigned i=0; i<count; ++i) {
            const Vec p=read<Vec>(mesh.positions,i*12)+offsets[mesh.part];
            const float u=std::clamp(read<float>(mesh.uv,i*8),0.f,1.f);
            const float v=std::clamp(1-read<float>(mesh.uv,i*8+4),0.f,1.f);
            tree.mesh.vertices.push_back({p,(tile.x+.5f+u*(tile.size-1))/TreeAtlas::width,
                (tile.y+.5f+v*(tile.size-1))/TreeAtlas::height,read<Vec>(mesh.normals,i*12),0,0});
            tree.height=std::max(tree.height,p.z);
        }
        mesh.appendTriangles(tree.mesh,first);
    });
    if (!(tree.height>1 && tree.height<160)) throw std::runtime_error("Invalid tree height");
    tree.markLeaves(atlas);
    return tree;
}


// Same ten-unit cells and grove test as W3DGrassBuffer. Synthetic soil and the path
// supply the inputs that would normally come from painted terrain tile weights.
enum class CoverPass { Standard, Before, After };
struct CoverTile {
    Vec center, half;
    unsigned first, count, leaves, flatFirst, flatCount;
    float reach(Vec axis) const {
        return fabsf(axis.x)*half.x+fabsf(axis.y)*half.y+fabsf(axis.z)*half.z;
    }
    bool onScreen(Vec right,Vec up,Vec forward,float distance) const {
        for (Vec plane:{forward+right,forward-right,forward+up,forward-up})
            if (distance+dot(center-Vec{0,0,9},plane)+reach(plane)<0) return false;
        return true;
    }
    bool inSun(float extent) const {
        for (Vec plane:{Vec{1,0,.69f},Vec{0,1,.39f}})
            if (fabsf(dot(center,plane))>extent+reach(plane)) return false;
        return true;
    }
};
struct GroundCover {
    static constexpr int localExtent=43;
    struct Cell {
        unsigned char bytes[fp::CELL_BYTES]={}, conifers=0;
        float bushX=0, bushY=0, radius=0;
    };
    int extent;
    std::vector<Cell> cells;
    Mesh standing, flat;
    std::vector<CoverTile> tiles;
    std::vector<unsigned> leafStarts;
    explicit GroundCover(int reach=localExtent) : extent(reach),cells(4*reach*reach) {}
    Cell& at(int i,int j) { return cells[(j+extent)*2*extent+i+extent]; }
    void addTree(float x, float y, bool conifer) {
        const int tx=int(floorf(x/10)),ty=int(floorf(y/10)),reach=int(ceilf(fp::GROVE_RADIUS/10));
        for (int j=ty-reach;j<=ty+reach;++j) for (int i=tx-reach;i<=tx+reach;++i) {
            const float dx=i*10+5-x,dy=j*10+5-y;
            if (i<-extent || j<-extent || i>=extent || j>=extent ||
                dx*dx+dy*dy>fp::GROVE_RADIUS*fp::GROVE_RADIUS) continue;
            auto& cell=at(i,j);
            ++cell.bytes[fp::BYTE_CANOPY];
            if (conifer) ++cell.conifers;
        }
    }
    float thinning(int i,int j) const {
        unsigned char value[fp::CELL_BYTES]={};
        value[fp::BYTE_GRASS]=255;
        value[fp::BYTE_CANOPY]=cells[(j+extent)*2*extent+i+extent].bytes[fp::BYTE_CANOPY];
        return fp::groveGrass(value)/255.f;
    }
    // Keep seed heads and blossoms out of the shrub crowns, tapering into their shade.
    float clearance(float x,float y) const {
        const int cx=int(floorf(x/10))+extent,cy=int(floorf(y/10))+extent;
        float gap=1;
        for (int j=cy-1;j<=cy+1;++j) for (int i=cx-1;i<=cx+1;++i) {
            if (i<0 || j<0 || i>=2*extent || j>=2*extent) continue;
            const auto& b=cells[j*2*extent+i];
            if (!b.radius) continue;
            const float dx=x-b.bushX,dy=y-b.bushY;
            gap=std::min(gap,smooth((sqrtf(dx*dx+dy*dy)-b.radius*.80f)/2.1f));
        }
        return gap;
    }
    void build(CoverPass pass=CoverPass::Standard);
    void buildArea(CoverPass pass,int x0,int y0,int x1,int y1);
};

// Separate immutable vertex stream. Other batches (especially the grass and
// animated units) keep their existing vertex size and layout.
struct LeafData {
    unsigned char exposure,flex,phase,tone;
    static unsigned char pack(float f) { return (unsigned char)(255*std::clamp(f,0.f,1.f)+.5f); }
    static LeafData cluster(Vec p,Vec world,float height,float sun,float scale,bool needle) {
        const float rim=smooth((sqrtf(p.x*p.x+p.y*p.y)-.6f)/8);
        const float sky=smooth((height-.04f)/.61f);
        // The same point on adjacent cards gets the same phase and tint. Each
        // branch samples a different part of a smooth field fixed to the tree.
        const float phase=noise(world.x*.14f+p.z*.067f,world.y*.14f-p.z*.085f,411);
        const float tone=noise(world.x*.085f-p.z*.06f,world.y*.094f+p.z*.073f,412);
        return {pack(smooth(height/.25f)*(.32f+.68f*sky)*(.95f-.36f*sun)*(needle ? .52f : 1.f)),
                pack(sky*(.16f+.84f*rim)*scale*(needle ? .55f : 1.f)),
                pack(phase),pack(.5f+1.75f*(tone-.5f))};
    }
};

struct Grove {
    struct Group { std::string name; std::vector<unsigned> ids; };
    std::vector<TreeModel> trees;
    std::map<std::string,unsigned> byName;
    std::vector<Group> groups;
    int group=0, variant=-1;
    bool generated() const { return group==int(groups.size())-1; }
    float crownHeight() const {
        // Match the gallery tree placed at (-29,0), including its .96 scale.
        // Palms in particular have most of their foliage well above other trees.
        const auto& model=trees[groups[group].ids[variant<0 ? 0 : variant]];
        return ground(-29,0)+model.height*.96f*(model.family=="Palm" ? .81f : .64f);
    }
    std::string label() const {
        const Group& g=groups[group];
        if (variant<0) return g.name+"  /  "+std::to_string(g.ids.size())+" models";
        return g.name+"  /  "+trees[g.ids[variant]].name+"  ("+std::to_string(variant+1)+"/"+std::to_string(g.ids.size())+")";
    }
    void step(int familyDelta, int modelDelta) {
        if (familyDelta) {
            group=(group+familyDelta+int(groups.size()))%int(groups.size());
            variant=-1;
        }
        if (modelDelta) {
            const int n=int(groups[group].ids.size())+1;
            variant=(variant+1+modelDelta+n)%n-1;
        }
    }
    void load(const Files& files, TreeAtlas& atlas, const std::string& preset) {
        std::map<std::string,std::vector<unsigned>> families;
        for (const auto& entry:files) {
            const auto& f=entry.first;
            if (f.size()<5 || f.substr(f.size()-4)!=".w3d" || familyFor(f.substr(0,f.size()-4)).empty()) continue;
            try {
                auto tree=readModel(files,f,atlas);
                unsigned i=unsigned(trees.size());
                families[tree.family].push_back(i);
                byName[tree.name]=i;
                trees.push_back(std::move(tree));
            } catch (const std::exception& e) { fprintf(stderr,"%s: %s\n",f.c_str(),e.what()); }
        }
        if (!trees.empty()) {
            Group mixed{"Mixed woodland",{}};
            for (const char* name:{"ptblossom01","ptxoak01","ptxbirch03","ptxwilow02","ptpine02",
                                   "ptdogwod05","ptmaple01","ptcypress02","ptxpine05","ptxoak02","ptpine01"})
                if (byName.count(name)) mixed.ids.push_back(byName.at(name));
            if (mixed.ids.empty()) mixed.ids=families.begin()->second;
            groups.push_back(std::move(mixed));
            for (auto& group:families) groups.push_back({group.first,std::move(group.second)});
        }
        Group fallback{"Snow shrubs",{}};
        for (int i=0;i<fp::SNOW_SHRUB_VARIANTS;++i) {
            fp::TreeMesh shrub;
            fp::snowShrubMesh(i,shrub);
            TreeModel t{"juniper "+std::to_string(i+1),fallback.name,{},fp::SNOW_SHRUB_HEIGHT,{}};
            for (const auto& v:shrub.vertices) {
                t.mesh.point(Vec{v.x,v.y,v.z}*t.height,v.cell,v.u,v.v,{v.nx,v.ny,v.nz});
                t.leaves.push_back(true);
            }
            t.mesh.indices.assign(shrub.indices.begin(),shrub.indices.end());
            fallback.ids.push_back(unsigned(trees.size()));
            trees.push_back(std::move(t));
        }
        groups.push_back(std::move(fallback));
        printf("Loaded %zu installed trees in %zu families\n",byName.size(),families.size());
        for (const char* shrub:{"ptbush02","ptbush03","ptbush08","ptbush11"}) {
            const std::string file=std::string(shrub)+".w3d";
            if (!files.count(file)) continue;
            try {
                auto model=readModel(files,file,atlas);
                byName.emplace(shrub,unsigned(trees.size()));
                trees.push_back(std::move(model));
            } catch (const std::exception& e) { fprintf(stderr,"%s: %s\n",shrub,e.what()); }
        }
        if (preset.empty()) return;
        for (group=0;group<int(groups.size());++group) {
            if (lower(groups[group].name)==lower(preset)) return;
            const auto& ids=groups[group].ids;
            for (size_t v=0;v<ids.size();++v)
                if (trees[ids[v]].name==lower(preset)) { variant=int(v); return; }
        }
        throw std::runtime_error("Tree family or model unavailable: "+preset);
    }

    Mesh plant(bool enhanced, GroundCover* cover=nullptr, std::vector<LeafData>* leaves=nullptr, bool wholeMap=false) const {
        Mesh forest;
        const auto& ids=groups[group].ids;
        // The map mesh is relative to the selected cell. Keep a tree's colour
        // and flutter pattern fixed when moving to the neighbouring site.
        const Vec origin=activeMap ? Vec{10.f*activeMap->focusX,10.f*activeMap->focusY,0} : Vec{};
        auto place=[&](unsigned pick, float x, float y, float scale, float angle) {
            const auto& model=trees[activeMap ? pick : ids[variant<0 ? pick%ids.size() : size_t(variant)]];
            const bool tree=model.name.find("ptbush")!=0 && model.family!="Snow shrubs";
            const bool needle=fp::coniferName(model.name.c_str());
            if (cover && tree) cover->addTree(x,y,needle);
            const unsigned first=unsigned(forest.vertices.size());
            const float c=cosf(angle),s=sinf(angle),base=ground(x,y)-.45f;
            const float tone=randomAt(int(x),int(y),71);
            for (size_t i=0; i<model.mesh.vertices.size(); ++i) {
                auto vertex=model.mesh.vertices[i];
                const Vec p=vertex.p, n=vertex.light;
                const float sun=std::clamp(.78f*n.z-.55f*(n.x*c-n.y*s)-.31f*(n.x*s+n.y*c),0.f,1.f);
                const float above=std::clamp(p.z/model.height,0.f,1.f);
                vertex.p={x+(p.x*c-p.y*s)*scale,y+(p.x*s+p.y*c)*scale,base+p.z*scale};
                if (leaves) leaves->push_back(tree && model.leaves[i] ?
                    LeafData::cluster(p,vertex.p+origin,above,sun,scale,needle) : LeafData{0,0,0,128});
                // Keep blossom, autumn and snow hues. Changes use height and sun exposure, so
                // different tree shapes do not need a hand-painted leaf/trunk mask.
                Vec light{1,1,1};
                if (enhanced) {
                    const float sky=smooth((above-.12f)/.85f);
                    light=Vec{.86f+.12f*tone+.08f*sky, .94f+.06f*sky, 1.09f-.12f*tone-.05f*sky}
                        * (.58f+.35f*sky+.10f*sun);
                }
                vertex.light=light*(.81f+.19f*sun);
                vertex.bend=.085f*scale*model.height*above*above;
                vertex.phase=(x*.94f+y*.342f)*Tau/165;
                forest.vertices.push_back(vertex);
            }
            for (auto index:model.mesh.indices) forest.indices.push_back(first+index);
        };
        if (activeMap) {
            for (const auto& p:activeMap->plants) {
                const auto model=byName.find(p.model);
                const float x=p.x-10*activeMap->focusX,y=p.y-10*activeMap->focusY;
                if (model!=byName.end() && (wholeMap || (fabsf(x)<480 && fabsf(y)<480)))
                    place(model->second,x,y,1,p.yaw);
            }
            return forest;
        }
        for (int j=-15; j<15; ++j) for (int i=-15; i<15; ++i) {
            const float x=(i+.1f+.8f*randomAt(i,j,12))*25, y=(j+.1f+.8f*randomAt(i,j,13))*25;
            if (fabsf(x-trail(y))<25 || x*x+y*y<60*60 || (fabsf(x)<58 && y<0 && y>-140)) continue;
            if (noise(x/70,y/70,80)+.45f*randomAt(i,j,14)<.56f) continue;
            place(fp::hash(i,j,15),x,y,.76f+.34f*randomAt(i,j,16),Tau*randomAt(i,j,17));
        }
        place(0,-29,  0,.96f,1);
        place(1,-48, 38,.88f,2);
        place(2,-12, 37,.98f,3);
        place(3, 36,  6,.95f,4);
        place(4, 40, 43,.95f,5);
        return forest;
    }
};

Mesh makeGround(bool meadow) {
    Mesh land;
    constexpr int n = 320;
    for (int y=0; y<=n; ++y) for (int x=0; x<=n; ++x) {
        const float px = (x-n/2)*3.f, py = (y-n/2)*3.f;
        const float slope = .15f*(ground(px+1,py)-ground(px-1,py));
        Vec tint{1,1,1};
        if (meadow) {
            const float field=smooth((pathDistance(px,py)-5)/4);
            const float shade=field*(.56f+.44f*clump(px,py))*(1-.45f*dryness(px,py));
            tint={1-.40f*shade,1-.20f*shade,1-.34f*shade};
        }
        land.vertices.push_back({{px,py,ground(px,py)},px,py,tint*(1+slope),0,grassBlend(px,py)});
        const unsigned i = unsigned(land.vertices.size()-1);
        if (x && y) land.quad(i-n-2,i-n-1,i,i-1);
    }
    return land;
}

void addCards(Mesh& out, const fp::Tuft& t, float x,float y,int tile,float h,float width,
              int planes=2, float sink=.6f, Vec tip={1,1,1}) {
    const float z=ground(x,y)-sink, bend=tile==fp::ATLAS_STUMP ? 0 : h;
    const float phase=Tau*fp::swayType(x,y,.94f,.342f,220)/fp::SWAY_TYPES;
    const Vec root=tip*.65f;
    for (int plane=0;plane<planes;++plane) {
        const float a=t.yaw+plane*Tau*.5f/planes, dx=width*h*cosf(a), dy=width*h*sinf(a);
        const float u=t.mirror ? 1.f : 0.f;
        const unsigned first=unsigned(out.vertices.size());
        out.point({x-dx,y-dy,ground(x-dx,y-dy)-sink},tile,u,246.f/256,root);
        out.point({x+dx,y+dy,ground(x+dx,y+dy)-sink},tile,1-u,246.f/256,root);
        out.point({x+dx,y+dy,z+h},tile,1-u,0,tip,bend,phase);
        out.point({x-dx,y-dy,z+h},tile,u,0,tip,bend,phase);
        out.quad(first,first+1,first+2,first+3);
    }
}

Mesh standardGrass(const GroundCover& cover) {
    Mesh grass;
    for (int j=-cover.extent;j<cover.extent;++j) for (int i=-cover.extent;i<cover.extent;++i) {
        for (int k=0;k<fp::MAX_TUFTS_PER_CELL;++k) {
            const int tx=i+(activeMap ? activeMap->focusX : 0), ty=j+(activeMap ? activeMap->focusY : 0);
            const auto t=fp::placeTuft(tx,ty,k);
            const float x=(i+t.fx)*10,y=(j+t.fy)*10;
            const float weight=activeMap ? activeMap->sample(x,y).grass : smooth((pathDistance(x,y)-5)/5);
            const auto density=static_cast<unsigned char>(255*cover.thinning(i,j)*std::min(weight,1.f));
            if (fp::tuftPresent(tx,ty,k,density)) addCards(grass,t,x,y,t.atlasCell,5.5f*t.scale,.52f);
        }
    }
    return grass;
}

// Drape flat pieces over the same hillside. They receive shadows, but cast none.
void groundPatch(Mesh& out, float x,float y,float yaw,float half,int tile) {
    const float c=cosf(yaw),s=sinf(yaw);
    for (int j=0;j<=4;++j) for (int i=0;i<=4;++i) {
        const float a=(i*.5f-1)*half,b=(j*.5f-1)*half;
        const float px=x+a*c-b*s, py=y+a*s+b*c;
        const unsigned n=unsigned(out.vertices.size());
        out.point({px,py,ground(px,py)+.16f},tile,i*.25f,j*.25f,{.93f,.91f,.81f});
        if (i && j) out.quad(n-6,n-5,n,n-1);
    }
}

void groundMesh(Mesh& out, float x,float y,const fp::Tuft& t,int tile,float radius,Vec tint) {
    const bool bush=tile==fp::ATLAS_BUSH_GREEN;
    const int variant=int(t.rank>>24);
    float corners[fp::BUSH_CORNERS][3];
    if (bush) fp::bushCorners(variant%fp::BUSH_VARIANTS,corners);
    else fp::rockCorners(variant%fp::ROCK_VARIANTS,corners);
    const float c=cosf(4*t.yaw),s=sinf(4*t.yaw),z=ground(x,y)-(bush ? .3f : .1f*radius);
    const unsigned first=unsigned(out.vertices.size());
    for (int i=0;i<(bush ? fp::BUSH_CORNERS : fp::ROCK_CORNERS);++i) {
        const auto& [a,b,h]=corners[i];
        const float dx=a*c-b*s,dy=a*s+b*c;
        const float px=x+dx*radius,py=y+dy*radius;
        const bool ring=bush && i<fp::BUSH_RING;
        const float pz=ring ? ground(px,py)-.3f : z+h*radius*(bush ? .85f : 1.f);
        const Vec n=normalized({dx,dy,ring ? .25f : h*1.2f});
        const float shade=(ring ? .64f : 1.f)*(.63f+.44f*sunlight(n));
        const float span=bush ? 2.1f : 2.6f;
        out.point({px,py,pz},tile,std::clamp(.5f+a/span,0.f,1.f),std::clamp(.5f+b/span,0.f,1.f),
                  tint*shade,bush && !ring ? radius*h*.24f : 0.f,Tau*(x*.94f+y*.342f)/220);
    }
    const auto faces=bush ? fp::bushFaces() : fp::rockFaces();
    for (int i=0;i<(bush ? fp::BUSH_FACES : fp::ROCK_FACES);++i)
        for (int k:faces[i]) out.indices.push_back(first+k);
}

#include "vegetation_shrubs.inl"

void GroundCover::build(CoverPass pass) {
    if (pass==CoverPass::Before) {
        const int limit=std::min(extent,50);
        buildArea(pass,-limit,-limit,limit,limit);
        return;
    }
    // Partition the map once. Cull by the actual view and shadow planes, never
    // by distance from the focus. Include tip sway in the baked bounds.
    constexpr int step=24;
    // The grass gallery allocates a local grid, even on a large real map.
    const int x0=activeMap ? std::max(-extent,-activeMap->focusX) : -extent;
    const int y0=activeMap ? std::max(-extent,-activeMap->focusY) : -extent;
    const int x1=activeMap ? std::min(extent,activeMap->nx-activeMap->focusX) : extent;
    const int y1=activeMap ? std::min(extent,activeMap->ny-activeMap->focusY) : extent;
    for (int y=y0;y<y1;y+=step) for (int x=x0;x<x1;x+=step) {
        const unsigned start=unsigned(standing.indices.size());
        const unsigned flatStart=unsigned(flat.indices.size());
        const size_t first=standing.vertices.size(),flatFirst=flat.vertices.size();
        buildArea(pass,x,y,std::min(x+step,x1),std::min(y+step,y1));
        if (standing.vertices.size()==first && flat.vertices.size()==flatFirst) continue;
        Vec lo{1e6f,1e6f,1e6f},hi=lo*(-1.f);
        auto include=[&](const Mesh& mesh,size_t begin) {
            for (size_t v=begin;v<mesh.vertices.size();++v) {
                const auto& p=mesh.vertices[v].p;
                lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
                hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
            }
        };
        include(standing,first);
        include(flat,flatFirst);
        tiles.push_back({(lo+hi)*.5f,(hi-lo)*.5f+Vec{4,2,1},start,
                         unsigned(standing.indices.size())-start,unsigned(leafStarts.size()),
                         flatStart,unsigned(flat.indices.size())-flatStart});
        // A prefix of the shuffled leaves gives a lower-detail version
        // of every shrub in this tile without moving or removing a plant.
        for (unsigned n:leafStarts) {
            standing.quad(n,n+1,n+4,n+3);
            standing.quad(n+1,n+2,n+5,n+4);
        }
        leafStarts.clear();
    }
}

void GroundCover::buildArea(CoverPass pass,int x0,int y0,int x1,int y1) {
    for (int j=y0;j<y1;++j) for (int i=x0;i<x1;++i) {
        auto& plot=at(i,j);
        auto* cell=plot.bytes;
        const float cx=i*10+5,cy=j*10+5;
        if (pass==CoverPass::Before && cx*cx+cy*cy>500.f*500.f) continue;
        const int tx=i+(activeMap ? activeMap->focusX : 0),ty=j+(activeMap ? activeMap->focusY : 0);
        if (activeMap) {
            if (tx<0 || ty<0 || tx>=activeMap->nx || ty>=activeMap->ny || activeMap->cell(tx,ty).blocked) continue;
            const auto paint=activeMap->sample(cx,cy);
            const auto& material=activeMap->materials.at(paint.material);
            const auto bare=fp::bareByName(material.name.c_str(),fp::BARE_NONE);
            if (bare==fp::BARE_PAVED || fp::nameHas(material.name.c_str(),"cliff")) continue;
            const int weight=material.style==Turf ? 72 : 255;
            cell[fp::BYTE_GRASS]=static_cast<unsigned char>(weight*std::min(paint.grass,1.f));
            cell[fp::BYTE_STONES]=fp::stoneDensity(bare);
            cell[fp::BYTE_TWIGS]=fp::twigDensity(cell[fp::BYTE_GRASS],bare);
            cell[fp::BYTE_KIND]=bare;
            if (paint.grass>0 && paint.grass<1) cell[fp::BYTE_FLAGS]|=fp::CF_EDGE;
        } else {
            const float d=pathDistance(cx,cy);
            const float gravel=smooth((noise(cx/30,cy/30,9)-.6f)*4);
            cell[fp::BYTE_GRASS]=static_cast<unsigned char>(255*smooth((d-4)/5));
            cell[fp::BYTE_STONES]=static_cast<unsigned char>(std::max(180*gravel, d<9 ? 130.f : 0.f));
            cell[fp::BYTE_TWIGS]=cell[fp::BYTE_GRASS];
            if (d<15) cell[fp::BYTE_FLAGS]|=fp::CF_EDGE;
        }
        if (at(i,j).conifers*2>cell[fp::BYTE_CANOPY]) cell[fp::BYTE_FLAGS]|=fp::CF_CONIFER;
        if (pass!=CoverPass::Before)
            Shrubs::plant(standing,leafStarts,plot,i,j,tx,ty,pass==CoverPass::Standard);
        for (int k=fp::PIECE_SHRUB;k<=fp::PIECE_STUMP;++k) {
            const auto kind=fp::Piece(k);
            if (pass!=CoverPass::Before && kind==fp::PIECE_SHRUB) continue;
            if (kind==fp::PIECE_SHRUB ? !Shrubs::originalShrub(tx,ty,cell) : !fp::piecePresent(tx,ty,kind,cell)) continue;
            const auto t=fp::placeTuft(tx,ty,fp::pieceSlot(kind));
            const float x=(i+t.fx)*10, y=(j+t.fy)*10, yaw=t.yaw*4;
            if (activeMap) {
                const auto paint=activeMap->sample(x,y);
                if (paint.grass<.38f && kind!=fp::PIECE_STONE && kind!=fp::PIECE_PEBBLES) continue;
                if (fp::nameHas(activeMap->materials[paint.material].name.c_str(),"concrete")) continue;
            } else if (kind!=fp::PIECE_PEBBLES && pathDistance(x,y)<8) continue;
            const float size=.6f+1.6f*(t.scale-.75f);
            const Vec tint=Vec{.93f,1,.82f}*(.9f+.2f*randomAt(tx,ty,fp::SALT_KIND+0x41));
            switch (kind) {
            case fp::PIECE_SHRUB:
                if (fp::shrubCell(tx,ty,cell)==fp::ATLAS_SHRUB_SCRUB)
                    addCards(standing,t,x,y,fp::ATLAS_SHRUB_SCRUB,12*size,.6f,3,.9f,tint);
                else groundMesh(standing,x,y,t,fp::ATLAS_BUSH_GREEN,4.5f*size,tint);
                break;
            case fp::PIECE_FERN: addCards(standing,t,x,y,fp::ATLAS_FERN,8*t.scale,.6f,2,.6f,tint); break;
            case fp::PIECE_WINTERGREEN: {
                fp::TreeMesh clump;
                fp::clumpMesh(kind,(t.rank>>24)%fp::CLUMP_VARIANTS,clump);
                const float h=fp::WINTERGREEN_HEIGHT*t.scale, z=ground(x,y)-fp::PLANT_SINK;
                const float phase=Tau*fp::swayType(x,y,.94f,.342f,220)/fp::SWAY_TYPES;
                const unsigned base=unsigned(standing.vertices.size());
                for (const auto& v:clump.vertices)
                    standing.point({x+h*(v.x*cosf(yaw)-v.y*sinf(yaw)),y+h*(v.y*cosf(yaw)+v.x*sinf(yaw)),z+h*v.z},
                                   v.cell,v.u,v.v,tint,h*v.z,phase);
                for (unsigned index:clump.indices) standing.indices.push_back(base+index);
                break;
            }
            case fp::PIECE_STUMP: addCards(standing,t,x,y,fp::ATLAS_STUMP,3.5f*t.scale,.6f); break;
            case fp::PIECE_STONE: groundMesh(standing,x,y,t,fp::ATLAS_GRANITE,2.2f*t.scale,{1,.95f,.87f}); break;
            case fp::PIECE_TWIGS: groundPatch(flat,x,y,yaw,3.5f*t.scale,fp::ATLAS_TWIGS); break;
            case fp::PIECE_PEBBLES: groundPatch(flat,x,y,yaw,2.3f*t.scale,fp::ATLAS_PEBBLES); break;
            case fp::PIECE_LOG: groundPatch(flat,x,y,yaw,6*t.scale,fp::ATLAS_LOG); break;
            case fp::PIECE_LITTER:
                groundPatch(flat,x,y,yaw,3.5f*(.6f+.8f*(t.scale-.75f)),
                    (cell[fp::BYTE_FLAGS]&fp::CF_CONIFER) ? fp::ATLAS_NEEDLE_LITTER : fp::ATLAS_LEAF_LITTER);
                break;
            default: break; // No cliffs or unreachable terrain on this meadow.
            }
        }
    }
}

// Curved leaves, stalks and flower heads all share the same blade batch and gust.
// The small details fall away first as the clumps get farther from the orbit centre.
void flowerHead(Mesh& grass,Vec center,float radius,float phase,float bend,unsigned tint,float angle) {
    constexpr Vec petals[]={{1,.97f,.83f},{1,.73f,.13f},{.77f,.63f,.98f},{1,.96f,.89f}};
    const Vec color=petals[tint%4];
    const Vec u{cosf(angle),sinf(angle),.34f},v{-sinf(angle),cosf(angle),-.25f};
    const unsigned first=unsigned(grass.vertices.size());
    auto add=[&](Vec p,Vec c) { grass.vertices.push_back({p,0,0,c,bend,phase}); };
    add(center+Vec{0,0,radius*.18f},{1,.55f,.04f});
    for (int k=0;k<5;++k) {
        const float a=Tau*k/5;
        const Vec dir=u*cosf(a)+v*sinf(a), side=v*cosf(a)-u*sinf(a);
        const Vec rim=center+dir*(radius*.31f);
        add(rim,{1,.77f,.2f});
        add(center+dir*radius+side*(radius*.34f)+Vec{0,0,radius*.15f},color);
        add(center+dir*radius-side*(radius*.34f)+Vec{0,0,radius*.15f},color*.93f);
        const unsigned p=first+1+3*k,q=first+1+3*((k+1)%5);
        grass.indices.insert(grass.indices.end(),{first,p,q,p,p+1,p+2,p,p+1,q});
    }
}

void stalk(Mesh& grass,Vec base,Vec side,Vec head,float phase,float bend,bool flower,unsigned seed) {
    const Vec stem{.31f,.39f,.095f}, tip{.77f,.71f,.31f};
    unsigned k=unsigned(grass.vertices.size());
    grass.vertices.push_back({base-side,0,0,stem,0,phase});
    grass.vertices.push_back({base+side,0,0,stem,0,phase});
    grass.vertices.push_back({head+side*.55f,0,0,tip,bend,phase});
    grass.vertices.push_back({head-side*.55f,0,0,tip,bend,phase});
    grass.quad(k,k+1,k+2,k+3);
    if (flower) {
        flowerHead(grass,head,.32f+.19f*fp::unit(seed),phase,bend,seed>>8,Tau*fp::unit(seed));
    } else {
        const Vec axis=normalized(head-base), across=side*(2.4f+1.65f*fp::unit(seed));
        const Vec middle=head+axis*.39f;
        const Vec straw{.96f,.84f,.51f};
        k+=4;
        grass.vertices.push_back({head,0,0,tip,bend,phase});
        grass.vertices.push_back({middle+across,0,0,straw,bend,phase});
        grass.vertices.push_back({head+axis*(.83f+.49f*fp::unit(seed)),0,0,{1,.93f,.66f},bend,phase});
        grass.vertices.push_back({middle-across,0,0,straw,bend,phase});
        grass.quad(k,k+1,k+2,k+3);
    }
}

enum Lighting { Sunlight=1, DenseRoots=2, Contacts=4, Highlights=8, AllLighting=15 };
enum LeafEffect { Translucency=1, Flutter=2, Variation=4, AllLeaves=7 };
constexpr char leafKeys[]="TFV";
constexpr const char* leafLabels[]={"Translucency","Flutter","Colour variation"};
constexpr int leafStart=Width/2+198, leafWidth=196;
constexpr const char* leafFamilies[]={"Mixed woodland","Oak","Cherry blossom","Autumn oak","Palm","Willow","Spruce"};
static_assert(std::size(leafFamilies)==GrassCount);
constexpr char lightKeys[]="DASH";
constexpr const char* lightLabels[]={"Sunlight","Dense roots","Soft shadows","Highlights"};
constexpr int lightStart=Width/2+153, lightWidth=158;

// One terrain-space mask per resident grass style. Accumulate small, overlapping
// footprints once, after all placement and thinning decisions. The short offset
// follows the same sun projection as the trees. Wind never moves these contacts.
struct GrassShade {
    static constexpr int size=1024;
    // Leave a clear border even for the 32-texel mip filter at long range.
    static constexpr float span=432, scale=size/span;
    std::vector<unsigned char> pixels;
    GrassShade() : pixels(size*size) {}
    void add(float x,float y,float height) {
        // Beyond the original meadow, fade contacts before a clamped sample
        // could stretch the last shadow across distant terrain.
        const float border=span*.5f-std::max(fabsf(x),fabsf(y));
        if (border<=4) return;
        const float h=std::min(height,5.f);
        const float cx=(x+.11f*h)*scale+size*.5f-.5f, cy=(y+.062f*h)*scale+size*.5f-.5f;
        const float radius=(.69f+.13f*h)*scale, inv=1/(radius*radius);
        const float strength=std::min(128.f,64.f*h)*smooth((border-4)/12);
        const int extent=int(ceilf(radius*1.5f));
        for (int j=int(cy)-extent;j<=int(cy)+extent;++j)
            for (int i=int(cx)-extent;i<=int(cx)+extent;++i) {
                if (unsigned(i)>=size || unsigned(j)>=size) continue;
                const float dx=i-cx, dy=j-cy, along=.87f*dx+.49f*dy;
                const float falloff=1-(dx*dx+dy*dy-.46f*along*along)*inv;
                if (falloff<=0) continue;
                auto& p=pixels[j*size+i];
                p=static_cast<unsigned char>(std::min(255,int(p)+int(strength*falloff*falloff)));
            }
    }
    float density(Vec p) const {
        const int x=int(p.x*scale+size*.5f), y=int(p.y*scale+size*.5f);
        if (unsigned(x)>=size || unsigned(y)>=size) return 0;
        return smooth((pixels[y*size+x]/255.f-.28f)*1.65f);
    }
};

struct GrassColors { Vec root,tip; };
GrassColors grassColors(int kind,Vec local,float dry) {
    const auto& style=styles[kind];
    Vec rootColor=style.root,tipColor=style.tip;
    if (activeMap) {
        rootColor=rootColor*.35f+local*.34f;
        tipColor=(tipColor*.48f+local*.75f)*(.96f+.08f*dry);
    } else if (kind==Meadow) {
        rootColor=rootColor+Vec{.09f,.045f,0}*dry;
        tipColor=tipColor+Vec{.24f,.032f,.087f}*dry;
    } else {
        rootColor=rootColor*.66f+local*.23f;
        tipColor=(tipColor*.74f+local*.33f)*(.94f+.11f*dry);
    }
    return {rootColor,tipColor};
}

float flowerPatch(float x,float y) { return smooth((noise(x/8,y/8,105)-.42f)*3.8f); }

// Reuse the real blade geometry for both the close mesh and the distant tuft textures.
void growClump(Mesh& grass,int kind,int i,int j,Vec anchor,float height,float phase,
               Vec rootColor,Vec tipColor,float detail,bool heads,float flowers) {
    const auto& style=styles[kind];
    const auto [x,y,rootZ]=anchor;
    const int count=3+int(detail*2+randomAt(i,j,35))+(kind==Dry ? 2 : 0);
    for (int k=0;k<count;++k) {
        const float a=Tau*(randomAt(i,j,36)+k*.382f+.10f*randomAt(i,j,41+k));
        const float c=cosf(a),s=sinf(a);
        const float h=height*(.50f+.68f*randomAt(i,j,51+k));
        const float r=.33f*randomAt(i,j,61+k),w=(.10f+.09f*randomAt(i,j,71+k))*style.width;
        const float lean=h*(.14f+.42f*randomAt(i,j,81+k))*style.lean;
        const Vec base{x+r*c,y+r*s,rootZ};
        const Vec side{-s*w,c*w,0};
        const float brightness=.80f+.34f*randomAt(i,j,91+k);
        const Vec root=rootColor*brightness,tip=tipColor*brightness;
        const float bend=1.35f*h*style.wind;
        // Blades use no atlas. Their two free texture coordinates carry the
        // tilted blade's sun response and either tip weight or root occlusion.
        const Vec normal=normalized({-c*h,-s*h,lean});
        const float facing=-.55f*normal.x-.31f*normal.y+.78f*normal.z-.26f;
        unsigned n=unsigned(grass.vertices.size());
        grass.vertices.push_back({base+side,facing,0,root,0,0});
        grass.vertices.push_back({base-side,facing,0,root,0,0});
        if ((kind==Woodland || kind==Tall) && randomAt(i,j,112+k)<detail*(kind==Woodland ? 1.f : .4f)) {
            const Vec mid=base+Vec{lean*c*.23f,lean*s*.23f,h*.66f};
            const Vec color=root*.31f+tip*.69f;
            grass.vertices.push_back({mid+side*.69f,facing,.48f,color,bend*.4f,phase});
            grass.vertices.push_back({mid-side*.69f,facing,.48f,color,bend*.4f,phase});
            grass.quad(n,n+1,n+3,n+2);
            n+=2;
        }
        grass.vertices.push_back({base+Vec{lean*c,lean*s,h},facing,1,tip,bend,phase});
        grass.indices.insert(grass.indices.end(),{n,n+1,n+2});
    }
    const bool flower=kind==Flowers;
    if (!heads || (!flower && kind!=Tall && kind!=Dry)) return;
    const float chance=flower ? (.035f+.45f*flowers) : (kind==Tall ? .48f : .13f);
    if (randomAt(i,j,106)<detail*chance) {
        const float angle=Tau*randomAt(i,j,107),c=cosf(angle),s=sinf(angle);
        const float h=height*(1.13f+.33f*randomAt(i,j,108));
        const Vec base{x,y,rootZ};
        stalk(grass,base,Vec{-s,c,0}*.047f,base+Vec{c*h*.2f,s*h*.2f,h},phase,
              h*style.wind,flower,fp::hash(i,j,109));
    }
}

// Bake a few views of each grass type once. The empty pixels stay black,
// so ordinary mip generation averages premultiplied colour and coverage.
namespace Tufts {
constexpr int size=96,variants=8,layers=Mixed*variants;
constexpr float width=3.75f;
constexpr float first=148.f,full=208.f,pairsEnd=196.f;
float scale(int kind) { return kind==Tall ? 1.87f : kind==Flowers || kind==Dry ? 1.72f : 1.48f; }

std::vector<Pixel> bake(int layer) {
    const int kind=layer/variants;
    const auto& style=styles[kind];
    const float h=(kind==Turf ? 2.5f : 2.f)*style.height;
    Mesh mesh;
    for (int n=0;n<11;++n) {
        const int seed=layer*13+n;
        const auto value=[&](int salt){return randomAt(seed,layer,salt);};
        const float x=.25f*(n-5)+.46f*(value(11)-.5f);
        // Stagger the roots and taper the outside stems. Even short turf
        // should form irregular patches rather than lines of equal height.
        const float base=h*(.50f*value(12)-.15f);
        const float stem=h*(.81f+.45f*value(13)-.15f*x*x);
        growClump(mesh,kind,seed,layer,{x,0,base},stem,
                  0,style.root*.82f+style.tip*.15f,style.tip,1,true,layer%variants>=variants/2 ? 1.f : 0.f);
    }

    // A small orthographic projection keeps the wind-blown tips and open
    // gaps between stems. It only runs when creating the preview device.
    for (auto& v:mesh.vertices) {
        v.p.x=(.5f+v.p.x/width)*size;
        v.p.y=(v.p.z+.26f*v.p.y)*size/(h*scale(kind));
        v.light=v.light*(1+.27f*v.u+.07f*v.v);
    }
    std::vector<Pixel> pixels(size*size);
    auto edge=[](Vec a,Vec b,float x,float y){return (x-a.x)*(b.y-a.y)-(y-a.y)*(b.x-a.x);};
    for (size_t i=0;i<mesh.indices.size();i+=3) {
        const auto& a=mesh.vertices[mesh.indices[i]];
        const auto& b=mesh.vertices[mesh.indices[i+1]];
        const auto& c=mesh.vertices[mesh.indices[i+2]];
        const float area=edge(a.p,b.p,c.p.x,c.p.y);
        if (fabsf(area)<.001f) continue;
        const int x0=std::max(0,int(std::min({a.p.x,b.p.x,c.p.x})));
        const int x1=std::min(size-1,int(std::max({a.p.x,b.p.x,c.p.x})));
        const int y0=std::max(0,int(std::min({a.p.y,b.p.y,c.p.y})));
        const int y1=std::min(size-1,int(std::max({a.p.y,b.p.y,c.p.y})));
        for (int y=y0;y<=y1;++y) for (int x=x0;x<=x1;++x) {
            const float u=edge(b.p,c.p,x+.5f,y+.5f)/area,v=edge(c.p,a.p,x+.5f,y+.5f)/area;
            if (u<0 || v<0 || u+v>1) continue;
            const Vec color=a.light*u+b.light*v+c.light*(1-u-v);
            const float coverage=smooth(std::min({x,size-1-x,size-1-y,y})/16.f);
            auto channel=[&](float f){return unsigned(std::clamp(f,0.f,1.f)*coverage*255+.5f);};
            pixels[y*size+x]=channel(1)<<24|channel(color.x)<<16|channel(color.y)<<8|channel(color.z);
        }
    }
    return pixels;
}
}

// Both adaptive views reuse the same persistent pairs. Keep the original
// field's additional blades separate from the denser prototype.
constexpr int patchCells=4;
Mesh fieldGrass(const GroundCover& cover, const GrassTiles& tiles, int preset, unsigned& baseCount,
                GrassShade& shade, int left, int bottom, Mesh* tufts, int side=patchCells) {
    Mesh mesh;
    const bool distantOnly=side>patchCells;
    const int passes=distantOnly ? fp::GrassDetail::ROUNDS : fp::GrassDetail::SITES;
    for (int pass=0;pass<passes;++pass) {
        const bool pair=pass<fp::GrassDetail::ROUNDS;
        for (int j=bottom;j<bottom+side;++j) for (int i=left;i<left+side;++i) {
            const int cx=i+(activeMap ? activeMap->focusX : 0),cy=j+(activeMap ? activeMap->focusY : 0);
            // The last distant patch can straddle the playable map boundary.
            if (distantOnly && (cx<0 || cy<0 || cx>=activeMap->nx || cy>=activeMap->ny)) continue;
            const fp::GrassDetail::Site tuft(cx,cy,pass);
            const float x=10*(i+tuft.u),y=10*(j+tuft.v);
            const auto sample=[&](int n){return randomAt(tuft.x,tuft.y,n);};
            int kind=preset;
            float edge;
            Vec local;
            if (activeMap) {
                const auto p=activeMap->sample(x,y,sample(115));
                if (p.style<0 || p.grass<.05f || sample(100)>=p.grass) continue;
                edge=smooth(p.grass*1.65f);
                kind=p.style;
                local=p.color;
            } else {
                if (kind==Mixed) kind=Woodland+int(grassBlend(x,y)+sample(100));
                edge=smooth((pathDistance(x,y)-5)/4.5f);
                local=kind==Meadow ? Vec{.3f,.49f,.21f} : tiles.sample(kind,x,y);
            }
            const auto& style=styles[kind];
            const float patch=clump(10*cx+10*tuft.u,10*cy+10*tuft.v);
            float density=style.density*cover.thinning(i,j);
            if (kind==Dry || kind==Woodland) density*=.24f+1.1f*smooth((patch-.2f)*1.8f);
            if (sample(33)>=density) continue;
            if (!distantOnly) edge*=cover.clearance(x,y);
            if (edge<.08f) continue;
            const float h=(kind==Turf ? 2.3f+1.4f*patch : 1.1f+1.8f*patch)
                *style.height*edge*(.76f+.48f*sample(34));
            const Vec base=style.root*.35f+local*.34f, tip=style.tip*.48f+local*.75f;
            const float phase=Tau*(x*.94f+y*.342f)/57, z=ground(x,y)-.12f;
            if (!pair) shade.add(x,y,h);
            if (pair && tufts) {
                // The same 16 rooted sites stay planted through maximum zoom.
                const float wx=10*(cx+tuft.u),wy=10*(cy+tuft.v);
                const auto tint=grassColors(kind,local,dryness(wx,wy)).tip;
                const Vec gain{tint.x/style.tip.x,tint.y/style.tip.y,tint.z/style.tip.z};
                int variant=int(fp::hash(tuft.x,tuft.y,162)%Tufts::variants);
                if (kind==Flowers) {
                    variant%=Tufts::variants/2;
                    if (sample(163)<flowerPatch(wx,wy)) variant+=Tufts::variants/2;
                }
                const float layer=float(kind*Tufts::variants+variant);
                const float gust=Tau*(wx*.94f+wy*.342f)/57+.64f*noise(wx/7,wy/7,56);
                const float half=Tufts::width*(.36f+.26f*sample(164))*sqrtf(edge)*(kind==Turf ? .8f : 1.f);
                const float angle=Tau*sample(165);
                const Vec side{half*cosf(angle),half*sinf(angle),0};
                const float top=h*Tufts::scale(kind)*(kind==Turf ? 1.14f : 1.04f);
                unsigned first=unsigned(tufts->vertices.size());
                for (float sign:{-1.f,1.f}) {
                    Vec p=Vec{x,y,z}+side*sign;
                    p.z=ground(p.x,p.y)-.12f;
                    tufts->vertices.push_back({p,sign,0,gain,layer,gust});
                    tufts->vertices.push_back({p,sign,top,gain,layer,gust});
                }
                tufts->quad(first,first+1,first+3,first+2);
            }
            if (distantOnly) continue;
            for (int n=0;n<(pair ? 2 : 4);++n) {
                const float a=Tau*(sample(36)+n*.382f+.1f*sample(41+n));
                const float c=cosf(a),s=sinf(a),r=.28f*sample(61+n);
                const float width=(.13f+.11f*sample(71+n))*style.width;
                const float slope=(.14f+.42f*sample(81+n))*style.lean;
                const float dz=h*(.5f+.68f*sample(51+n))*(pair ? 1.1f : 1.f);
                const Vec root{x+r*c,y+r*s,z}, side{-s*width,c*width,0};
                const float light=.8f+.34f*sample(91+n);
                const float facing=(.55f*c+.31f*s+.78f*slope)/sqrtf(1+slope*slope)-.26f;
                const unsigned first=unsigned(mesh.vertices.size());
                mesh.vertices.push_back({root+side,side.x,side.y,base*light,0,pair ? 1.f : 0.f});
                mesh.vertices.push_back({root-side,-side.x,-side.y,base*light,0,pair ? 1.f : 0.f});
                mesh.vertices.push_back({root+Vec{dz*slope*c,dz*slope*s,dz},facing,1,tip*light,dz*style.wind,phase});
                mesh.indices.insert(mesh.indices.end(),{first,first+1,first+2});
            }
        }
        if (pass+1==fp::GrassDetail::ROUNDS) baseCount=unsigned(mesh.indices.size());
    }
    return mesh;
}

// Use the same species, planting grid, bent blades, blossom clusters and
// wheat heads for the reference and the new view. Only the reference thins
// around the origin. Adaptive thinning follows the projected scale below.
void plantClump(Mesh& grass, const GroundCover& cover, const GrassTiles& tiles, int preset,
                GrassShade& shade, int col, int row, bool dense, Vec& anchor) {
    const int i=col+(activeMap ? activeMap->focusX*10 : 0),j=row+(activeMap ? activeMap->focusY*10 : 0);
    const float x=col+randomAt(i,j,31), y=row+randomAt(i,j,32);
    const float radius=sqrtf(x*x+y*y);
    if (!dense && radius>=195) return;
    const float detail=dense ? 1.f : 1-smooth((radius-38)/104);
    int kind=preset;
    MapTerrain::Paint paint;
    if (activeMap) {
        paint=activeMap->sample(x,y,randomAt(i,j,115));
        if (paint.grass<=.025f || paint.style<0 || randomAt(i,j,100)>=paint.grass) return;
        kind=paint.style;
    } else if (kind==Mixed) {
        const float f=grassBlend(x,y);
        kind=Woodland+int(f)+(randomAt(i,j,100)<f-floorf(f));
    }
    const auto& style=styles[kind];
    const float patch=clump(i+x-col,j+y-row), dry=dryness(i+x-col,j+y-row);
    float density=style.density;
    if (!dense) density*=(.08f+.92f*detail*detail)*(1-smooth((radius-145)/50));
    if (kind==Dry || kind==Woodland) density*=.24f+1.1f*smooth((patch-.2f)*1.8f);
    if (randomAt(i,j,33)>=density*cover.thinning(int(floorf(x/10)),int(floorf(y/10)))) return;
    const float edge=activeMap ? smooth(paint.grass*1.65f) : smooth((pathDistance(x,y)-5)/4.5f);
    if (edge<.05f) return;
    const float turf=activeMap ? 2.3f+1.4f*patch : 2.1f+.38f*patch;
    const float h0=(kind==Turf ? turf : 1.1f+1.8f*patch)*style.height;
    const float gap=kind==Meadow ? 1 : cover.clearance(x,y);
    const float height=h0*(.76f+.48f*randomAt(i,j,34))*edge*(.23f+.77f*gap);
    shade.add(x,y,height);
    const float rootZ=ground(x,y)-.12f;
    anchor={x,y,rootZ};
    const float wx=i+x-col,wy=j+y-row;
    const float phase=Tau*(wx*.94f+wy*.342f)/57+.64f*noise(wx/7,wy/7,56);
    const Vec local=activeMap ? paint.color : kind==Meadow ? Vec{} : tiles.sample(kind,x,y);
    const auto colors=grassColors(kind,local,dry);
    growClump(grass,kind,i,j,anchor,height,phase,colors.root,colors.tip,detail,
              edge>.55f && gap>.85f,kind==Flowers ? flowerPatch(wx,wy) : 0);
}

Mesh grassBlades(const GroundCover& cover, const GrassTiles& tiles, int preset, GrassShade& shade) {
    Mesh grass;
    Vec anchor{};
    for (int row=-196;row<196;++row) for (int col=-196;col<196;++col)
        plantClump(grass,cover,tiles,preset,shade,col,row,false,anchor);
    // Look up the finished mask so the result is independent of clump order.
    for (auto& v:grass.vertices) if (!v.bend) v.v=-shade.density(v.p);
    return grass;
}

// The three actors use the installed art in memory. Combine their materials for a
// single indexed draw, with a blue team tint on the marked regions only.
struct UnitAtlas {
    static constexpr int side=512;
    std::vector<Pixel> pixels;
    void load(const Files& files) {
        pixels.resize(side*side);
        int tile=0;
        for (const char* name:{"avhummer.dds","avambulance.dds","housecolor2.dds"}) {
            const auto& src=files.at(name);
            std::vector<unsigned char> data;
            int w,h;
            if (!CloudShadowBake::decodeDXT1(reinterpret_cast<const unsigned char*>(src.data()),src.size(),w,h,data)
                || w!=256 || h!=256) throw std::runtime_error("Unexpected vehicle texture");
            for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
                auto p=&data[(y*w+x)*4];
                if (tile==2) { p[2]=p[2]/5; p[1]=p[1]*3/5; }
                std::memcpy(&pixels[((tile/2)*256+y)*side+(tile%2)*256+x],p,4);
            }
            ++tile;
        }
        Bytes src=files.at("zhca_airanger.tga");
        if (read<unsigned char>(src,2)!=2 || read<unsigned short>(src,12)!=64 ||
            read<unsigned short>(src,14)!=64 || read<unsigned char>(src,16)!=32)
            throw std::runtime_error("Unexpected infantry texture");
        const int first=18+read<unsigned char>(src,0);
        for (int y=0;y<64;++y) for (int x=0;x<64;++x) {
            const int row=(src[17]&32) ? y : 63-y;
            Pixel p=read<Pixel>(src,first+4*(row*64+x));
            if (!(p>>24)) {
                const unsigned shade=(p>>16)&255;
                p=shade+((shade*3/5)<<8)+((shade/5)<<16);
            }
            pixels[(y+256)*side+x+256]=p;
        }
    }
};

struct Rotation {
    Vec xyz{};
    float w=1;
    Vec rotate(Vec v) const {
        const Vec t=cross(xyz,v)*2;
        return v+t*w+cross(xyz,t);
    }
    Rotation operator*(Rotation b) const {
        return {xyz*b.w+b.xyz*w+cross(xyz,b.xyz),w*b.w-xyz.x*b.xyz.x-xyz.y*b.xyz.y-xyz.z*b.xyz.z};
    }
};
struct Pose {
    Vec offset{};
    Rotation rot;
    Pose operator*(Pose b) const { return {offset+rot.rotate(b.offset),rot*b.rot}; }
};

// The run cycle is a W3D raw animation with XYZ and quaternion channels. Bake the
// bone-local vertices at the source frame rate, then blend adjacent frames at playback.
struct Actor {
    struct Joint { std::string name; unsigned parent; Pose rest; };
    struct Point { Vec pos,normal; };
    std::vector<Joint> joints;
    std::vector<unsigned> bones;
    Mesh shape;
    std::vector<std::vector<Point>> frames;
    float fps=0;

    void skeleton(Bytes file) {
        chunks(file,[&](unsigned type, Bytes data) {
            if (type!=0x100) return;
            chunks(data,[&](unsigned id, Bytes b) {
                if (id!=0x102) return;
                for (size_t i=0;i<b.size();i+=60) {
                    const unsigned parent=read<unsigned>(b,i+16);
                    if (joints.size()>=128 || (parent!=~0u && parent>=joints.size()))
                        throw std::runtime_error("Invalid unit hierarchy");
                    joints.push_back({field(b.substr(i,16)),parent,{read<Vec>(b,i+20),read<Rotation>(b,i+44)}});
                }
            });
        });
        if (joints.empty()) throw std::runtime_error("Missing unit skeleton");
    }
    void geometry(Bytes file, int tile) {
        chunks(file,[&](unsigned type, Bytes data) {
            if (type!=0) return;
            ModelPart m(data);
            const bool infantry=tile==3, paint=m.texture=="housecolor2.tga";
            if (infantry) {
                if (m.texture!="zhca_airanger.tga") return;
            } else if ((!paint && m.texture!=(tile ? "avambulance.tga" : "avhummer.tga")) ||
                        m.part=="TURRETUP01" || m.part=="HOUSECOLOR03") return;
            const unsigned n=m.count(), first=unsigned(shape.vertices.size());
            const auto joint=std::find_if(joints.begin(),joints.end(),[&](const Joint& j){return j.name==m.part;});
            const int slot=paint ? 2 : tile;
            const float span=infantry ? 63 : 255;
            for (unsigned i=0;i<n;++i) {
                unsigned bone=infantry ? read<unsigned short>(m.influences,i*8) : unsigned(joint-joints.begin());
                if (bone>=joints.size()) throw std::runtime_error("Missing joint for "+m.part);
                bones.push_back(bone);
                const float u=std::clamp(read<float>(m.uv,i*8),0.f,1.f);
                const float v=std::clamp(1-read<float>(m.uv,i*8+4),0.f,1.f);
                shape.vertices.push_back({read<Vec>(m.positions,i*12),((slot%2)*256+.5f+u*span)/UnitAtlas::side,
                    ((slot/2)*256+.5f+v*span)/UnitAtlas::side,read<Vec>(m.normals,i*12),0,0});
            }
            m.appendTriangles(shape,first);
        });
        if (shape.indices.empty() || shape.vertices.size()>2048) throw std::runtime_error("Invalid actor mesh");
    }

    void bake(std::vector<Pose> local) {
        for (size_t j=0;j<joints.size();++j) {
            const auto& bone=joints[j];
            local[j]=bone.rest*local[j];
            if (bone.parent!=~0u) local[j]=local[bone.parent]*local[j];
        }
        auto& result=frames.emplace_back();
        result.reserve(bones.size());
        for (size_t i=0;i<bones.size();++i) {
            const auto& p=local[bones[i]];
            const auto& v=shape.vertices[i];
            result.push_back({p.offset+p.rot.rotate(v.p),p.rot.rotate(v.light)});
        }
    }
    void run(Bytes file) {
        std::vector<std::vector<Pose>> poses;
        chunks(file,[&](unsigned type,Bytes data) {
            if (type!=0x200) return;
            chunks(data,[&](unsigned id,Bytes b) {
                if (id==0x201) {
                    const unsigned n=read<unsigned>(b,36);
                    fps=float(read<unsigned>(b,40));
                    if (n<2 || n>240 || fps<1 || fps>120) throw std::runtime_error("Invalid run cycle");
                    poses.assign(n,std::vector<Pose>(joints.size()));
                }
                if (id!=0x202) return;
                const unsigned first=read<unsigned short>(b,0),last=read<unsigned short>(b,2);
                const unsigned count=read<unsigned short>(b,4),channel=read<unsigned short>(b,6);
                const unsigned joint=read<unsigned short>(b,8);
                if (first>last || last>=poses.size() || joint>=joints.size() ||
                    !((channel<3 && count==1) || (channel==6 && count==4)))
                    throw std::runtime_error("Invalid run channel");
                for (unsigned f=first;f<=last;++f) {
                    Pose& p=poses[f][joint];
                    const size_t at=12+4*count*(f-first);
                    if (channel==6) p.rot=read<Rotation>(b,at);
                    else {
                        const float value=read<float>(b,at);
                        if (channel==0) p.offset.x=value;
                        if (channel==1) p.offset.y=value;
                        if (channel==2) p.offset.z=value;
                    }
                }
            });
        });
        if (poses.empty()) throw std::runtime_error("Missing run cycle");
        // Last frame repeats the first.
        for (size_t i=0;i+1<poses.size();++i) bake(poses[i]);
    }
    void vehicle(Bytes model, int tile) {
        skeleton(model);
        geometry(model,tile);
        constexpr int steps=32;
        for (int i=0;i<steps;++i) {
            std::vector<Pose> pose(joints.size());
            const float angle=i*Tau/(steps*2);
            for (size_t j=0;j<joints.size();++j) if (joints[j].name.find("TIRE")==0)
                pose[j].rot={{0,sinf(angle),0},cosf(angle)};
            bake(std::move(pose));
        }
    }
};

// Measure three looping paths once. Travel distance, wheel rotation and the run cycle
// stay in sync through bends. All wrap points are beyond the visible part of the meadow.
struct Route {
    static constexpr int end=450;
    std::array<float,2*end+1> arc{};
    float lane;
    explicit Route(float side) : lane(side) {
        for (int i=1;i<=2*end;++i)
            arc[i]=arc[i-1]+length(point(end-i)-point(end-i+1));
    }
    Vec point(float y) const {
        const float x=trail(y)+lane*(17+2.7f*sinf(y*.077f+lane));
        return {x,y,ground(x,y)};
    }
    float position(float distance) const {
        const float s=fmodf(distance+arc[end],arc.back());
        const int k=int(std::upper_bound(arc.begin(),arc.end(),s)-arc.begin());
        return end-k+1-(s-arc[k-1])/(arc[k]-arc[k-1]);
    }
};

struct Traffic {
    Actor car,ambulance,runner;
    Route road{0},left{-1},right{1};
    Mesh stream;
    bool ready=false, indexed=false;
    float lastTime=-1;
    void load(const Files& files,UnitAtlas& atlas) {
        if (!files.count("airngr_skn.w3d")) return;
        try {
            atlas.load(files);
            car.vehicle(files.at("avhummer.w3d"),0);
            ambulance.vehicle(files.at("avambulance.w3d"),1);
            runner.skeleton(files.at("airngr_skl.w3d"));
            runner.geometry(files.at("airngr_skn.w3d"),3);
            runner.run(files.at("airngr_rna.w3d"));
            ready=true;
            update(0);
            printf("Loaded two vehicles and infantry (%zu run poses at %.0f fps)\n",runner.frames.size(),runner.fps);
        } catch (const std::exception& e) {
            fprintf(stderr,"Moving units unavailable: %s\n",e.what());
            ready=false;
        }
    }
    void place(const Actor& actor,const Route& path,float dist,float frame,float scale) {
        const bool onFoot=path.lane!=0;
        const float y=path.position(dist),step=onFoot ? .7f : 7.f;
        Vec center=path.point(y);
        Vec ahead=path.point(y-step),behind=path.point(y+step);
        // Align the axles to a plane sampled across the road. Keep runners upright.
        if (onFoot) ahead.z=behind.z=0;
        Vec front=normalized(ahead-behind),side=normalized({-front.y,front.x,0});
        if (!onFoot) {
            const Vec l=center+side*5,r=center-side*5;
            side.z=(ground(l.x,l.y)-ground(r.x,r.y))/10;
            center.z=(ground(l.x,l.y)+ground(r.x,r.y)+ahead.z+behind.z)*.25f-.1f;
        }
        const Vec up=normalized(cross(front,side));
        side=cross(up,front);
        auto orient=[&](Vec v) { return front*v.x+side*v.y+up*v.z; };
        const size_t k=size_t(frame);
        const float a=frame-float(k);
        const auto& f0=actor.frames[k%actor.frames.size()];
        const auto& f1=actor.frames[(k+1)%actor.frames.size()];
        const unsigned first=unsigned(stream.vertices.size());
        for (size_t i=0;i<f0.size();++i) {
            auto vertex=actor.shape.vertices[i];
            vertex.p=center+orient(f0[i].pos*(1-a)+f1[i].pos*a)*scale;
            const Vec normal=orient(f0[i].normal*(1-a)+f1[i].normal*a);
            vertex.light=Vec{1,1,1}*(.72f+.46f*sunlight(normal));
            stream.vertices.push_back(vertex);
        }
        if (!indexed) for (auto index:actor.shape.indices) stream.indices.push_back(first+index);
    }
    void update(float time) {
        if (!ready || lastTime==time) return;
        stream.vertices.clear();
        constexpr int cars=14, people=44;
        constexpr float scale=.88f,speed=24.f;
        // The installed moving state travels 30 world units per run cycle.
        const float jog=30*scale*runner.fps/runner.frames.size();
        for (int i=0;i<cars;++i) {
            const auto& vehicle=i%2 ? ambulance : car;
            const float travel=time*speed;
            place(vehicle,road,travel+i*road.arc.back()/cars,
                  travel*vehicle.frames.size()/(Tau*2.82f*scale),scale);
        }
        for (const auto* bank:{&left,&right}) for (int i=0;i<people;++i) {
            const float s=randomAt(i,int(bank->lane),481);
            const float offset=(bank==&right ? 13.f : 4.f)+5*s;
            place(runner,*bank,time*jog+offset+i*bank->arc.back()/people,
                  time*runner.fps+s*runner.frames.size(),scale);
        }
        indexed=true;
        lastTime=time;
    }
};

struct Camera {
    float angle=0, tilt=.66f, distance=148, time=0;
    // W reaches the distant tufts. X and the wheel go a little farther.
    fp::GrassDetail::Level grassDetail() const { return fp::GrassDetail::Level(distance*2.05f); }
    void close() { *this={-.16f,.51f,68,time}; }
    void wide() { *this={.25f,.91f,252,time}; }
    void tactical() { *this={0,.82f,Shrubs::tacticalDistance,time}; }
    void meadow() { *this={.18f,.47f,132,time}; }
    void crown() { *this={.88f,.49f,86,time}; }
};

const char Shader[] = R"(
cbuffer View : register(b0) {
    float4 right, up, forward;
    float4 frame; // distance, time, shadow pass, target height
    float4 lighting; // sun response, root shade, sheen, inverse mask span
    float4 leaves; // transmitted sunlight, flutter, colour variation, multisample coverage
    float4 focus; // camera target offset in the gallery
    float4 density; // near and far depths, rank fade band, inverse fade band
    float tuftOpacity;
#ifdef TACTICAL_VIEW
    float viewScale, shadowExtent, depthScale;
#endif
};
#ifndef TACTICAL_VIEW
static const float viewScale=1, shadowExtent=396, depthScale=1.001;
#endif
Texture2D atlas : register(t0);
Texture2D<float> depths : register(t1);
Texture2DArray soils : register(t2);
Texture2DArray mapTiles : register(t3);
Texture2D<float> shade : register(t4);
Texture2DArray tufts : register(t5);
SamplerState trilinear : register(s0);
SamplerComparisonState shadowFilter : register(s1);
SamplerState tiling : register(s2);
struct Sample {
    float4 clipPos : SV_POSITION;
    centroid float2 uv : TEXCOORD0;
    centroid float3 tint : COLOR0;
    float3 light : TEXCOORD1;
    float range : TEXCOORD2;
    float soil : TEXCOORD3;
};
float breeze(float phase) {
    return .11*sin(frame.y*1.8-phase) + .046*sin(frame.y*3.1-phase*2);
}
Sample project(float3 p,float2 uv,float3 tint,float2 wind,float sway) {
    p.xy += float2(.94,.342)*wind.x*sway;
    p.z -= wind.x*sway*sway*.5;
    float3 sun = float3((p.xy+p.z*float2(.69,.39))/shadowExtent, .5-p.z*(forward.w>0 ? .0028 : .005));
    float3 q = p - float3(focus.xy,frame.w);
    float w = dot(q,forward.xyz)+frame.x;
    Sample o;
    o.clipPos = frame.z > 0 ? float4(sun,1) :
        float4(dot(q,right.xyz),dot(q,up.xyz),(w-1)*depthScale,w);
    o.light = float3(.5+sun.xy*float2(.5,-.5),sun.z);
    o.uv = uv;
    o.tint = tint;
    o.range = (w-frame.x)/viewScale;
    // On the static ground, wind.y carries the blend between the grass tiles.
    o.soil = right.w > 5.5 ? wind.y : right.w-1;
    return o;
}
Sample transform(float3 p:POSITION, float2 uv:TEXCOORD0, float3 tint:COLOR0, float2 wind:TEXCOORD1) {
    return project(p,uv,tint,wind,breeze(wind.y));
}
Sample leafVertex(float3 p:POSITION, float2 uv:TEXCOORD0, float3 tint:COLOR0,
                  float2 wind:TEXCOORD1, float4 cluster:TEXCOORD2) {
    float sway=breeze(wind.y);
    Sample o=project(p,uv,tint,wind,sway);
    // Keep the underlying sway in the shared shadow map. This small secondary
    // motion dies away in the distance and never moves the card's UVs.
    float flex=leaves.y*cluster.y*(1-smoothstep(110,245,o.clipPos.w));
    float phase=wind.y+cluster.z*7.7;
    float ripple=sin(frame.y*8.7-phase);
    float twist=sin(frame.y*13.6+phase*1.7);
    float3 d=float3(.19*ripple+.045*twist,.068*ripple-.074*twist,.13*twist+.045*ripple)
             * (flex*(.63+2.7*abs(sway)));
    float dw=dot(d,forward.xyz);
    o.clipPos+=float4(dot(d,right.xyz),dot(d,up.xyz),dw*depthScale,dw);
    // Multiplicative variation keeps the original blossom, autumn and snow hues.
    float warmth=leaves.z*(cluster.w*2-1)*saturate(cluster.x*3);
    o.tint*=1+warmth*float3(.21,.108,-.065);
    o.soil=cluster.x*leaves.x;
    return o;
}
Sample litBlade(float3 p:POSITION, float2 profile:TEXCOORD0, float3 tint:COLOR0, float2 wind:TEXCOORD1) {
    float sway=breeze(wind.y);
    Sample o=project(p,profile,tint,wind,sway);
    o.tint*=1+lighting.y*min(0,profile.y);
    // A broad reflection moves with the same gust that bends each tip. Never
    // brighten the ambient part of the lighting under a tree or a vehicle.
    float gleam=saturate(.39+.82*profile.x+1.85*sway);
    // Smooth the brightest tips when a blade becomes smaller than a pixel.
    float detail=1-.5*saturate((o.clipPos.w-78)/175);
    o.soil=detail*(lighting.x*profile.x+lighting.z*max(0,profile.y)*gleam*gleam);
    return o;
}
Sample denseVertex(float3 root:POSITION,float2 uv:TEXCOORD0,float3 tint:COLOR0,float2 wind:TEXCOORD1,
                   float4 offsetRank:TEXCOORD2) {
    // All vertices in a clump share the same root and rank, even on a
    // flower's petals. Fold into that root before the draw drops the clump.
    float depth=frame.x+max(0,dot(root-float3(focus.xy,frame.w),forward.xyz));
    float amount=(1+density.z)*(1-smoothstep(density.x,density.y,depth));
    float growth=saturate((amount-offsetRank.w)*density.w);
    growth=growth*growth*(3-2*growth);
    float3 p=root+offsetRank.xyz*(16*growth);
    return litBlade(p,uv,2*tint,wind*float2(16*growth,6.2831853));
}
Sample fieldVertex(float3 p:POSITION,float2 uv:TEXCOORD0,float3 tint:COLOR0,float2 wind:TEXCOORD1) {
    if (wind.x==0) {
        p.xy+=uv*focus.w*wind.y;
        tint*=1+.42*focus.w*wind.y;
        uv=0;
    }
    return litBlade(p,uv,tint,wind);
}
Sample tuftVertex(float3 root:POSITION,float2 corner:TEXCOORD0,float3 tint:COLOR0,float2 layerPhase:TEXCOORD1) {
    float top=step(.001,corner.y);
    float wave=breeze(layerPhase.y);
    // Keep the width fixed in world space, even while the camera orbits.
    // Give the tips some depth when viewed from above.
    float3 p=root;
    p.xy+=normalize(forward.xy)*top*(.42+1.04*smoothstep(.60,1,-forward.z));
    p.z+=corner.y;
    float2 uv=float2(step(0,corner.x),top);
    Sample o=project(p,uv,tint,float2(corner.y,0),wave);
    o.tint*=.94+top*wave*.4;
    // Share sunlight and fog across each distant cluster instead of
    // filtering the shadow map at every overlapping sample.
    float sun=depths.SampleCmpLevelZero(shadowFilter,o.light.xy,o.light.z-.00085);
    o.tint*=lerp(float3(.55,.64,.73),float3(1.15,1.11,1.03),sun);
    o.range=smoothstep(36,290,o.range);
    o.soil=layerPhase.x;
    return o;
}
float4 lit(Sample s, float3 albedo, float3 direct=1) {
    float sun = depths.SampleCmpLevelZero(shadowFilter,s.light.xy,s.light.z-.00085);
    float3 col = albedo*s.tint*lerp(float3(.55,.64,.73),float3(1.15,1.11,1.03)*direct,sun);
    return float4(lerp(col,float3(.74,.81,.82),smoothstep(36,290,s.range)),1);
}
float contact(float2 p) {
#ifdef GRASS_CONTACTS
    return 1-.35*focus.z*shade.Sample(trilinear,.5+p*lighting.w);
#else
    return 1;
#endif
}
void castShadow(Sample s) { clip(atlas.Sample(trilinear,s.uv).a-.36); }
float4 blade(Sample s):SV_TARGET { return lit(s,float3(1,1,1)); }
float4 shadedBlade(Sample s):SV_TARGET { return lit(s,float3(1,1,1),1+s.soil); }
float4 tuftPixel(Sample s):SV_TARGET {
    float4 t=tufts.SampleBias(trilinear,float3(s.uv,s.soil),-.8);
    float alpha=saturate(t.a*1.18)*tuftOpacity;
    if (leaves.w==0) clip(alpha-.38);
    return float4(lerp(s.tint*t.rgb/max(t.a,.06),float3(.74,.81,.82),s.range),alpha);
}
float4 actor(Sample s):SV_TARGET { return lit(s,atlas.Sample(trilinear,s.uv).rgb); }
Sample mapVertex(float3 pos:POSITION, float2 uv:TEXCOORD0, float3 tiles:COLOR0, float2 masks:TEXCOORD1,
                 out float2 weights:TEXCOORD4, out float3 world:TEXCOORD5) {
    weights=masks;
    world=pos;
    return transform(pos,(uv*32+1)/34,tiles,float2(0,0));
}
float4 mapGround(Sample s,float2 weights:TEXCOORD4,float3 world:TEXCOORD5):SV_TARGET {
    float3 ids=round(s.tint);
    float3 base=mapTiles.Sample(trilinear,float3(s.uv,ids.x)).rgb;
    float3 over=mapTiles.Sample(trilinear,float3(s.uv,ids.y)).rgb;
    float3 extra=mapTiles.Sample(trilinear,float3(s.uv,ids.z)).rgb;
    float3 albedo=lerp(lerp(base,over,saturate(weights.x)),extra,saturate(weights.y));
    float3 normal=normalize(cross(ddy(world),ddx(world)));
    if (normal.z<0) normal=-normal;
    s.tint=.57+.45*saturate(dot(normal,float3(-.55,-.31,.78)));
    return lit(s,albedo*contact(world.xy));
}
float4 canopy(Sample s):SV_TARGET {
    float4 tex = atlas.Sample(trilinear,s.uv);
    // Convert leaf-edge coverage into multisample coverage, retaining depth writes.
    float4 result = lit(s,tex.rgb);
    result.a = smoothstep(.18,.78,tex.a);
    return result;
}
float4 leafCanopy(Sample s):SV_TARGET {
    float4 tex=atlas.Sample(trilinear,s.uv);
    // Transmission is strongest at thin edges and is occluded by the same
    // shadow sample as direct light. Keep the original depth and opacity.
    // Bare twigs and snow share cutout cards with foliage. Keep their
    // nearly neutral texels cool, even when the surrounding leaves glow.
    float chroma=max(max(tex.r,tex.g),tex.b)-min(min(tex.r,tex.g),tex.b);
    float through=s.soil*(1.32-.45*tex.a)*(.15+.85*saturate((chroma-.03)*6));
    float4 result=lit(s,tex.rgb,1+through*float3(1.08,.90,.35));
    if (leaves.w>0) result.a=smoothstep(.18,.78,tex.a);
    else clip(tex.a-.5);
    return result;
}
float4 plants(Sample s):SV_TARGET {
    float4 tex = atlas.Sample(trilinear,s.uv);
    clip(tex.a-.5);
    return lit(s,tex.rgb);
}
float hash(float2 p) {
    float3 v = frac(p.xyx*float3(.1031,.1030,.0973));
    v += dot(v,v.yzx+33.33);
    return frac((v.x+v.y)*v.z);
}
float noise(float2 p) {
    float2 i=floor(p), f=frac(p);
    f=f*f*(3-2*f);
    return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),
                lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);
}
float4 meadow(Sample s):SV_TARGET {
    float2 p=s.uv;
    float grain=noise(p*3)*.40+noise(p*1.4)*.33+noise(p*.4)*.27;
    float field=noise(p*.029)*.45+noise(p*.113)*.28+grain*.27;
    float trail=abs(p.x-12*sin(p.y*.032+.5)-4*sin(p.y*.057))-3.5;
    float edge=trail+noise(p/4)*3+grain*3;
    float3 turf=lerp(float3(.235,.296,.135),float3(.64,.62,.325),field);
    if (s.soil>=0) {
        float2 uv=p*float2(.025,-.025);
        float layer=clamp(s.soil,0,4);
        float3 a=soils.Sample(tiling,float3(uv,floor(layer))).rgb;
        float3 b=soils.Sample(tiling,float3(uv,ceil(layer))).rgb;
        // Keep the painted detail but leave headroom for sunlit blades above it.
        turf=lerp(turf,lerp(a,b,frac(layer)),.76)*(.67+.26*field);
    }
    float3 dirt=lerp(float3(.40,.29,.18),float3(.80,.71,.52),grain);
    float3 color=lerp(dirt,turf,smoothstep(4,10,edge))*(.61+grain*.78);
    return lit(s,color*contact(p));
}
)";

void check(HRESULT result) {
    if (FAILED(result)) {
        char msg[80];
        snprintf(msg,sizeof(msg),"Direct3D failed (0x%08lX)",static_cast<unsigned long>(result));
        throw std::runtime_error(msg);
    }
}

struct Batch {
    ComPtr<ID3D11Buffer> vertices, indices;
    UINT count = 0, stride = 0;
    template<class Geometry>
    void upload(ID3D11Device* device, const Geometry& mesh, bool animate=false) {
        if (mesh.indices.empty()) { *this=Batch{}; return; }
        stride=sizeof(mesh.vertices[0]);
        auto buffer = [&](const auto& data, UINT flags, ID3D11Buffer** out) {
            D3D11_BUFFER_DESC d = {};
            d.ByteWidth = UINT(data.size()*sizeof(data[0]));
            d.BindFlags = flags;
            d.Usage = D3D11_USAGE_IMMUTABLE;
            if (animate && flags==D3D11_BIND_VERTEX_BUFFER) {
                d.Usage=D3D11_USAGE_DYNAMIC;
                d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            }
            D3D11_SUBRESOURCE_DATA initial = {data.data(),0,0};
            check(device->CreateBuffer(&d,&initial,out));
        };
        buffer(mesh.vertices,D3D11_BIND_VERTEX_BUFFER,&vertices);
        buffer(mesh.indices,D3D11_BIND_INDEX_BUFFER,&indices);
        count = UINT(mesh.indices.size());
    }
    void draw(ID3D11DeviceContext* dc, UINT limit=~0u, UINT first=0) const {
        if (first>=count || !limit) return;
        UINT offset = 0;
        dc->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&offset);
        dc->IASetIndexBuffer(indices.Get(),DXGI_FORMAT_R32_UINT,0);
        dc->DrawIndexed(std::min(count-first,limit),first,0);
    }
};

// A clump's rank decides how long it survives as blades become smaller.
// The first 16 paired sites per terrain cell stay in both views. A further
// 94 five-blade clumps give the close-up the reference's ~500 blades per cell.
constexpr int detailSites=94;
constexpr float nearDepth=86.f, farDepth=239.f, fadeBand=.09f, focal=2.35f;
float detailAmount(float depth) {
    return (1+fadeBand)*(1-smooth((depth-nearDepth)/(farDepth-nearDepth)));
}

struct DenseVertex {
    // Keep the exact root and pack the small offsets and blade attributes.
    // Sixteen world units covers the tallest seed head and the largest bend.
    Vec root;
    short offsetRank[4],profile[2];
    unsigned tint;
    short wind[2];
    static short snorm(float v) {
        return short(std::clamp(v,-1.f,1.f)*32767.f+(v<0 ? -.5f : .5f));
    }
    DenseVertex(const Vertex& v,Vec anchor,float rank) : root(anchor) {
        const auto d=(v.p-root)*(1.f/16);
        offsetRank[0]=snorm(d.x); offsetRank[1]=snorm(d.y); offsetRank[2]=snorm(d.z);
        offsetRank[3]=snorm(rank);
        profile[0]=snorm(v.u); profile[1]=snorm(v.v);
        auto color=[](float c){return unsigned(std::clamp(c,0.f,2.f)*511.5f+.5f);};
        tint=color(v.light.x)|(color(v.light.y)<<10)|(color(v.light.z)<<20);
        wind[0]=snorm(v.bend/16);
        const float cycles=v.phase/Tau;
        wind[1]=snorm(cycles-floorf(cycles));
    }
};
static_assert(sizeof(DenseVertex)==32);
struct DenseMesh {
    std::vector<DenseVertex> vertices;
    std::vector<unsigned> indices;

    void shadeRoots(const GrassShade& shade) {
        for (auto& v:vertices) if (!v.wind[0]) {
            const Vec p=v.root+Vec{float(v.offsetRank[0]),float(v.offsetRank[1]),0}*(16.f/32767);
            v.profile[1]=DenseVertex::snorm(-shade.density(p));
        }
    }
};

struct GrassPatch {
    Batch field,dense,tufts;
    unsigned baseCount=0;
    std::array<unsigned,detailSites> ends{};
    Vec center{},extent{};

    DenseMesh build(ID3D11Device* device,const GroundCover& cover,const GrassTiles& tiles,int style,
                    int left,int bottom,GrassShade& fieldShade,GrassShade* denseShade,int side=patchCells) {
        DenseMesh detail;
        Mesh distant;
        Mesh basic=fieldGrass(cover,tiles,style,baseCount,fieldShade,left,bottom,denseShade ? &distant : nullptr,side);
        field.upload(device,basic);
        tufts.upload(device,distant);
        const float half=5*side, x=left*10+half,y=bottom*10+half;
        // Include the tips at maximum gust and the adaptive pairs' root spread.
        float low=1e6f,high=-1e6f;
        extent={half+1,half+1,0};
        auto bounds=[&](const Vertex& v) {
            extent.x=std::max(extent.x,fabsf(v.p.x-x)+.15f*v.bend);
            extent.y=std::max(extent.y,fabsf(v.p.y-y)+.06f*v.bend);
            low=std::min(low,v.p.z-.013f*v.bend);
            high=std::max(high,v.p.z);
        };
        for (const auto& v:basic.vertices) bounds(v);
        for (const auto& v:distant.vertices) if (v.v) {
            const float reach=1.5f+.16f*v.v;
            extent.x=std::max(extent.x,fabsf(v.p.x-x)+reach);
            extent.y=std::max(extent.y,fabsf(v.p.y-y)+reach);
            low=std::min(low,v.p.z);
            high=std::max(high,v.p.z+v.v);
        }
        if (denseShade && side==patchCells) {
            // Bound what can ever appear here, even at the widest aspect
            // and at any orbit angle. In camera coordinates each visible
            // point lies inside (width/focal, height/focal, 1) times depth.
            const float radius=hypotf(std::max(0.f,fabsf(x)-half),std::max(0.f,fabsf(y)-half));
            const float aspect=float(Width)/ViewHeight;
            const float cone=sqrtf(1+(aspect*aspect+1)/(focal*focal));
            const float maxRank=detailAmount((radius-16.f)/cone);
            Mesh temp;
            for (int pass=0;pass<detailSites;++pass) {
                if (pass*.01f<maxRank) {
                    for (int j=bottom;j<bottom+patchCells;++j) for (int i=left;i<left+patchCells;++i) {
                        const int cx=i+(activeMap ? activeMap->focusX : 0);
                        const int cy=j+(activeMap ? activeMap->focusY : 0);
                        // Coprime stride visits different squares of the 10x10
                        // grid in each pass. Seeds survive a map camera move.
                        const int k=(37*pass+fp::hash(cx,cy,fp::SALT_RANK)%100)%100;
                        const float rank=.01f*(pass+randomAt(10*cx+k%10,10*cy+k/10,204));
                        const auto start=temp.vertices.size();
                        Vec anchor{};
                        plantClump(temp,cover,tiles,style,*denseShade,10*i+k%10,10*j+k/10,true,anchor);
                        for (size_t v=start;v<temp.vertices.size();++v) {
                            const auto& blade=temp.vertices[v];
                            detail.vertices.emplace_back(blade,anchor,rank);
                            bounds(blade);
                        }
                    }
                }
                ends[pass]=unsigned(temp.indices.size());
            }
            detail.indices=std::move(temp.indices);
        }
        if (low<=high) {
            center={x,y,(low+high)*.5f};
            extent.z=(high-low)*.5f+.001f; // packed offset rounding
        }
        return detail;
    }

    float bound(Vec plane) const {
        return fabsf(plane.x)*extent.x+fabsf(plane.y)*extent.y+fabsf(plane.z)*extent.z;
    }

    // Use the same four clip planes for both adaptive views. The nearest
    // projected root is a conservative limit on the number of batches drawn.
    bool visible(Vec right,Vec up,Vec forward,float distance,float& nearest) const {
        const Vec q=center-Vec{0,0,9};
        for (Vec plane:{forward+right,forward-right,forward+up,forward-up})
            if (distance+dot(q,plane)+bound(plane)<0) return false;
        nearest=distance+std::max(0.f,dot(q,forward)-bound(forward));
        return true;
    }
};

struct Preview {
    static constexpr int ShadowSize = 3072;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> dc;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11Texture2D> target, multisampled;
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> depth, sunDepth;
    ComPtr<ID3D11ShaderResourceView> atlas, treeAtlas, unitAtlas, soilAtlas, sun;
    ComPtr<ID3D11VertexShader> vs,mapVS,litBladeVS,leafVS;
    ComPtr<ID3D11PixelShader> mapPS,shadedMapPS,shadedGroundPS,shadedBladePS;
    ComPtr<ID3D11ShaderResourceView> contactMasks[GrassCount];
    ComPtr<ID3D11ShaderResourceView> mapArt;
    ComPtr<ID3D11PixelShader> grassPS, groundPS, sunPS, bladePS, canopyPS, actorPS, leafPS;
    ComPtr<ID3D11BlendState> coverage;
    ComPtr<ID3D11Buffer> constants, leafStream;
    ComPtr<ID3D11InputLayout> layout,leafLayout;
    ComPtr<ID3D11SamplerState> linear, compare, tileSampler;
    ComPtr<ID3D11RasterizerState> raster;
    Batch terrain[2], forest[2], grass[GrassCount+1], standing, flat, actors;
    Batch oldStanding, oldFlat;
    ComPtr<ID3D11VertexShader> fieldVS,denseVS;
    ComPtr<ID3D11VertexShader> tuftVS;
    ComPtr<ID3D11PixelShader> tuftPS;
    ComPtr<ID3D11ShaderResourceView> tuftAtlas;
    ComPtr<ID3D11InputLayout> denseLayout;
    std::vector<GrassPatch> fields[GrassCount];
    ComPtr<ID3D11ShaderResourceView> fieldMasks[GrassCount],denseMasks[GrassCount];
    bool fieldTest,densityTest,shrubTest,reference=false;
    unsigned grassTriangles[2]={},coverTriangles[2]={};
    const char* grassName(bool right) const {
        if (shrubTest) return right ? "After" : "Before";
        if (densityTest) return right ? "Dense adaptive" : reference ? "Dense reference" : "Adaptive grass";
        if (fieldTest) return right ? "Adaptive grass" : "Dense reference";
        return right ? "Grass lighting" : "Unlit grass";
    }
    GrassTiles tiles;
    MapTerrain map;
    GroundCover cover;
    int selected=Mixed, pinned=-1;
    Traffic traffic;
    Grove grove;
    bool blades=true, foliage=true, units=true, overview=false, clearRoute=true;
    bool lightingTest=true,leafTest=false;
    int effects=AllLighting,leafEffects=AllLeaves;
    bool compareLighting() const { return !leafTest && lightingTest && blades && pinned<0; }
    std::string timings;

    explicit Preview(HWND window, const fs::path& data={}, const std::string& preset={},
                     int style=Mixed, int pin=-1, bool inspect=false, int x=grassSites[0].x, int y=grassSites[0].y,
                     bool testField=false, bool testDensity=false, int adapterIndex=-1, bool testShrubs=false)
                     : fieldTest(testField),densityTest(testDensity),shrubTest(testShrubs),selected(style),pinned(pin) {
        DXGI_SWAP_CHAIN_DESC s = {};
        s.BufferDesc = {Width,Height,{0,1},DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED,DXGI_MODE_SCALING_UNSPECIFIED};
        s.BufferCount=2; s.SampleDesc.Count=1; s.Windowed=TRUE;
        s.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; s.OutputWindow=window;
        ComPtr<IDXGIAdapter1> adapter;
        if (adapterIndex>=0) {
            ComPtr<IDXGIFactory1> factory;
            check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
            check(factory->EnumAdapters1(UINT(adapterIndex),&adapter));
        }
        const auto driver=adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
        check(D3D11CreateDeviceAndSwapChain(adapter.Get(),driver,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,window ? &s : nullptr,window ? swap.GetAddressOf() : nullptr,&device,nullptr,&dc));
        if (swap) check(swap->GetBuffer(0,IID_PPV_ARGS(&target)));
        else {
            D3D11_TEXTURE2D_DESC d = {};
            d.Width=Width; d.Height=Height; d.Format=s.BufferDesc.Format;
            d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_RENDER_TARGET;
            check(device->CreateTexture2D(&d,nullptr,&target));
        }
        // Use the same edge smoothing for both views. Resolve before the labels and include
        // the resolve in timings. Shadow depth remains single-sampled.
        UINT colorLevels=0, depthLevels=0;
        check(device->CheckMultisampleQualityLevels(s.BufferDesc.Format,4,&colorLevels));
        check(device->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT,4,&depthLevels));
        if (colorLevels && depthLevels) {
            D3D11_TEXTURE2D_DESC d = {};
            d.Width=Width; d.Height=Height; d.Format=s.BufferDesc.Format;
            d.MipLevels=d.ArraySize=1; d.SampleDesc.Count=4;
            d.BindFlags=D3D11_BIND_RENDER_TARGET;
            check(device->CreateTexture2D(&d,nullptr,&multisampled));
        }
        check(device->CreateRenderTargetView(multisampled ? multisampled.Get() : target.Get(),nullptr,&color));
        TreeAtlas textures;
        const auto files=installedArt(data,map);
        tiles.load(files);
        grove.load(files,textures,preset);
        UnitAtlas uniforms;
        traffic.load(files,uniforms);
        if (traffic.ready) actors.upload(device.Get(),traffic.stream,true);
        makeTextures(textures,uniforms);
        makeShaders();
        setScene(inspect && map.available,x,y,style,pin);
    }
    ~Preview() { if (activeMap==&map) activeMap=nullptr; }

    void setScene(bool inspect,int x,int y,int style,int pin) {
        activeMap=inspect ? &map : nullptr;
        clearRoute=true;
        if (inspect) {
            map.focus(x,y);
            style=Mixed;
            pin=-1;
            terrain[0].upload(device.Get(),map.land(shrubTest));
            terrain[1]=Batch{};
            // The convoy is a visual scale reference. Do not send it across cliff faces.
            for (int i=-100;i<=130 && clearRoute;i+=4) for (int lane=-1;lane<=1;++lane) {
                const auto p=(lane<0 ? traffic.left : lane>0 ? traffic.right : traffic.road).point(float(i));
                if (map.cell(map.focusX+int(floorf(p.x/10)),map.focusY+int(floorf(p.y/10))).blocked ||
                    fabsf(ground(p.x,p.y+5)-ground(p.x,p.y-5))>4.8f) clearRoute=false;
            }
        } else {
            terrain[0].upload(device.Get(),makeGround(false));
            terrain[1].upload(device.Get(),makeGround(true));
        }
        plantTrees();
        for (auto& batch:grass) batch=Batch{};
        for (auto& patches:fields) patches.clear();
        if (!shrubTest) grass[0].upload(device.Get(),standardGrass(cover));
        selectGrass(style,pin);
        if (traffic.ready) {
            traffic.road=Route(0); traffic.left=Route(-1); traffic.right=Route(1);
            traffic.lastTime=-1;
        }
    }

    void uploadShade(const GrassShade& shade,ComPtr<ID3D11ShaderResourceView>& dest) {
        D3D11_TEXTURE2D_DESC d={};
        d.Width=d.Height=GrassShade::size;
        d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8_UNORM;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> mask;
        check(device->CreateTexture2D(&d,nullptr,&mask));
        check(device->CreateShaderResourceView(mask.Get(),nullptr,dest.ReleaseAndGetAddressOf()));
        dc->UpdateSubresource(mask.Get(),0,nullptr,shade.pixels.data(),GrassShade::size,0);
        dc->GenerateMips(dest.Get());
    }

    void buildField(int style) {
        constexpr int limit=GroundCover::localExtent-1;
        static_assert(2*limit%patchCells==0);
        auto& patches=fields[style];
        GrassShade fieldShade,denseShade;
        // Wait for the next row's shadows before shading the roots on a
        // patch boundary. Keep at most two rows of detail on the CPU.
        std::vector<DenseMesh> pending;
        size_t ready=0;
        auto finishRow=[&]() {
            for (auto& mesh:pending) {
                mesh.shadeRoots(denseShade);
                patches[ready++].dense.upload(device.Get(),mesh);
            }
        };
        for (int j=-limit;j<limit;j+=patchCells) {
            std::vector<DenseMesh> row;
            for (int k=-limit;k<limit;k+=patchCells) {
                auto& patch=patches.emplace_back();
                auto detail=patch.build(device.Get(),cover,tiles,style,k,j,fieldShade,densityTest ? &denseShade : nullptr);
                if (densityTest) row.push_back(std::move(detail));
            }
            finishRow();
            pending=std::move(row);
        }
        finishRow();
        if (shrubTest && activeMap) {
            // Outside the close mesh, retain the same sixteen wind-blown tuft
            // sites per cell. Larger batches only change culling granularity.
            constexpr int step=12;
            static_assert(2*limit%step==0);
            const int x0=-limit-std::max(0,(map.focusX-limit+step-1)/step)*step;
            const int y0=-limit-std::max(0,(map.focusY-limit+step-1)/step)*step;
            for (int y=y0;y<map.ny-map.focusY;y+=step) for (int x=x0;x<map.nx-map.focusX;x+=step) {
                if (x>=-limit && x<limit && y>=-limit && y<limit) continue;
                patches.emplace_back().build(device.Get(),cover,tiles,style,x,y,fieldShade,&denseShade,step);
            }
        }
        patches.erase(std::remove_if(patches.begin(),patches.end(),
            [](const GrassPatch& p){return !p.field.count && !p.dense.count && !p.tufts.count;}),patches.end());
        uploadShade(fieldShade,fieldMasks[style]);
        if (densityTest) uploadShade(denseShade,denseMasks[style]);
    }

    // Reference, adaptive and dense grass have different root locations.
    // Keep their ground shadows separate even when both panes share a camera.
    void selectGrass(int style,int pin) {
        selected=style;
        pinned=pin;
        for (int i=0;i<GrassCount;++i) {
            auto& batch=grass[i+1];
            if (i!=selected && i!=pinned) {
                batch=Batch{};
                fields[i].clear();
                contactMasks[i].Reset();
                fieldMasks[i].Reset();
                denseMasks[i].Reset();
            }
        }
        for (int i=0;i<GrassCount;++i) {
            if (i!=selected && i!=pinned) continue;
            auto& batch=grass[i+1];
            if (!shrubTest && !batch.count) {
                GrassShade shade;
                batch.upload(device.Get(),grassBlades(cover,tiles,i,shade));
                uploadShade(shade,contactMasks[i]);
            }
            if (fieldTest && i==selected && fields[i].empty()) buildField(i);
        }
        timings.clear();
    }

    void plantTrees() {
        const bool whole=shrubTest && activeMap;
        cover=GroundCover(whole ? std::max(map.nx,map.ny)+1 : GroundCover::localExtent);
        std::vector<LeafData> leaves;
        const Mesh standard=grove.plant(false,&cover,nullptr,whole), enhanced=grove.plant(true,nullptr,&leaves,whole);
        if (standard.indices!=enhanced.indices || standard.vertices.size()!=enhanced.vertices.size() ||
            leaves.size()!=enhanced.vertices.size() || (!activeMap && standard.indices.empty()))
            throw std::runtime_error("Tree geometry differs between views");
        forest[0].upload(device.Get(),standard);
        forest[1].upload(device.Get(),enhanced);
        leafStream.Reset();
        if (!leaves.empty()) {
            D3D11_BUFFER_DESC desc={};
            desc.ByteWidth=UINT(leaves.size()*sizeof(LeafData));
            desc.Usage=D3D11_USAGE_IMMUTABLE;
            desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA data={leaves.data(),0,0};
            check(device->CreateBuffer(&desc,&data,&leafStream));
        }
        if (shrubTest) {
            cover.build(CoverPass::Before);
            Shrubs::foldReference(cover.standing);
            Shrubs::foldReference(cover.flat);
            oldStanding.upload(device.Get(),cover.standing);
            oldFlat.upload(device.Get(),cover.flat);
            cover.standing=Mesh{};
            cover.flat=Mesh{};
        }
        cover.build(shrubTest ? CoverPass::After : CoverPass::Standard);
        standing.upload(device.Get(),cover.standing);
        flat.upload(device.Get(),cover.flat);
        // The tree positions stay fixed when switching species, so only the litter changes.
        cover.standing=Mesh{};
        cover.flat=Mesh{};
        timings.clear();
    }

    void makeTextures(const TreeAtlas& trees, const UnitAtlas& uniforms) {
        D3D11_TEXTURE2D_DESC d = {};
        d.Width=Width; d.Height=Height; d.MipLevels=d.ArraySize=1; d.SampleDesc.Count=multisampled ? 4 : 1;
        d.Format=DXGI_FORMAT_D32_FLOAT; d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> screen, light, image;
        check(device->CreateTexture2D(&d,nullptr,&screen));
        check(device->CreateDepthStencilView(screen.Get(),nullptr,&depth));
        d.Width=d.Height=ShadowSize; d.Format=DXGI_FORMAT_R32_TYPELESS; d.SampleDesc.Count=1;
        d.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
        check(device->CreateTexture2D(&d,nullptr,&light));
        D3D11_DEPTH_STENCIL_VIEW_DESC z = {};
        z.Format=DXGI_FORMAT_D32_FLOAT; z.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        check(device->CreateDepthStencilView(light.Get(),&z,&sunDepth));
        D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
        srv.Format=DXGI_FORMAT_R32_FLOAT; srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels=1;
        check(device->CreateShaderResourceView(light.Get(),&srv,&sun));
        d.Width=AtlasW; d.Height=AtlasH; d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.MipLevels=0; d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        check(device->CreateTexture2D(&d,nullptr,&image));
        check(device->CreateShaderResourceView(image.Get(),nullptr,&atlas));
        dc->UpdateSubresource(image.Get(),0,nullptr,foliagePixels().data(),AtlasW*4,0);
        dc->GenerateMips(atlas.Get());
        if (densityTest) {
            D3D11_TEXTURE2D_DESC desc=d;
            desc.Width=desc.Height=Tufts::size;
            desc.ArraySize=Tufts::layers;
            ComPtr<ID3D11Texture2D> sheet;
            check(device->CreateTexture2D(&desc,nullptr,&sheet));
            check(device->CreateShaderResourceView(sheet.Get(),nullptr,&tuftAtlas));
            sheet->GetDesc(&desc);
            for (int i=0;i<Tufts::layers;++i)
                dc->UpdateSubresource(sheet.Get(),D3D11CalcSubresource(0,i,desc.MipLevels),nullptr,
                    Tufts::bake(i).data(),desc.Width*4,0);
            dc->GenerateMips(tuftAtlas.Get());
            dc->PSSetShaderResources(5,1,tuftAtlas.GetAddressOf());
        }
        if (map.available) {
            D3D11_TEXTURE2D_DESC desc=d;
            desc.Width=desc.Height=MapTerrain::pitch;
            desc.ArraySize=UINT(map.owner.size());
            ComPtr<ID3D11Texture2D> surface;
            check(device->CreateTexture2D(&desc,nullptr,&surface));
            check(device->CreateShaderResourceView(surface.Get(),nullptr,&mapArt));
            surface->GetDesc(&desc);
            for (UINT i=0;i<desc.ArraySize;++i)
                dc->UpdateSubresource(surface.Get(),D3D11CalcSubresource(0,i,desc.MipLevels),nullptr,
                    map.texelsBGRA.data()+i*desc.Width*desc.Height,desc.Width*4,0);
            dc->GenerateMips(mapArt.Get());
            dc->PSSetShaderResources(3,1,mapArt.GetAddressOf());
        }
        {
            D3D11_TEXTURE2D_DESC desc=d;
            desc.Width=desc.Height=GrassTiles::side;
            desc.ArraySize=GrassTiles::count;
            ComPtr<ID3D11Texture2D> soils;
            check(device->CreateTexture2D(&desc,nullptr,&soils));
            check(device->CreateShaderResourceView(soils.Get(),nullptr,&soilAtlas));
            soils->GetDesc(&desc);
            for (int layer=0;layer<GrassTiles::count;++layer)
                dc->UpdateSubresource(soils.Get(),D3D11CalcSubresource(0,layer,desc.MipLevels),
                    nullptr,tiles.pixels[layer].data(),desc.Width*4,0);
            dc->GenerateMips(soilAtlas.Get());
            dc->PSSetShaderResources(2,1,soilAtlas.GetAddressOf());
        }
        if (traffic.ready) {
            d.Width=d.Height=UnitAtlas::side;
            ComPtr<ID3D11Texture2D> sheet;
            check(device->CreateTexture2D(&d,nullptr,&sheet));
            check(device->CreateShaderResourceView(sheet.Get(),nullptr,&unitAtlas));
            dc->UpdateSubresource(sheet.Get(),0,nullptr,uniforms.pixels.data(),d.Width*4,0);
            dc->GenerateMips(unitAtlas.Get());
        }
        if (!trees.tiles.empty()) {
            d.Width=TreeAtlas::width; d.Height=TreeAtlas::height;
            d.MipLevels=TreeAtlas::levels; d.Format=DXGI_FORMAT_BC3_UNORM;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE; d.MiscFlags=0; d.Usage=D3D11_USAGE_IMMUTABLE;
            D3D11_SUBRESOURCE_DATA data[TreeAtlas::levels]={};
            for (unsigned i=0;i<TreeAtlas::levels;++i)
                data[i]={trees.mips[i].data(),(d.Width>>i)*4,0};
            ComPtr<ID3D11Texture2D> treeTexture;
            check(device->CreateTexture2D(&d,data,&treeTexture));
            check(device->CreateShaderResourceView(treeTexture.Get(),nullptr,&treeAtlas));
        }

        D3D11_SAMPLER_DESC sm = {};
        sm.AddressU=sm.AddressV=sm.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR; sm.MaxLOD=5;
        sm.ComparisonFunc=D3D11_COMPARISON_NEVER;
        check(device->CreateSamplerState(&sm,&linear));
        sm.AddressU=sm.AddressV=D3D11_TEXTURE_ADDRESS_WRAP;
        check(device->CreateSamplerState(&sm,&tileSampler));
        sm.AddressU=sm.AddressV=D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sm.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;
        check(device->CreateSamplerState(&sm,&compare));
        dc->PSSetSamplers(0,1,linear.GetAddressOf());
        dc->PSSetSamplers(1,1,compare.GetAddressOf());
        if (densityTest) dc->VSSetSamplers(1,1,compare.GetAddressOf());
        dc->PSSetSamplers(2,1,tileSampler.GetAddressOf());
        dc->PSSetShaderResources(0,1,atlas.GetAddressOf());
    }

    void makeShaders() {
        auto compile = [this](const char* entry, const char* profile, bool contacts=false) {
            ComPtr<ID3DBlob> code, error;
            D3D_SHADER_MACRO defs[3]={};
            int count=0;
            if (contacts) defs[count++]={"GRASS_CONTACTS","1"};
            if (shrubTest) defs[count++]={"TACTICAL_VIEW","1"};
            HRESULT hr=D3DCompile(Shader,strlen(Shader),nullptr,defs,nullptr,entry,profile,0,0,&code,&error);
            if (FAILED(hr) && error) throw std::runtime_error(static_cast<char*>(error->GetBufferPointer()));
            check(hr);
            return code;
        };
        auto v=compile("transform","vs_5_0");
        check(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs));
        auto mv=compile("mapVertex","vs_5_0");
        check(device->CreateVertexShader(mv->GetBufferPointer(),mv->GetBufferSize(),nullptr,&mapVS));
        auto bv=compile("litBlade","vs_5_0");
        auto fv=compile("fieldVertex","vs_5_0");
        check(device->CreateVertexShader(fv->GetBufferPointer(),fv->GetBufferSize(),nullptr,&fieldVS));
        check(device->CreateVertexShader(bv->GetBufferPointer(),bv->GetBufferSize(),nullptr,&litBladeVS));
        auto lv=compile("leafVertex","vs_5_0");
        check(device->CreateVertexShader(lv->GetBufferPointer(),lv->GetBufferSize(),nullptr,&leafVS));
        auto pixel = [&](const char* entry, ID3D11PixelShader** dest, bool contacts=false) {
            auto p=compile(entry,"ps_5_0",contacts);
            check(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,dest));
        };
        pixel("plants",&grassPS); pixel("meadow",&groundPS); pixel("castShadow",&sunPS);
        pixel("blade",&bladePS);
        pixel("shadedBlade",&shadedBladePS);
        pixel("mapGround",&shadedMapPS,true);
        pixel("meadow",&shadedGroundPS,true);
        pixel("canopy",&canopyPS);
        pixel("leafCanopy",&leafPS);
        pixel("actor",&actorPS);
        pixel("mapGround",&mapPS);
        D3D11_BLEND_DESC blend = {};
        blend.AlphaToCoverageEnable=TRUE;
        blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        check(device->CreateBlendState(&blend,&coverage));
        D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32_FLOAT,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R8G8B8A8_UNORM,1,0,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        check(device->CreateInputLayout(elements,4,v->GetBufferPointer(),v->GetBufferSize(),&layout));
        check(device->CreateInputLayout(elements,5,lv->GetBufferPointer(),lv->GetBufferSize(),&leafLayout));
        if (densityTest) {
            auto tv=compile("tuftVertex","vs_5_0");
            check(device->CreateVertexShader(tv->GetBufferPointer(),tv->GetBufferSize(),nullptr,&tuftVS));
            pixel("tuftPixel",&tuftPS);
            auto dv=compile("denseVertex","vs_5_0");
            check(device->CreateVertexShader(dv->GetBufferPointer(),dv->GetBufferSize(),nullptr,&denseVS));
            elements[1]={"TEXCOORD",0,DXGI_FORMAT_R16G16_SNORM,0,20,D3D11_INPUT_PER_VERTEX_DATA,0};
            elements[2]={"COLOR",0,DXGI_FORMAT_R10G10B10A2_UNORM,0,24,D3D11_INPUT_PER_VERTEX_DATA,0};
            elements[3]={"TEXCOORD",1,DXGI_FORMAT_R16G16_SNORM,0,28,D3D11_INPUT_PER_VERTEX_DATA,0};
            elements[4]={"TEXCOORD",2,DXGI_FORMAT_R16G16B16A16_SNORM,0,12,D3D11_INPUT_PER_VERTEX_DATA,0};
            check(device->CreateInputLayout(elements,5,dv->GetBufferPointer(),dv->GetBufferSize(),&denseLayout));
        }
        dc->IASetInputLayout(layout.Get());
        dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_BUFFER_DESC b = {};
        b.ByteWidth=9*16; b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&b,nullptr,&constants));
        dc->VSSetConstantBuffers(0,1,constants.GetAddressOf());
        dc->PSSetConstantBuffers(0,1,constants.GetAddressOf());
        dc->VSSetShader(vs.Get(),nullptr,0);
        D3D11_RASTERIZER_DESC state = {};
        state.FillMode=D3D11_FILL_SOLID; state.CullMode=D3D11_CULL_NONE; state.DepthClipEnable=TRUE;
        state.MultisampleEnable=TRUE;
        check(device->CreateRasterizerState(&state,&raster));
        dc->RSSetState(raster.Get());
    }

    // One discard per animation tick, shared by both viewports and their shadows.
    void animate(float time) {
        if (!units || !traffic.ready || !clearRoute || traffic.lastTime==time) return;
        traffic.update(time);
        D3D11_MAPPED_SUBRESOURCE dest;
        check(dc->Map(actors.vertices.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&dest));
        const auto& vertices=traffic.stream.vertices;
        std::memcpy(dest.pData,vertices.data(),vertices.size()*sizeof(Vertex));
        dc->Unmap(actors.vertices.Get(),0);
    }

    void view(int mode, const Camera& cam, int left, int width, bool reuseShadows=false) {
        const bool oldCover=shrubTest && !mode;
        const Batch& upright=oldCover ? oldStanding : standing;
        const Batch& groundPieces=oldCover ? oldFlat : flat;
        const int style=(!leafTest && mode==0 && pinned>=0) ? pinned : selected;
        const int enhanced=leafTest || mode || pinned>=0 || compareLighting();
        const bool useBlades=enhanced && blades;
        const bool adaptive=fieldTest && compareLighting() && (mode || (densityTest && !reference));
        const bool dense=adaptive && densityTest && (mode || shrubTest);
        const auto level=cam.grassDetail();
        const int active=useBlades && lightingTest && (fieldTest || leafTest || mode || pinned>=0) ? effects : 0;
        const int leafMask=leafTest && mode && leafStream ? leafEffects : 0;
        const bool lightBlades=(active & (Sunlight|DenseRoots|Highlights))!=0;
        ID3D11ShaderResourceView* trees=!activeMap && grove.generated() ? atlas.Get() : treeAtlas.Get();
        const float ca=cosf(cam.angle), sa=sinf(cam.angle), ct=cosf(cam.tilt), st=sinf(cam.tilt);
        const float f=focal, fx=f*ViewHeight/width;
        // Use the projected sun direction from the shadow pass. Transmission
        // peaks when looking through the crown towards the sun.
        const float backlight=smooth(.5f+.5f*ct*(.87f*sa-.49f*ca));
        const bool crown=leafTest && !activeMap;
        const float shadeAmount=dense ? std::min(1.f,detailAmount(cam.distance)) :
            adaptive ? smooth((level.blades-.1f)/.9f) : 1.f;
        // Negative spread folds the two sides of a blade onto its centre.
        // Once the tuft has taken over, skip the pair draw entirely.
        const float zoom=std::max(0.f,cam.distance-Tufts::first);
        const float tuftOpacity=dense ? smooth(zoom/(Tufts::full-Tufts::first)) : 0.f;
        const float spread=dense ? lerp(level.rootSpread,-1.f,smooth(zoom/(Tufts::pairsEnd-Tufts::first))) :
                                   level.rootSpread;
        const float viewScale=shrubTest ? std::max(1.f,cam.distance/252.f) : 1.f;
        const float shadowExtent=shrubTest ? std::max(396.f,cam.distance*2.1f) : 396.f;
        float uniforms[36] = {fx*ca,fx*sa,0,float(style), -f*sa*st,f*ca*st,f*ct,0, -sa*ct,ca*ct,-st,activeMap ? 1.f : 0.f,
                              cam.distance,cam.time,1,crown ? grove.crownHeight() : 9.f, active&Sunlight ? .44f : 0.f, active&DenseRoots ? .40f : 0.f,
                              active&Highlights ? .18f : 0.f, 1.f/GrassShade::span,
                              leafMask&Translucency ? .10f+.35f*backlight : 0.f,
                              leafMask&Flutter ? 1.f : 0.f,leafMask&Variation ? 1.f : 0.f,multisampled ? 1.f : 0.f,
                              crown ? -24.f : 0.f,crown ? 5.f : 0.f,shadeAmount,spread,
                              nearDepth,farDepth,fadeBand,1/fadeBand,tuftOpacity,viewScale,shadowExtent,
                              shrubTest ? 1.0003f : 1.001f};
        const Vec right{uniforms[0],uniforms[1],uniforms[2]},up{uniforms[4],uniforms[5],uniforms[6]};
        const Vec forward{uniforms[8],uniforms[9],uniforms[10]};
        auto drawCover=[&](bool shadow) {
            if (oldCover) {
                if (!shadow) groundPieces.draw(dc.Get());
                upright.draw(dc.Get());
                return (upright.count+(shadow ? 0 : groundPieces.count))/3;
            }
            UINT submitted=0;
            // Zoom controls only individual leaf detail. Shadows use the
            // same subset, and the leafy body remains at every distance.
            const float detail=1-smooth((cam.distance-175.f)/330.f);
            for (const auto& tile:cover.tiles) {
                if (!(shadow ? tile.inSun(shadowExtent) : tile.onScreen(right,up,forward,cam.distance))) continue;
                if (!shadow) {
                    groundPieces.draw(dc.Get(),tile.flatCount,tile.flatFirst);
                    submitted+=tile.flatCount;
                }
                const UINT count=tile.count+12*UINT(tile.leaves*detail);
                upright.draw(dc.Get(),count,tile.first);
                submitted+=count;
            }
            return submitted/3;
        };
        ID3D11ShaderResourceView* none=nullptr;
        dc->PSSetShaderResources(1,1,&none);
        dc->OMSetRenderTargets(0,nullptr,sunDepth.Get());
        D3D11_VIEWPORT light={0,0,ShadowSize,ShadowSize,0,1};
        dc->RSSetViewports(1,&light);
        dc->UpdateSubresource(constants.Get(),0,nullptr,uniforms,0,0);
        dc->PSSetShader(sunPS.Get(),nullptr,0);
        if (!reuseShadows) {
            dc->ClearDepthStencilView(sunDepth.Get(),D3D11_CLEAR_DEPTH,1,0);
            dc->PSSetShaderResources(0,1,&trees);
            forest[enhanced].draw(dc.Get());
            dc->PSSetShaderResources(0,1,atlas.GetAddressOf());
            if (foliage) drawCover(true);
            if (units && traffic.ready && clearRoute) {
                dc->PSSetShader(nullptr,nullptr,0);
                actors.draw(dc.Get());
            }
        }
        if (!useBlades && (!reuseShadows || blades)) {
            dc->PSSetShader(sunPS.Get(),nullptr,0);
            dc->PSSetShaderResources(0,1,atlas.GetAddressOf());
            grass[0].draw(dc.Get());
        }

        uniforms[14]=0;
        dc->UpdateSubresource(constants.Get(),0,nullptr,uniforms,0,0);
        dc->OMSetRenderTargets(1,color.GetAddressOf(),depth.Get());
        dc->PSSetShaderResources(1,1,sun.GetAddressOf());
        D3D11_VIEWPORT vp={float(left),Header,float(width),ViewHeight,0,1};
        dc->RSSetViewports(1,&vp);
        dc->VSSetShader(activeMap ? mapVS.Get() : vs.Get(),nullptr,0);
        const bool contacts=(active&Contacts) && shadeAmount>0;
        if (contacts) {
            auto& mask=dense ? denseMasks[style] : adaptive ? fieldMasks[style] : contactMasks[style];
            dc->PSSetShaderResources(4,1,mask.GetAddressOf());
            dc->PSSetShader(activeMap ? shadedMapPS.Get() : shadedGroundPS.Get(),nullptr,0);
        } else dc->PSSetShader(activeMap ? mapPS.Get() : groundPS.Get(),nullptr,0);
        terrain[!activeMap && style==Meadow && useBlades].draw(dc.Get());
        if (contacts) dc->PSSetShaderResources(4,1,&none);
        dc->VSSetShader(vs.Get(),nullptr,0);
        if (units && traffic.ready && clearRoute) {
            dc->PSSetShader(actorPS.Get(),nullptr,0);
            dc->PSSetShaderResources(0,1,unitAtlas.GetAddressOf());
            actors.draw(dc.Get());
        }
        dc->PSSetShaderResources(0,1,&trees);
        const bool smoothLeaves=enhanced && multisampled;
        if (smoothLeaves) dc->OMSetBlendState(coverage.Get(),nullptr,~0u);
        UINT stride=sizeof(LeafData),offset=0;
        if (leafMask) {
            dc->IASetInputLayout(leafLayout.Get());
            dc->IASetVertexBuffers(1,1,leafStream.GetAddressOf(),&stride,&offset);
            dc->VSSetShader(leafVS.Get(),nullptr,0);
        }
        dc->PSSetShader(leafMask ? leafPS.Get() : smoothLeaves ? canopyPS.Get() : grassPS.Get(),nullptr,0);
        forest[enhanced].draw(dc.Get());
        if (leafMask) {
            ID3D11Buffer* empty=nullptr;
            dc->IASetVertexBuffers(1,1,&empty,&stride,&offset);
            dc->IASetInputLayout(layout.Get());
            dc->VSSetShader(vs.Get(),nullptr,0);
        }
        dc->PSSetShaderResources(0,1,atlas.GetAddressOf());
        if (foliage) {
            if (multisampled && !smoothLeaves) dc->OMSetBlendState(coverage.Get(),nullptr,~0u);
            dc->PSSetShader(multisampled ? canopyPS.Get() : grassPS.Get(),nullptr,0);
            coverTriangles[mode]=drawCover(false);
        }
        if (multisampled && (foliage || smoothLeaves)) dc->OMSetBlendState(nullptr,nullptr,~0u);
        if (adaptive) {
            unsigned submitted=0;
            dc->VSSetShader(fieldVS.Get(),nullptr,0);
            dc->PSSetShader(shadedBladePS.Get(),nullptr,0);
            if (!dense || cam.distance<Tufts::pairsEnd) for (const auto& patch:fields[style]) {
                float nearest;
                if (!patch.visible(right,up,forward,cam.distance,nearest)) continue;
                const UINT pairs=6*UINT(patch.baseCount*(level.rounds/fp::GrassDetail::ROUNDS)/6+.5f);
                const UINT extra=dense ? 0 : 12*UINT((patch.field.count-patch.baseCount)*level.blades/12+.5f);
                if (pairs==patch.baseCount) patch.field.draw(dc.Get(),pairs+extra);
                else {
                    patch.field.draw(dc.Get(),pairs);
                    patch.field.draw(dc.Get(),extra,patch.baseCount);
                }
                submitted+=pairs+extra;
            }
            if (dense && cam.distance<farDepth) {
                dc->IASetInputLayout(denseLayout.Get());
                dc->VSSetShader(denseVS.Get(),nullptr,0);
                for (const auto& patch:fields[style]) {
                    float nearest;
                    if (!patch.dense.count || !patch.visible(right,up,forward,cam.distance,nearest)) continue;
                    const int passes=std::min(detailSites,int(ceilf(detailAmount(nearest)*100)));
                    if (!passes) continue;
                    const UINT indices=patch.ends[passes-1];
                    patch.dense.draw(dc.Get(),indices);
                    submitted+=indices;
                }
                dc->IASetInputLayout(layout.Get());
            }
            if (tuftOpacity>0) {
                dc->VSSetShader(tuftVS.Get(),nullptr,0);
                dc->VSSetShaderResources(1,1,sun.GetAddressOf());
                dc->PSSetShader(tuftPS.Get(),nullptr,0);
                if (multisampled) dc->OMSetBlendState(coverage.Get(),nullptr,~0u);
                for (const auto& patch:fields[style]) {
                    float nearest;
                    if (!patch.tufts.count || !patch.visible(right,up,forward,cam.distance,nearest)) continue;
                    if (nearest>cam.distance+290*viewScale) continue;
                    patch.tufts.draw(dc.Get());
                    submitted+=patch.tufts.count;
                }
                if (multisampled) dc->OMSetBlendState(nullptr,nullptr,~0u);
                dc->VSSetShaderResources(1,1,&none);
            }
            grassTriangles[mode]=submitted/3;
            dc->VSSetShader(vs.Get(),nullptr,0);
            return;
        }
        if (lightBlades) dc->VSSetShader(litBladeVS.Get(),nullptr,0);
        dc->PSSetShader(lightBlades ? shadedBladePS.Get() : useBlades ? bladePS.Get() : grassPS.Get(),nullptr,0);
        const auto& batch=grass[useBlades ? style+1 : 0];
        grassTriangles[mode]=batch.count/3;
        batch.draw(dc.Get());
        if (lightBlades) dc->VSSetShader(vs.Get(),nullptr,0);
    }

    void resolve() {
        dc->OMSetRenderTargets(0,nullptr,nullptr);
        if (multisampled) dc->ResolveSubresource(target.Get(),0,multisampled.Get(),0,DXGI_FORMAT_B8G8R8A8_UNORM);
    }

    void clear() {
        const float sky[] = {.74f,.81f,.82f,1};
        dc->ClearRenderTargetView(color.Get(),sky);
        dc->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,1,0);
    }

    // GPU timestamps cover the same full-size view, including ground, shadow and foliage passes.
    // Alternate which side goes first, with identical wind phases, no presentation or overlay.
    void benchmark(Camera cam, bool orbit) {
        constexpr int pairs=120;
        ComPtr<ID3D11Query> frequency;
        std::array<ComPtr<ID3D11Query>,pairs*3> stamps;
        D3D11_QUERY_DESC q={D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        check(device->CreateQuery(&q,&frequency));
        q.Query=D3D11_QUERY_TIMESTAMP;
        for (auto& stamp:stamps) check(device->CreateQuery(&q,&stamp));
        animate(cam.time);
        for (int i=0; i<40; ++i) { clear(); view(i%2,cam,0,Width); resolve(); }
        dc->Begin(frequency.Get());
        for (int i=0; i<pairs; ++i) {
            if (orbit) cam.angle+=.009f;
            animate(cam.time);
            dc->End(stamps[3*i].Get());
            for (int j=0; j<2; ++j) {
                clear();
                view((i+j)%2,cam,0,Width);
                resolve();
                dc->End(stamps[3*i+j+1].Get());
            }
            cam.time+=1.f/30;
        }
        dc->End(frequency.Get());
        dc->Flush();
        auto wait = [&](ID3D11Query* query, auto& result) {
            HRESULT status;
            while ((status=dc->GetData(query,&result,sizeof(result),0))==S_FALSE) Sleep(1);
            check(status);
        };
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq;
        wait(frequency.Get(),freq);
        if (freq.Disjoint || !freq.Frequency) {
            throw std::runtime_error("Unstable GPU clock. Repeat the test.");
        }
        std::array<double,pairs> ms[2];
        UINT64 start, end;
        for (int i=0; i<pairs*2; ++i) {
            if (i%2==0) wait(stamps[3*(i/2)].Get(),start);
            wait(stamps[3*(i/2)+i%2+1].Get(),end);
            ms[(i/2+i%2)%2][i/2]=1000.*(end-start)/freq.Frequency;
            start=end;
        }
        for (auto& samples:ms) std::sort(samples.begin(),samples.end());
        auto median=[](const auto& a) { return .5*(a[pairs/2]+a[pairs/2-1]); };
        const double a=median(ms[0]), b=median(ms[1]);
        char report[160];
        snprintf(report,sizeof(report),"Median GPU   %.3f / %.3f ms   (%+.1f%%)",a,b,(b/a-1)*100.);
        timings=report;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC info = {};
        check(device.As(&dxgi));
        check(dxgi->GetAdapter(&adapter));
        check(adapter->GetDesc(&info));
        printf("%ls   %d x %d   %dx samples   %d pairs   %s   %u tree triangles\n",
               info.Description,Width,ViewHeight,multisampled ? 4 : 1,pairs,
               activeMap ? "Defcon 6" : grove.label().c_str(),forest[0].count/3);
        printf("Grass triangles %u / %u (last pair)\n",grassTriangles[0],grassTriangles[1]);
        if (compareLighting()) printf("Lighting mask %d, %s camera\n",effects,orbit ? "orbiting" : "fixed");
        if (leafTest) printf("Leaf mask %d, %s camera\n",leafEffects,orbit ? "orbiting" : "fixed");
        constexpr size_t p95=(pairs*95+99)/100-1;
        printf("%s / %s   %s   p95 %.3f / %.3f ms\n",
               leafTest ? "Canopy" : compareLighting() ? grassName(false) : pinned<0 ? "Standard" : styles[pinned].name,
               leafTest ? "Leaves" : compareLighting() ? grassName(true) : activeMap ? "Auto" : styles[selected].name,
               report,ms[0][p95],ms[1][p95]);
        if (shrubTest) printf("Submitted cover triangles %u / %u (last pair)\n",
            foliage ? coverTriangles[0] : 0,foliage ? coverTriangles[1] : 0);
        printf("%u ground cover triangles, %u actor triangles\n",foliage ? coverTriangles[1] : 0,
               units && clearRoute ? actors.count/3 : 0);
    }

    // Only rebuild the labels on input. The top and bottom strips sit outside the 3D view.
    std::vector<Pixel> strips;
    void labels(int mode, bool paused) {
        const auto& sites=shrubTest ? shrubSites : grassSites;
        BITMAPINFO info = {};
        auto& h=info.bmiHeader;
        h.biSize=sizeof(h); h.biWidth=Width; h.biHeight=-(overview ? Height : Header+Footer); h.biPlanes=1; h.biBitCount=32;
        HDC canvas=CreateCompatibleDC(nullptr);
        void* bits=nullptr;
        HBITMAP bitmap=CreateDIBSection(canvas,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if (!bitmap) { DeleteDC(canvas); throw std::runtime_error("Could not create preview controls"); }
        auto old=SelectObject(canvas,bitmap);
        auto fill=[&](int x, int y, int w, int height, COLORREF col) {
            RECT r{x,y,x+w,y+height};
            SetDCBrushColor(canvas,col);
            FillRect(canvas,&r,(HBRUSH)GetStockObject(DC_BRUSH));
        };
        auto text=[&](int x, int y, int size, COLORREF col, const char* str, int weight=400) {
            auto font=CreateFontA(-size,0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,"Segoe UI");
            auto previous=SelectObject(canvas,font);
            SetTextColor(canvas,col);
            TextOutA(canvas,x,y,str,int(strlen(str)));
            SelectObject(canvas,previous);
            DeleteObject(font);
        };
        SetBkMode(canvas,TRANSPARENT);
        const auto white=RGB(243,247,243), mint=RGB(166,225,157), grey=RGB(173,188,186);
        const auto gold=RGB(240,199,123);
        fill(0,0,Width,Header+Footer,RGB(19,27,29));
        if (leafTest) {
            const bool result=mode==1;
            fill(20,15,4,24,result ? mint : white);
            text(36,12,22,result ? mint : white,result ? "Leaf effects" : "Tree Canopy Lighting",600);
            const auto name=activeMap ? "Defcon 6    /    "+std::to_string(map.focusX)+", "+std::to_string(map.focusY) :
                                        grove.label();
            text(280,15,18,white,name.c_str());
            text(619,16,16,foliage ? mint : grey,foliage ? "Foliage on" : "Foliage off");
            text(715,16,16,units && traffic.ready && clearRoute ? mint : grey,
                 !traffic.ready ? "No units" : !clearRoute ? "Steep site" : units ? "Units on" : "Units off");
            if (mode==0) text(1056,15,18,grey,"2   Leaf effects           3   Side by side");
            else {
                if (mode==2) {
                    fill(820,15,4,24,mint);
                    text(836,12,22,mint,"Leaf effects",600);
                }
                for (int i=0;i<3;++i) {
                    const int x=leafStart+i*leafWidth;
                    const bool on=leafEffects&(1<<i);
                    fill(x,9,leafWidth-6,36,on ? RGB(46,70,57) : RGB(36,48,50));
                    const char key[]={leafKeys[i],0};
                    text(x+12,16,16,on ? mint : grey,key,600);
                    text(x+39,15,17,on ? white : grey,leafLabels[i],600);
                    if (on) fill(x,43,leafWidth-6,2,mint);
                }
            }
        }
        if (compareLighting()) {
            const bool current=mode!=1;
            fill(20,15,4,24,current ? white : mint);
            text(36,12,22,current ? white : mint,grassName(!current),600);
            if (activeMap) {
                const std::string location="Defcon 6    /    "+std::to_string(map.focusX)+", "+std::to_string(map.focusY);
                text(228,16,17,white,location.c_str());
            } else {
                text(228,5,16,white,styles[selected].name,600);
                text(228,26,15,grey,grove.label().c_str());
            }
            text(555,16,16,foliage ? mint : grey,foliage ? "F  Foliage on" : "F  Foliage off");
            text(682,16,16,units && traffic.ready && clearRoute ? mint : grey,
                 !traffic.ready ? "No units" : !clearRoute ? "Steep site" : units ? "U  Units on" : "U  Units off");
            if (shrubTest) {
                text(820,12,22,mint,mode==2 ? "After" : "Ground foliage",600);
                const char* views[]={"1    Before","2    After","3    Side by side"};
                for (int i=0;i<3;++i) {
                    const int x=shrubViewStart+i*shrubViewWidth;
                    fill(x,9,shrubViewWidth-6,36,mode==i ? RGB(46,70,57) : RGB(36,48,50));
                    if (mode==i) fill(x,43,shrubViewWidth-6,2,mint);
                    text(x+18,15,17,mode==i ? mint : white,views[i],600);
                }
            } else if (fieldTest) {
                if (mode==2) text(820,12,22,mint,grassName(true),600);
                else text(820,15,18,grey,densityTest ? "1   Baseline     2   Dense     3   Compare" :
                          "1   Reference     2   Adaptive     3   Compare",600);
                if (densityTest) text(1220,15,17,grey,reference ? "Tab   Compare with adaptive grass" :
                                      "Tab   Compare with dense reference",600);
            }
            else if (mode==0) text(988,15,18,grey,"2   Grass lighting           3   Side by side");
            else {
                if (mode==2) text(820,12,22,mint,"Lighting",600);
                for (int i=0;i<4;++i) {
                    const int x=lightStart+i*lightWidth;
                    const bool on=effects&(1<<i);
                    fill(x,9,lightWidth-6,36,on ? RGB(46,70,57) : RGB(36,48,50));
                    const char key[]={lightKeys[i],0};
                    text(x+10,16,16,on ? mint : grey,key,600);
                    text(x+34,15,17,on ? white : grey,lightLabels[i],600);
                    if (on) fill(x,43,lightWidth-6,2,mint);
                }
            }
        }
        for (int side=0; !leafTest && !compareLighting() && side<2; ++side) {
            if (mode!=2 && side!=mode) continue;
            const int x=mode==2 ? side*Width/2 : 0;
            const bool fixed=!side && pinned>=0;
            const int style=fixed ? pinned : selected;
            const auto accent=side ? mint : fixed ? gold : white;
            fill(x+22,16,4,23,accent);
            if (!blades && pinned<0) {
                text(x+39,12,22,accent,side ? "Tree Canopy Lighting" : "Standard trees",600);
            } else {
                text(x+39,12,22,accent,side ? "Enhanced" : fixed ? "Pinned" : "Standard",600);
                text(x+162,16,17,grey,(side || fixed) && blades ?
                    (activeMap ? "Auto grass" : styles[style].name) : "Original grass");
            }
            if (activeMap) {
                const auto p=map.sample(5,5);
                const std::string label="Defcon 6    /    "+std::to_string(map.focusX)+", "+std::to_string(map.focusY);
                text(x+309,16,17,white,label.c_str());
                if (mode!=2) {
                    const auto detail="Center tile    "+map.materials[p.material].file+"    /    "+
                        ((p.grass>.025f && p.style>=0) ? styles[p.style].name : "Bare");
                    text(x+589,16,17,grey,detail.c_str());
                }
            } else text(x+309,16,17,white,grove.label().c_str());
            if (!activeMap && mode!=2 && style!=Meadow)
                text(x+615,16,17,grey,tiles.loaded!=GrassTiles::count ? "Fallback terrain" :
                     style==Mixed ? "Five terrain textures" : styles[style].texture);
            const int end=mode==2 ? x+Width/2 : Width;
            text(end-212,16,16,foliage ? mint : grey,foliage ? "F  Foliage on" : "F  Foliage off");
            text(end-94,16,16,units && traffic.ready && clearRoute ? mint : grey,
                 !traffic.ready ? "No units" : !clearRoute ? "Steep site" : units ? "U  Units on" : "U  Units off");
        }
        if (mode==2) fill(Width/2-1,10,2,Header-20,RGB(58,72,72));
        fill(0,Header,Width,Menu,RGB(26,36,38));
        for (int i=0;i<GrassCount;++i) {
            const int x=TabStart+i*TabWidth;
            if (activeMap) {
                const bool jump=i<SiteCount;
                const bool here=jump ? map.focusX==sites[i].x && map.focusY==sites[i].y && !overview : overview;
                fill(x,Header+7,TabWidth-6,Menu-14,here ? RGB(46,70,57) : RGB(36,48,50));
                if (here) fill(x,Header+Menu-9,TabWidth-6,2,mint);
                const char digit[]={jump ? GrassKeys[i] : 'O',0};
                text(x+14,Header+16,16,here ? mint : grey,digit,600);
                text(x+42,Header+14,18,here ? mint : white,
                    jump ? sites[i].label : overview ? "Back to view" : "Map overview",600);
                continue;
            }
            if (leafTest) {
                const auto available=std::find_if(grove.groups.begin(),grove.groups.end(),
                    [i](const auto& group){return group.name==leafFamilies[i];});
                const bool here=grove.groups[grove.group].name==leafFamilies[i];
                const auto ink=here ? mint : available==grove.groups.end() ? RGB(101,116,115) : white;
                fill(x,Header+7,TabWidth-6,Menu-14,here ? RGB(46,70,57) : RGB(36,48,50));
                if (here) fill(x,Header+Menu-9,TabWidth-6,2,mint);
                const char key[]={GrassKeys[i],0};
                text(x+14,Header+16,16,here ? mint : grey,key,600);
                text(x+36,Header+15,17,ink,leafFamilies[i],600);
                continue;
            }
            const auto& style=styles[i];
            const bool active=selected==i;
            const auto ink=active ? mint : pinned==i ? gold : white;
            fill(x,Header+7,TabWidth-6,Menu-14,active ? RGB(46,70,57) : RGB(36,48,50));
            if (active || pinned==i) fill(x,Header+Menu-9,TabWidth-6,2,ink);
            // Miniature silhouettes keep the selector readable without abbreviating the names.
            for (int j=-3;j<=3;++j) {
                const auto& leaf=i==Mixed ? styles[Woodland+(j+3)*GrassTiles::count/7] : style;
                const int h=int(10+leaf.height*7-abs(j)*2)+(j&1)*3;
                const int end=x+23+4*j, y=Header+38-h;
                Vec c=leaf.tip*(j&1 ? .81f : 1.f);
                auto pen=CreatePen(PS_SOLID,2,RGB(int(c.x*255),int(c.y*255),int(c.z*255)));
                auto prev=SelectObject(canvas,pen);
                MoveToEx(canvas,x+23+j,Header+38,nullptr);
                LineTo(canvas,end,y);
                SelectObject(canvas,prev);
                DeleteObject(pen);
                if (i==Flowers && (j&1)) fill(end-2,y-2,4,4,j<0 ? white : gold);
            }
            text(x+46,Header+14,18,ink,style.name,600);
            const char digit[]={GrassKeys[i],0};
            text(x+TabWidth-30,Header+17,15,grey,digit);
        }
        fill(PinStart,Header+7,Width-PinStart-16,Menu-14,RGB(43,52,52));
        text(PinStart+16,Header+14,18,pinned<0 ? white : gold,leafTest || shrubTest ?
            (activeMap ? (shrubTest ? "M   Woodland trail" : "M   Tree gallery") : map.available ? "M   Defcon 6" : "Gallery only") :
            activeMap ? "M   Grass gallery" : pinned<0 ? "P   Pin grass on left" : "P   Restore standard",600);
        constexpr int y=Header+Menu+12;
        text(22,y,17,white,shrubTest ? (activeMap ?
            "Arrows  Move       C  Close       W  Wide       X  Tactical       R  Reset       F  Foliage       U  Units" :
            "C  Close      W  Wide      V  Meadow      R  Reset      F  Foliage      U  Units      Arrows  Trees") : leafTest ? (activeMap ?
            "1 / 2 / 3  View     Arrows  Move     Shift+F  Foliage     U  Units     G  Grass     C / W  Near / Wide" :
            "1 / 2 / 3  View     Left / Right  Family     Up / Down  Model     Shift+F  Foliage     U  Units     G  Grass") : activeMap ?
            "1 / 2 / 3  View      Arrows  Move 5 cells      G  Grass      C / W  Near / Wide      R  Reset camera" :
            "1 / 2 / 3  View    Left / Right  Family    Up / Down  Model    G  Grass    C / W  Near / Wide    R  Reset");
        text(819,y,17,mint,paused ? "Space  Resume" : "Space  Pause");
        text(961,y,17,white,"B  GPU test");
        text(1086,y,17,grey,timings.empty() ? (shrubTest ?
            "Drag to orbit      Scroll to zoom      3D grass on both sides" : leafTest ?
            "Drag to orbit     Scroll to zoom     R  Reset     E  Exit leaf test" : densityTest && compareLighting() ?
            "X  Max zoom    V  Meadow    M  Map / Gallery    Scroll to zoom" : lightingTest ?
            "Drag to orbit    Scroll to zoom    E  Leaves    L  Vegetation" :
            "Drag to orbit    Scroll to zoom    E  Leaves    L  Lighting") : timings.c_str());
        GdiFlush();
        if (overview) {
            constexpr int top=Header+Footer;
            const int ox=MapLeft,oy=top+MapTop,w=map.nx*MapScale,hh=map.ny*MapScale;
            if (ox+w>Width || oy+hh>Height) throw std::runtime_error("Unexpected overview dimensions");
            fill(0,0,Width,Header,RGB(19,27,29));
            fill(0,top,Width,ViewHeight,RGB(24,35,37));
            text(28,12,22,mint,"Defcon 6",600);
            text(164,16,17,white,"Terrain overview",600);
            text(817,16,17,grey,"Select a location on the map or use the numbered views below.");
            fill(ox-2,oy-2,w+4,hh+4,RGB(104,129,116));
            GdiFlush();
            auto* dest=static_cast<Pixel*>(bits);
            for (int row=0;row<hh;++row) for (int col=0;col<w;++col) {
                const float x=(col+.5f)/MapScale, y=map.ny-(row+.5f)/MapScale;
                const auto p=map.sample(10*(x-map.focusX),10*(y-map.focusY));
                const auto& c=map.cell(int(x),int(y));
                const float relief=std::clamp((c.elevation-map.cell(int(x)-1,int(y)+1).elevation)*.032f,-.41f,.41f);
                const Vec tone=p.color*.38f+map.materials[p.material].mean*.62f;
                const auto shade=tone*(.75f+.0025f*c.elevation+relief);
                auto channel=[](float a) { return unsigned(std::clamp(255*a,0.f,255.f)); };
                dest[(oy+row)*Width+ox+col]=(channel(shade.x)<<16)|(channel(shade.y)<<8)|channel(shade.z);
            }
            for (const auto& p:map.plants)
                fill(ox+int(p.x*MapScale/10)-1,oy+hh-int(p.y*MapScale/10)-1,3,3,RGB(27,56,33));
            for (int i=0;i<SiteCount;++i) {
                const int px=ox+sites[i].x*MapScale,py=oy+hh-sites[i].y*MapScale;
                fill(px-10,py-11,21,22,RGB(19,27,29));
                const char digit[]={GrassKeys[i],0};
                text(px-4,py-10,16,white,digit,600);
            }
            const int mx=ox+map.focusX*MapScale,my=oy+hh-map.focusY*MapScale;
            fill(mx-17,my-16,34,3,gold); fill(mx-17,my+13,34,3,gold);
            fill(mx-17,my-16,3,32,gold); fill(mx+14,my-16,3,32,gold);
            const int rx=865;
            text(rx,oy+4,29,white,shrubTest ? "Ground foliage" : "Grass by terrain texture",600);
            text(rx,oy+59,18,grey,"The map supplies the paint, elevation and tree positions.");
            text(rx,oy+87,18,grey,shrubTest ? "Both views use the same 3D grass. Press 9 to check the old cutoff." :
                 "Grass follows the blend between neighboring tiles.");
            text(rx,oy+155,15,grey,"INSTALLED TEXTURE",600);
            text(rx+375,oy+155,15,grey,"PREVIEW GRASS",600);
            int line=oy+190;
            for (const auto& m:map.materials) if (m.style>=0) {
                fill(rx,line+2,41,35,RGB(int(m.mean.x*255),int(m.mean.y*255),int(m.mean.z*255)));
                text(rx+60,line+6,19,white,m.file.c_str());
                text(rx+375,line+6,19,mint,styles[m.style].name,600);
                line+=61;
            }
            fill(rx,line+10,620,1,RGB(66,84,84));
            text(rx,line+37,18,white,"Dirt, concrete and cliffs stay clear of grass.");
            text(rx,line+83,17,gold,"The gold frame marks your current location.",600);
            text(rx,line+131,17,grey,"This terrain study omits buildings and gameplay.");
            text(rx,line+161,17,grey,"Moving units are included for scale on gentle ground.");
            GdiFlush();
        }
        const auto* pixels=static_cast<Pixel*>(bits);
        strips.assign(pixels,pixels+Width*(-h.biHeight));
        for (auto& px:strips) px|=0xff000000u;
        SelectObject(canvas,old);
        DeleteObject(bitmap);
        DeleteDC(canvas);
    }

    void render(int mode, const Camera& cam) {
        if (overview) {
            D3D11_BOX center={0,Header,0,Width,Height-Footer,1};
            dc->UpdateSubresource(target.Get(),0,&center,strips.data()+Width*(Header+Footer),Width*4,0);
        } else {
            animate(cam.time);
            clear();
            if (mode==2) {
                // The grass and tree tests can share shadows across the split.
                // Different shrub silhouettes require separate shadow maps.
                view(1,cam,Width/2+1,Width/2-1);
                view(0,cam,0,Width/2-1,!shrubTest);
            } else view(mode,cam,0,Width);
            resolve();
        }
        D3D11_BOX top={0,0,0,Width,Header,1}, bottom={0,Height-Footer,0,Width,Height,1};
        dc->UpdateSubresource(target.Get(),0,&top,strips.data(),Width*4,0);
        dc->UpdateSubresource(target.Get(),0,&bottom,strips.data()+Width*Header,Width*4,0);
        if (swap) check(swap->Present(1,0));
    }

    void save(const char* path) {
        D3D11_TEXTURE2D_DESC d;
        target->GetDesc(&d);
        d.BindFlags=0; d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        check(device->CreateTexture2D(&d,nullptr,&staging));
        dc->CopyResource(staging.Get(),target.Get());
        D3D11_MAPPED_SUBRESOURCE image;
        check(dc->Map(staging.Get(),0,D3D11_MAP_READ,0,&image));
        BITMAPINFOHEADER h = {};
        h.biSize=sizeof(h); h.biWidth=Width; h.biHeight=-Height; h.biPlanes=1; h.biBitCount=32;
        BITMAPFILEHEADER file = {};
        file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(h); file.bfSize=file.bfOffBits+Width*Height*4;
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<char*>(&file),sizeof(file));
        out.write(reinterpret_cast<char*>(&h),sizeof(h));
        for (int y=0; y<Height; ++y)
            out.write(static_cast<const char*>(image.pData)+y*image.RowPitch,Width*4);
        dc->Unmap(staging.Get(),0);
        if (!out) throw std::runtime_error("Could not save the requested BMP");
    }
};

struct Controls {
    Camera camera, mapCamera;
    bool inspect=true,hasMap=false,overview=false,relocate=false;
    int cellX=grassSites[1].x,cellY=grassSites[1].y;
    void jump(int x,int y) {
        cellX=x; cellY=y;
        overview=false;
        relocate=changed=moved=true;
    }
    void preset(int index) {
        const Site site=shrubTest ? shrubSites[index] : grassSites[index];
        if (shrubTest) {
            resetCamera();
            if (index==2) camera.close();
            if (index==3) camera.distance=91;
            if (index==5) camera.tactical();
        }
        jump(site.x,site.y);
    }
    void mapToggle() {
        if (!hasMap) return;
        inspect=!inspect;
        if (leafTest) resetCamera();
        if (shrubTest) {
            const float time=camera.time;
            if (inspect) camera=mapCamera;
            else { mapCamera=camera; camera.meadow(); }
            camera.time=time;
        }
        jump(cellX,cellY);
    }
    int mode=2, x=0, y=0, family=0, model=0;
    int selected=Mixed, pinned=-1;
    bool mixed=false, blades=true, foliage=true, units=true;
    bool paused=false, benchmark=false, changed=true, moved=false;
    bool lightingTest=true,orbit=false,leafTest=false,fieldTest=false,densityTest=false,reference=false;
#ifdef GROUND_FOLIAGE_PREVIEW
    bool shrubTest=true;
#else
    bool shrubTest=false;
#endif
    float zoomLimit() const { return shrubTest && inspect ? Shrubs::tacticalDistance : 285.f; }
    int effects=AllLighting,leafEffects=AllLeaves,leafFamily=-1;
    void resetCamera() {
        camera={0,.66f,148,camera.time};
        if (leafTest && !inspect) camera.crown();
        moved=changed=true;
    }
    void toggleLeaf(int i) {
        leafEffects^=1<<i;
        changed=moved=true;
        if (mode==0) mode=2;
    }
    void familyTab(int i) {
        leafFamily=i;
        changed=moved=true;
    }
    void toggleEffect(int i) {
        effects^=1<<i;
        lightingTest=blades=changed=moved=true;
        if (!inspect) pinned=-1;
        if (mode==0) mode=2;
    }
    void choose(int style) {
        if (style==GrassCount) {
            pinned=pinned<0 ? selected : -1;
            mode=2;
        } else {
            selected=style;
            if (mode==0) mode=2;
        }
        blades=changed=moved=true;
    }
} controls;

LRESULT CALLBACK events(HWND window, UINT event, WPARAM key, LPARAM pos) {
    auto& c=controls;
    switch (event) {
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_KEYDOWN:
        if (pos & (1L<<30)) return 0;
        if (key==VK_ESCAPE) DestroyWindow(window);
        if (key=='M') { c.mapToggle(); return 0; }
        if (c.inspect) {
            if (key=='O') { c.overview=!c.overview; c.changed=true; return 0; }
            if (key>='4' && key<'4'+SiteCount) {
                c.preset(int(key-'4'));
                return 0;
            }
            if (key==VK_HOME) { c.preset(0); return 0; }
            if (key==VK_LEFT || key==VK_RIGHT || key==VK_UP || key==VK_DOWN) {
                const int step=5;
                c.jump(c.cellX+step*((key==VK_RIGHT)-(key==VK_LEFT)),c.cellY+step*((key==VK_UP)-(key==VK_DOWN)));
                return 0;
            }
            if (c.overview) return 0;
        }
        if (key>='1' && key<='3') c.mode=int(key-'1');
        if (c.shrubTest && (key==VK_TAB || key=='E' || key=='L' || key=='G' || key=='P')) return 0;
        if (key==VK_TAB && c.densityTest && !c.leafTest) {
            c.reference=!c.reference;
            c.pinned=-1;
            c.lightingTest=c.blades=c.changed=c.moved=true;
            c.mode=2;
            return 0;
        }
        if (key=='E') {
            c.leafTest=!c.leafTest;
            if (c.leafTest) c.pinned=-1;
            c.resetCamera();
            return 0;
        }
        if (c.leafTest) {
            if (key=='F' && (GetKeyState(VK_SHIFT)&0x8000)) {
                c.foliage=!c.foliage;
                c.changed=c.moved=true;
                return 0;
            }
            for (int i=0;i<3;++i) if (key==WPARAM(leafKeys[i])) {
                c.toggleLeaf(i);
                return 0;
            }
        }
        if (key=='L') {
            c.leafTest=false;
            c.lightingTest=!c.lightingTest;
            if (c.lightingTest) { c.blades=true; c.pinned=-1; }
            c.moved=true;
        }
        if (!c.leafTest && !c.fieldTest) for (int i=0;i<4;++i) if (key==WPARAM(lightKeys[i])) c.toggleEffect(i);
        if (!c.inspect) {
            for (int i=0;i<GrassCount;++i) if (key==WPARAM(GrassKeys[i])) {
                if (c.leafTest) c.familyTab(i);
                else c.choose(i);
            }
            if (!c.leafTest && key=='P') c.choose(GrassCount);
        }
        if (key=='B') { c.benchmark=true; c.orbit=(GetKeyState(VK_SHIFT)&0x8000)!=0; }
        if (key==VK_LEFT || key==VK_RIGHT) c.family=key==VK_LEFT ? -1 : 1;
        if (key==VK_DOWN || key==VK_UP) c.model=key==VK_DOWN ? -1 : 1;
        if (key==VK_HOME) c.mixed=true;
        if (key=='G') { c.blades=!c.blades; c.moved=true; }
        if (key=='F') { c.foliage=!c.foliage; c.moved=true; }
        if (key=='U') { c.units=!c.units; c.moved=true; }
        if (key=='R') c.resetCamera();
        if (key=='C') c.camera.close();
        if (key=='W') c.camera.wide();
        if (key=='X' && c.shrubTest && c.inspect) { c.camera.tactical(); c.moved=true; }
        else if (key=='X' && c.densityTest && !c.leafTest) { c.camera.distance=285; c.moved=true; }
        if (key=='V' && c.densityTest && !c.leafTest) { c.camera.meadow(); c.moved=true; }
        if (key=='C' || key=='W' || key=='R') c.moved=true;
        if (key==VK_SPACE) c.paused=!c.paused;
        c.changed=true;
        return 0;
    case WM_MOUSEWHEEL:
        c.camera.distance=std::clamp(c.camera.distance*powf(.91f,GET_WHEEL_DELTA_WPARAM(key)/120.f),48.f,c.zoomLimit());
        c.moved=true;
        return 0;
    case WM_LBUTTONDOWN: {
        RECT rect{};
        if (GetClientRect(window,&rect) && rect.right && rect.bottom) {
            const int px=GET_X_LPARAM(pos)*Width/rect.right,py=GET_Y_LPARAM(pos)*Height/rect.bottom;
            if (!c.overview && c.shrubTest && py>=9 && py<45) {
                if (px>=shrubViewStart && px<shrubViewStart+3*shrubViewWidth)
                    c.mode=(px-shrubViewStart)/shrubViewWidth;
                else if (px>=550 && px<670) c.foliage=!c.foliage;
                else if (px>=675 && px<795) c.units=!c.units;
                else return 0;
                c.changed=c.moved=true;
                return 0;
            }
            if (!c.overview && c.leafTest && c.mode!=0 && py>=9 && py<45 &&
                px>=leafStart && px<leafStart+3*leafWidth) {
                c.toggleLeaf((px-leafStart)/leafWidth);
                return 0;
            }
            if (!c.overview && !c.leafTest && !c.fieldTest && c.lightingTest && c.blades && (c.inspect || c.pinned<0) && c.mode!=0 &&
                py>=9 && py<45 && px>=lightStart && px<lightStart+4*lightWidth) {
                c.toggleEffect((px-lightStart)/lightWidth);
                return 0;
            }
            if (py>=Height-Footer && py<Height-Footer+Menu) {
                if (c.inspect) {
                    const int item=(px-TabStart)/TabWidth;
                    if (px>=PinStart) c.mapToggle();
                    else if (item>=SiteCount) { c.overview=!c.overview; c.changed=true; }
                    else if (px>=TabStart) c.preset(item);
                    return 0;
                }
                if (px>=TabStart && px<Width-16) {
                    const int item=px>=PinStart ? GrassCount : (px-TabStart)/TabWidth;
                    if (c.shrubTest && item==GrassCount) c.mapToggle();
                    else if (!c.leafTest) c.choose(item);
                    else if (item==GrassCount) c.mapToggle();
                    else c.familyTab(item);
                }
                return 0;
            }
            if (c.overview && activeMap) {
                const int u=px-MapLeft,v=py-Header-MapTop;
                for (int i=0;i<SiteCount;++i) {
                    const Site site=c.shrubTest ? shrubSites[i] : grassSites[i];
                    if (abs(u-site.x*MapScale)<=11 && abs(v-(activeMap->ny-site.y)*MapScale)<=11) {
                        c.preset(i);
                        return 0;
                    }
                }
                if (u>=0 && v>=0 && u<MapScale*activeMap->nx && v<MapScale*activeMap->ny)
                    c.jump(u/MapScale,activeMap->ny-1-v/MapScale);
                return 0;
            }
        }
        SetCapture(window);
        c.x=GET_X_LPARAM(pos); c.y=GET_Y_LPARAM(pos);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (GetCapture()==window) {
            const int x=GET_X_LPARAM(pos), y=GET_Y_LPARAM(pos);
            c.camera.angle-=(x-c.x)*.006f;
            c.camera.tilt=std::clamp(c.camera.tilt+(y-c.y)*.004f,.46f,1.35f);
            c.moved=true;
            c.x=x; c.y=y;
        }
        return 0;
    case WM_LBUTTONUP: ReleaseCapture(); return 0;
    }
    return DefWindowProcA(window,event,key,pos);
}

HWND openWindow() {
    SetProcessDPIAware();
    WNDCLASSA wc = {};
    wc.hInstance=GetModuleHandleA(nullptr);
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    wc.lpfnWndProc=events;
    wc.lpszClassName="VegetationPreview";
    if (!RegisterClassA(&wc)) throw std::runtime_error("Could not register preview window");
    int width=std::min(Width,GetSystemMetrics(SM_CXSCREEN)-80);
    width=std::min(width,(GetSystemMetrics(SM_CYSCREEN)-120)*Width/Height);
    RECT r={0,0,width,width*Height/Width};
    const DWORD style=WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r,style,FALSE);
    auto w=CreateWindowA(wc.lpszClassName,"Generals Modernized - Vegetation preview",style,
        CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,wc.hInstance,nullptr);
    if (!w) throw std::runtime_error("Could not open preview window");
    return w;
}
} // namespace

int main(int argc, char** argv) {
    const char* capture=nullptr;
    int adapterIndex=-1;
    fs::path data;
    std::string preset;
    bool requireMap=false,customZoom=false,customSite=false,standard=false,customUnits=false;
    try {
        for (int i=1; i<argc; ++i) {
            const std::string arg=argv[i];
            if (arg=="--capture" && i+1<argc) capture=argv[++i];
            else if (arg=="--adapter" && i+1<argc) {
                adapterIndex=std::stoi(argv[++i]);
                if (adapterIndex<0) throw std::runtime_error("Adapter index must be non-negative");
            }
            else if (arg=="--data" && i+1<argc) data=argv[++i];
            else if (arg=="--trees" && i+1<argc) { preset=argv[++i]; controls.inspect=false; }
            else if (arg=="--grass" && i+1<argc) { controls.selected=findGrass(lower(argv[++i])); controls.inspect=false; }
            else if (arg=="--pin" && i+1<argc) { controls.pinned=findGrass(lower(argv[++i])); controls.inspect=false; }
            else if (arg=="--gallery") controls.inspect=false;
            else if (arg=="--overview") { controls.overview=true; requireMap=true; }
            else if (arg=="--map" && i+1<argc) {
                if (lower(argv[++i])!="defcon6") throw std::runtime_error("The test map is defcon6");
                requireMap=true;
            }
            else if (arg=="--at" && i+2<argc) {
                requireMap=customSite=true;
                controls.cellX=std::stoi(argv[++i]); controls.cellY=std::stoi(argv[++i]);
            }
            else if (arg=="--original-grass") controls.blades=false;
            else if (arg=="--shrubs") controls.shrubTest=true;
            else if (arg=="--tactical") {
                controls.shrubTest=requireMap=customZoom=true;
                controls.camera.tactical();
            }
            else if (arg=="--coverage") controls.fieldTest=true;
            else if (arg=="--density" || arg=="--reference") {
                controls.fieldTest=controls.densityTest=true;
                if (arg=="--reference") controls.reference=true;
            }
            else if (arg=="--vegetation") controls.lightingTest=false;
            else if (arg=="--leaves") controls.leafTest=true;
            else if (arg=="--leaf-effects" && i+1<argc) {
                controls.leafTest=true;
                const auto names=lower(argv[++i]);
                controls.leafEffects=0;
                if (names!="none") for (unsigned char c:names) {
                    auto key=std::strchr(leafKeys,std::toupper(c));
                    if (!key) throw std::runtime_error("Leaf effects must be a subset of T, F, V or none");
                    controls.leafEffects|=1<<(key-leafKeys);
                }
            }
            else if (arg=="--effects" && i+1<argc) {
                const auto names=lower(argv[++i]);
                controls.effects=0;
                if (names!="none") for (unsigned char c:names) {
                    auto key=std::strchr(lightKeys,std::toupper(c));
                    if (!key) throw std::runtime_error("Effects must be a subset of D, A, S, H or none");
                    controls.effects|=1<<(key-lightKeys);
                }
            }
            else if (arg=="--no-foliage") controls.foliage=false;
            else if (arg=="--no-units" || arg=="--units") {
                controls.units=arg=="--units";
                customUnits=true;
            }
            else if (arg=="--time" && i+1<argc) {
                controls.camera.time=std::stof(argv[++i]);
                if (!(controls.camera.time>=0 && controls.camera.time<=86400))
                    throw std::runtime_error("Time must be between 0 and 86400 seconds");
            }
            else if (arg=="--bench") controls.benchmark=true;
            else if (arg=="--bench-orbit") controls.benchmark=controls.orbit=true;
            else if (arg=="--wide") { controls.camera.wide(); customZoom=true; }
            else if (arg=="--close") { controls.camera.close(); customZoom=true; }
            else if (arg=="--meadow-view") { controls.camera.meadow(); customZoom=true; }
            else if (arg=="--distance" && i+1<argc) {
                const float d=std::stof(argv[++i]);
                if (!(d>=48 && d<=Shrubs::tacticalDistance)) throw std::runtime_error("Distance outside preview range");
                controls.camera.distance=d;
                customZoom=true;
            }
            else if (arg=="--standard") { controls.mode=0; standard=true; }
            else if (arg=="--baseline") controls.mode=0;
            else if (arg=="--enhanced") controls.mode=1;
            else throw std::runtime_error("Use [--map defcon6 --at x y --overview | --gallery --grass style --pin style] [--capture view.bmp] [--bench|--bench-orbit] [--adapter N] [--wide|--close|--meadow-view|--distance N|--tactical] [--shrubs|--coverage|--density|--reference] [--standard|--baseline|--enhanced] [--vegetation] [--effects dash|none] [--leaves] [--leaf-effects tfv|none] [--original-grass] [--no-foliage] [--units|--no-units] [--time seconds] [--data folder] [--trees family-or-model]");
        }
        if (controls.shrubTest) {
            if (controls.leafTest || !controls.blades || !controls.lightingTest || controls.pinned>=0 || controls.reference)
                throw std::runtime_error("Use --shrubs with the same 3D grass and trees on both sides");
            controls.fieldTest=controls.densityTest=true;
            if (!customUnits) controls.units=false;
            if (!customSite && !customZoom && controls.inspect) {
                controls.cellX=shrubSites[2].x;
                controls.cellY=shrubSites[2].y;
                controls.camera.close();
            }
            if (!customZoom && !controls.inspect) controls.camera.meadow();
        }
        if (controls.camera.distance>controls.zoomLimit())
            throw std::runtime_error("Distances above 285 require --shrubs on Defcon 6");
        if (controls.camera.distance>285) requireMap=true;
        if (controls.leafTest) {
            if (!requireMap) controls.inspect=false;
            if (!customSite) { controls.cellX=grassSites[2].x; controls.cellY=grassSites[2].y; }
            if (!customZoom && !controls.inspect) controls.camera.crown();
            controls.pinned=-1;
        } else if (standard && !controls.shrubTest) controls.lightingTest=false;
        HWND w=(capture || controls.benchmark) ? nullptr : openWindow();
        if (requireMap && !controls.inspect) throw std::runtime_error("Choose map mode or the manual grass gallery");
        Preview preview(w,data,preset,controls.selected,controls.pinned,controls.inspect,controls.cellX,controls.cellY,
                        controls.fieldTest,controls.densityTest,adapterIndex,controls.shrubTest);
        controls.hasMap=preview.map.available;
        if (requireMap && !controls.hasMap) throw std::runtime_error("Defcon 6 needs the installed map, INI and terrain archives");
        controls.inspect=activeMap!=nullptr;
        if (w) ShowWindow(w,SW_SHOW);
        ULONGLONG last=GetTickCount64();
        for (;;) {
            MSG msg;
            while (PeekMessage(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message==WM_QUIT) return 0;
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
            preview.blades=controls.blades;
            preview.reference=controls.reference;
            preview.lightingTest=controls.lightingTest;
            preview.effects=controls.effects;
            preview.leafTest=controls.leafTest;
            preview.leafEffects=controls.leafEffects;
            preview.foliage=controls.foliage;
            preview.units=controls.units;
            if (controls.relocate) {
                preview.setScene(controls.inspect,controls.cellX,controls.cellY,controls.selected,controls.pinned);
                controls.relocate=false;
            }
            if (controls.inspect) { controls.cellX=preview.map.focusX; controls.cellY=preview.map.focusY; }
            preview.overview=controls.overview;
            if (!controls.inspect && (controls.selected!=preview.selected || controls.pinned!=preview.pinned))
                preview.selectGrass(controls.selected,controls.pinned);
            if (controls.family || controls.model || controls.mixed || controls.leafFamily>=0) {
                if (controls.leafFamily>=0) {
                    auto& grove=preview.grove;
                    for (size_t i=0;i<grove.groups.size();++i) {
                        if (grove.groups[i].name==leafFamilies[controls.leafFamily]) {
                            grove.group=int(i); grove.variant=-1;
                        }
                    }
                    controls.leafFamily=-1;
                }
                else if (controls.mixed) { preview.grove.group=0; preview.grove.variant=-1; }
                else preview.grove.step(controls.family,controls.model);
                controls.family=controls.model=0;
                controls.mixed=false;
                preview.plantTrees();
            }
            if (controls.moved) {
                controls.moved=false;
                if (!preview.timings.empty()) { preview.timings.clear(); controls.changed=true; }
            }
            if (controls.benchmark) {
                if (w) {
                    preview.timings="Comparing 120 pairs of frames...";
                    preview.labels(controls.mode,controls.paused);
                    preview.render(controls.mode,controls.camera);
                }
                try { preview.benchmark(controls.camera,controls.orbit); }
                catch (const std::runtime_error& e) {
                    if (!w) throw;
                    preview.timings=e.what();
                }
                controls.benchmark=false;
            }
            if (!w && !capture) return 0;
            if (controls.changed) {
                if (w) SetWindowTextA(w,controls.shrubTest ? "Generals Modernized - Ground Foliage comparison" :
                    controls.leafTest ? "Generals Modernized - Leaf comparison" :
                    !controls.blades ? "Generals Modernized - Tree canopy comparison" :
                    controls.densityTest ? "Generals Modernized - Grass density preview" :
                    controls.fieldTest ? "Generals Modernized - Grass coverage preview" :
                    controls.lightingTest ? "Generals Modernized - Grass lighting preview" :
                        "Generals Modernized - Grass and trees preview");
                preview.labels(controls.mode,controls.paused);
                controls.changed=false;
            }
            const auto now=GetTickCount64();
            if (w && !controls.paused && !controls.overview) controls.camera.time+=std::min(.05f,(now-last)*.001f);
            last=now;
            preview.render(controls.mode,controls.camera);
            if (capture) { preview.save(capture); return 0; }
            if (IsIconic(w) || controls.paused || controls.overview) WaitMessage();
        }
    } catch (const std::exception& e) {
        fprintf(stderr,"%s\n",e.what());
        if (argc==1) MessageBoxA(nullptr,e.what(),"Vegetation preview",MB_ICONERROR);
        return 1;
    }
}
