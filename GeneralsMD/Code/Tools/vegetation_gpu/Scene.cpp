#include "Scene.h"
#include <fstream>
#include <stdexcept>

namespace veg {
float noise(float x,float y,int salt) {
    const int i=int(floorf(x)),j=int(floorf(y));
    float u=art::smooth(x-i),v=art::smooth(y-j);
    auto row=[&](int k){return art::randomAt(i,k,salt)*(1-u)+art::randomAt(i+1,k,salt)*u;};
    return row(j)*(1-v)+row(j+1)*v;
}

// Match ViewHorizontalFovForScreen. Wider monitors see more terrain horizontally.
View::View(Camera camera,float ground,float aspect) {
    const float c=cosf(camera.yaw*Degrees),s=sinf(camera.yaw*Degrees);
    const float down=sinf(camera.pitch*Degrees),flat=cosf(camera.pitch*Degrees);
    right={c,s,0};
    up={-s*down,c*down,flat};
    forward={-s*flat,c*flat,-down};
    tanY=tanf(25*Degrees)/std::min(16.f/9.f,aspect);
    tanX=tanY*aspect;
    span=camera.span;
    focus={camera.x,camera.y,ground};
    eye=focus-forward*(span/(2*tanY));
}

bool View::sees(const Patch& patch) const {
    const Vec d=patch.center-eye,e=patch.extent;
    auto inside=[&](Vec n) {
        return dot(d,n)+fabsf(n.x)*e.x+fabsf(n.y)*e.y+fabsf(n.z)*e.z>=0;
    };
    return inside(forward*tanX+right) && inside(forward*tanX-right)
        && inside(forward*tanY+up) && inside(forward*tanY-up);
}

void Tile::filter() {
    mip.fill({});
    for (int i=0;i<Side*Side;++i) {
        auto& c=mip[(i/Side/4)*8+(i%Side)/4];
        c=c+rgb(pixels[i])*(1.f/16.f);
    }
}

void Scene::load(const std::string& path) {
    std::ifstream file(path,std::ios::binary);
    auto read=[&](void* dst,size_t n){
        if (!file.read(static_cast<char*>(dst),n)) throw std::runtime_error("Cannot read preview terrain "+path);
    };
    auto number=[&](){uint32_t value; read(&value,4);return value;};
    auto label=[&](){char buf[49]={};read(buf,48);return std::string(buf);};
    if (number()!=0x31504756u) throw std::runtime_error("Use prepare_map.py to create a VGP1 terrain file");
    width=int(number()); height=int(number()); border=int(number());
    const auto count=number();
    read(&start.x,4);read(&start.y,4);name=label();
    if (width<4 || height<4 || width>1024 || height>1024 || border<0 ||
        border>=std::min(width,height)/2 || count==0 || count>4096 ||
        !std::isfinite(start.x) || !std::isfinite(start.y))
        throw std::runtime_error("Invalid preview terrain header");
    tiles.resize(count);
    std::string previous;
    Vec sum{};
    size_t first=0;
    // Compute a single grass classification for each painted material.
    for (size_t t=0;t<=tiles.size();++t) {
        std::string material=t<tiles.size()?label():std::string();
        if (t && (material!=previous || t==tiles.size())) {
            Vec mean=sum*(1.f/float((t-first)*64));
            auto style=fp::bladeStyle(previous.c_str(),mean.x,mean.y,mean.z);
            auto bare=fp::bareByName(previous.c_str(),fp::BARE_NONE);
            if(fp::nameHas(previous.c_str(),"wet") || fp::nameHas(previous.c_str(),"path") ||
               fp::nameHas(previous.c_str(),"road")) bare=fp::BARE_NONE;
            const bool steppe=steppePaint(previous.c_str());
            const int side=int(sqrtf(float(t-first)));
            const bool square=side%2==0 && size_t(side*side)==t-first;
            for (size_t k=first;k<t;++k) {
                tiles[k].first=uint16_t(first);
                tiles[k].across=square?uint16_t(side):0;
                tiles[k].kind=style;tiles[k].bare=bare;tiles[k].steppe=steppe;
            }
            sum={};first=t;
        }
        if (t==tiles.size()) break;
        previous=material;
        uint8_t pixels[32*32*3];
        read(pixels,sizeof(pixels));
        for (int n=0;n<32*32;++n)
            tiles[t].pixels[n]=colour(Vec{float(pixels[3*n]),float(pixels[3*n+1]),float(pixels[3*n+2])}*(1.f/255));
        tiles[t].filter();
        for (const Vec c:tiles[t].mip) sum=sum+c;
    }
    cells.resize(size_t(width)*height);
    for (auto& c:cells) {
        read(c.tiles,sizeof(c.tiles));
        for (unsigned id:c.tiles) if(id>=count) throw std::runtime_error("Unknown terrain tile");
        read(c.masks,2);
        uint8_t h,flags;read(&h,1);read(&flags,1);
        c.height=h*.625f;
        c.canopy=flags&3;
        c.blocked=(flags&4)!=0;
        c.cliff=(flags&8)!=0; // Absent in older fixtures, which only identify blocked cells.
        c.flip=((c.masks[0]|c.masks[1])&16)!=0;
    }
    if(file.peek()==EOF) return; // A grass-only VGP1 file has no object records.
    if(number()!=0x31544756u) throw std::runtime_error("Unknown terrain extension");
    const unsigned n=number();
    if(n>65536) throw std::runtime_error("Too many vegetation sites");
    trees.resize(n);
    for(auto& site:trees) {
        read(&site.x,4);read(&site.y,4);read(&site.species,1);read(&site.small,1);
        if(!contains(site.x,site.y) || site.species>3 || site.small>1)
            throw std::runtime_error("Invalid tree site");
    }
    std::vector<uint8_t> water((cells.size()+7)/8);
    read(water.data(),water.size());
    for(size_t i=0;i<cells.size();++i)
        cells[i].water=(water[i/8]&(1u<<(i%8)))!=0;
    if(file.peek()==EOF) return;
    if(number()!=0x314c4756u) throw std::runtime_error("Unknown preview lighting");
    auto vector=[&]() {
        float v[3];
        read(v,sizeof v);
        for(float f:v) if(!std::isfinite(f) || fabsf(f)>4096)
            throw std::runtime_error("Invalid preview light");
        return Vec{v[0],v[1],v[2]};
    };
    auto direction=[&]() {
        Vec ray=vector();
        return dot(ray,ray)>1.e-8f?art::normalized(ray*(-1.f)):Vec{0,0,1};
    };
    // Approximate the game's reforgeLighting and lightOn for a flat
    // patch. Bake the two fill lights into ambient once per map. The
    // preview has no exposure pass, so retain some neutral sky light.
    const Vec ambient=vector(),key=vector();
    sun=direction();
    const Vec luma{.299f,.587f,.114f};
    const float intensity=dot(key,luma);
    const float warmth=std::clamp((intensity-.25f)*2,0.f,1.f);
    const float share=.72f+.16f*(1-warmth);
    const float direct=intensity*std::max(.3f,sun.z);
    const float gain=direct>.001f?std::min(1.35f,1.04f*(1+dot(ambient,luma)*(1-share)/direct)):1;
    Vec level=product(ambient,Vec{1-.11f*warmth,1,1+.2f*warmth})*share+key*(gain*std::max(0.f,sun.z));
    for(int i=0;i<2;++i) {
        const Vec fill=vector();
        level=level+fill*(.6f*std::max(0.f,direction().z));
    }
    const float sky=.15f+.19f*dot(level,luma);
    light=level*.81f+Vec{sky,sky,sky};
    mapLight=true;
}

// A fully local fixture, including paths, transitions, woodland and tall grass.
void Scene::meadow() {
    name="Meadow"; width=height=244; border=122;
    tiles.resize(fp::DRY_GRASS+1);
    const Vec palette[]={{.52f,.41f,.285f},{.28f,.36f,.18f},{.39f,.50f,.23f},
                        {.45f,.53f,.265f},{.48f,.50f,.22f},{.64f,.545f,.31f}};
    for (int k=0;k<=fp::DRY_GRASS;k++) {
        auto& tile=tiles[k];
        tile.kind=fp::BladeStyle(k);
        if(!k) tile.bare=fp::BARE_DIRT;
        for (int i=0;i<32*32;i++)
            tile.pixels[i]=colour(palette[k]*(.88f+.24f*art::randomAt(i,k,156)));
        tile.filter();
    }
    cells.resize(width*height);
    for (int j=0;j<height;++j) for(int i=0;i<width;++i) {
        const float x=world(i),y=world(j);
        auto& cell=cells[j*width+i];
        cell.height=12*noise(x/102,y/102,10)+3.5f*sinf(.018f*x+.014f*y)+5*cosf(y*.031f);
        const float m=noise(x/123,y/93,234);
        const float path=fabsf(x-58-37*sinf(y*.021f)-27*cosf(y*.013f));
        int k=m<.27f?fp::WOODLAND:m<.45f?fp::TURF:m<.61f?fp::FLOWERS:m<.81f?fp::TALL_FIELD:fp::DRY_GRASS;
        cell.tiles[0]=cell.tiles[1]=uint16_t(path<7?0:k);
        cell.tiles[2]=0;
        cell.shade=.70f+.28f*noise(x/34,y/34,200);
        cell.flip=(fp::hash(i,j,444)&1)!=0;
        if(path>=7 && path<16) cell.masks[1]=x<58+37*sinf(y*.021f)+27*cosf(y*.013f)?6:9;
    }
    // Keep the original surface and grass placement identical for comparison.
    for(int j=-36;j<=36;++j) for(int i=-36;i<=36;++i) {
        float x=31*(i+art::randomAt(i,j,61)*.75f),y=31*(j+art::randomAt(i,j,62)*.75f);
        float grove=noise(x/176,y/125,65);
        if((x*x+y*y<145*145 || (grove>.54f && art::randomAt(i,j,66)<.44f)) &&
           at(cell(x),cell(y)).tiles[0]!=0)
            trees.push_back({x,y,uint8_t(grove<.4f?3:art::randomAt(i,j,68)<.18f?1:0),0});
    }
}

Scene::Scene(const std::string& path) {
    if(path.empty()) meadow(); else load(path);
    for(int y=0;y<height-1;++y) for(int x=0;x<width-1;++x) {
        Cell& c=cells[y*width+x];
        float east=at(x+1,y).height,north=at(x,y+1).height;
        const float facing=sun.x*(c.height-east)+sun.y*(c.height-north);
        const float slope=mapLight?.064f*facing:.035f*(east-c.height)+.02f*(north-c.height);
        c.shade*=std::clamp(.95f+slope,.56f,1.16f);
        if(c.blocked || fp::tooSteep(c.height,east,north,at(x+1,y+1).height,CellSize)) continue;
        for(int k=0;k<3;++k) {
            if(k>0 && !(c.masks[k-1]&15)) continue;
            const auto& tile=tiles[c.tiles[k]];
            c.grass|=tile.kind!=fp::NO_BLADES;
            c.steppe|=tile.steppe;
        }
        hasSteppe|=c.steppe;
    }
    patches(field,detail::PATCH_CELLS);
    growCover();
    indexCrowns();
    patches(curved,BladeSide);
    children.resize(field.size());
    const int side=detail::PATCH_CELLS,columns=(width-2)/side+1;
    for(unsigned i=0;i<curved.size();++i) {
        const auto& patch=curved[i];
        auto& parent=children[(patch.y/side)*columns+patch.x/side];
        parent.ids[parent.count++]=i;
    }
    constrain(start);
}

// Adapt the terrain rules of Zero Hour Reforged's 215597522 and 3b8c3c083
// to the preview's tile, canopy and no-go masks. Generate once, using map
// coordinates so camera changes and quality toggles never reseed a site.
void Scene::growCover() {
    using namespace fp;
    const bool skirt=border*2<std::min(width,height);
    const int across=(width+7)/8;
    std::vector<uint8_t> shrubs(across*((height+7)/8));
    offsets.reserve(field.size()+1);
    for(const auto& patch:field) {
        offsets.push_back(unsigned(cover.size()));
        for(int j=patch.y;j<std::min(height-1,patch.y+patch.side);++j)
        for(int i=patch.x;i<std::min(width-1,patch.x+patch.side);++i) {
            Cell& c=cells[j*width+i];
            if(c.water || tooSteep(c.height,at(i+1,j).height,at(i,j+1).height,at(i+1,j+1).height,CellSize)) continue;
            const auto& tile=tiles[c.tiles[0]];
            const bool green=c.grass || tile.kind!=NO_BLADES;
            const Bare bare=green?BARE_NONE:tile.bare;
            if(!green && bare==BARE_NONE && !c.cliff) continue;
            const int x=i-border,y=j-border;
            const int outside=skirt?border-std::min({i,j,width-2-i,height-2-j}):0;
            const bool white=bare==BARE_SNOW,dry=bare==BARE_DESERT || bare==BARE_DIRT;
            const auto plant=[&](Species type,const Tuft& t,float size,bool high) {
                Vec p=surface(world(i)+t.fx*CellSize,world(j)+t.fy*CellSize);
                cover.push_back({p,size,uint8_t(unsigned(t.yaw*(1024/art::Tau))),uint8_t(t.rank>>24),type,high});
            };
            // Extra cover is confined to the border or to flat, impassable
            // shelves with nearby grass. Do not infer cliffs from a texture.
            if(outside>0 || c.cliff) {
                const bool arid=dry || bare==BARE_ROCKY;
                bool forest=green;
                if(c.cliff && !forest && !arid && !white) {
                    for(int v=std::max(0,j-2);v<=std::min(height-2,j+2);++v)
                    for(int u=std::max(0,i-2);u<=std::min(width-2,i+2);++u)
                        forest|=at(u,v).grass;
                }
                const Piece shape=arid?PIECE_DRY_GRASS:PIECE_SNOW_SHRUB;
                const float roll=unit(hash(x,y,SALT_PIECE+shape));
                const int salt=SALT_PIECE+(arid?0x51:white?0x52:0x53);
                if((forest || white || arid) && roll<(arid?.12f:white?.50f:.40f) &&
                   blockActive(x,y,arid?5:4,salt,arid?.54f:white?.63f:.75f)) {
                    const auto t=placeTuft(x,y,pieceSlot(shape));
                    const bool high=(arid || white) && roll<(arid?.06f:.25f) &&
                                    blockActive(x,y,arid?5:4,salt,arid?.30f:.35f);
                    const Species species=arid?Species::Bunchgrass:white?Species::Bush:Species::Fir;
                    plant(species,t,(arid?DRY_GRASS_HEIGHT:white?SNOW_SHRUB_HEIGHT:46.f)*t.scale,high);
                    continue;
                }
            }
            if(c.blocked || !(green || dry || white)) continue;
            unsigned char cell[CELL_BYTES]={};
            cell[BYTE_CANOPY]=c.canopy;
            cell[BYTE_GRASS]=green?255:0;
            cell[BYTE_KIND]=uint8_t(bare);
            for(const Cell* n:{&at(i+1,j),&at(i,j+1),&at(std::max(0,i-1),j),&at(i,std::max(0,j-1))}) {
                if(n->blocked) cell[BYTE_KIND]|=KIND_HUG;
                if(green && !n->grass) cell[BYTE_FLAGS]|=CF_EDGE;
            }
            growUnderstory(x,y,cell,c.steppe,tile.kind,shrubs[(j/8)*across+i/8],
                [&](Species type,const Tuft& t,float size,bool high) {
                    plant(type,t,size,high);
                    if(type==Species::Fern) return;
                    c.bushU=uint8_t(t.fx*255+.5f);
                    c.bushV=uint8_t(t.fy*255+.5f);
                    c.bushRadius=uint8_t(size*255/CellSize+.5f);
                });
        }
    }
    offsets.push_back(unsigned(cover.size()));
    cover.shrink_to_fit();
}

// Build this once, while cover is immutable. Grass workers then only visit
// overlapping crowns, including ones rooted on the other side of a patch.
void Scene::indexCrowns() {
    constexpr int side=detail::PATCH_CELLS;
    const int columns=(width-2)/side+1;
    for(const auto& plant:cover) {
        if(plant.kind!=Species::Scrub && plant.kind!=Species::Bush && plant.kind!=Species::Lilac) continue;
        const Vec p=plant.root;
        const int i=cell(p.x),j=cell(p.y);
        const float reach=plant.size*1.3f;
        for(int y=std::max(0,j-1);y<=std::min(height-2,j+1);++y)
        for(int x=std::max(0,i-1);x<=std::min(width-2,i+1);++x) {
            const float dx=p.x-std::clamp(p.x,world(x),world(x+1));
            const float dy=p.y-std::clamp(p.y,world(y),world(y+1));
            if(dx*dx+dy*dy>=reach*reach) continue;
            Cell& c=cells[y*width+x];
            if(!c.grows(Foliage::Ultra)) {
                // Add sparse straw on bare dry ground only. Never extend
                // a plant skirt across a painted path, water or a cliff.
                const auto bare=tiles[c.tiles[0]].bare;
                if((bare!=fp::BARE_DESERT && bare!=fp::BARE_DIRT) || c.blocked || c.water ||
                   c.masks[0] || c.masks[1] ||
                   fp::tooSteep(c.height,at(x+1,y).height,at(x,y+1).height,at(x+1,y+1).height,CellSize))
                    continue;
                ++field[(y/side)*columns+x/side].skirts;
            }
            c.crowns|=uint16_t(1u<<((j-y+1)*3+i-x+1));
        }
    }
}

void Scene::patches(std::vector<Patch>& out,int side) {
    for(int y=0;y<height-1;y+=side) for(int x=0;x<width-1;x+=side) {
        Patch p{x,y,side};
        float low=1.e9f, high=-1.e9f;
        for(int j=y;j<=std::min(y+side,height-1);++j) for(int i=x;i<=std::min(x+side,width-1);++i) {
            const Cell& c=at(i,j);
            if(i<x+side && j<y+side && i<width-1 && j<height-1) {
                if(c.grass) ++p.cells;
                else if(c.steppe) ++p.steppe;
                else if(c.crowns) ++p.skirts;
            }
            low=std::min(low,c.height);high=std::max(high,c.height);
        }
        float half=side*CellSize*.5f;
        p.center={world(x)+half,world(y)+half,(low+high)*.5f+5};
        p.extent={half+9,half+9,(high-low)*.5f+10};
        if(p.sites(Foliage::Ultra) || side==detail::PATCH_CELLS) out.push_back(p);
    }
}

void Scene::constrain(Camera& camera) const {
    camera.x=std::clamp(camera.x,world(1),world(width-2));
    camera.y=std::clamp(camera.y,world(1),world(height-2));
    camera.span=std::clamp(camera.span,30.f,820.f);
    camera.pitch=std::clamp(camera.pitch,20.f,85.f);
}

bool Scene::pick(const View& view,float nx,float ny,Vec& p) const {
    Vec ray=view.forward+view.right*(nx*view.tanX)+view.up*(ny*view.tanY);
    if(ray.z>=0) return false;
    // Ray march to the first visible surface, including raised terrain.
    float near=1;
    for(float far=near;far<10000;far+=CellSize*.25f) {
        Vec t=view.eye+ray*far;
        if(t.z < -32) break;
        if(!contains(t.x,t.y) || t.z>elevation(t.x,t.y)) {near=far;continue;}
        for(int i=0;i<12;++i) {
            float mid=(near+far)*.5f;
            Vec v=view.eye+ray*mid;
            if(v.z>elevation(v.x,v.y)) near=mid;
            else far=mid;
        }
        t=view.eye+ray*far;
        if(!contains(t.x,t.y)) return false;
        p=surface(t.x,t.y);
        return true;
    }
    return false;
}

float Scene::elevation(float x,float y) const {
    float u=std::clamp(x/CellSize+border,0.f,float(width-1));
    float v=std::clamp(y/CellSize+border,0.f,float(height-1));
    int i=std::min(width-2,int(u)),j=std::min(height-2,int(v));
    u-=i;v-=j;
    float a=at(i,j).height,b=at(i+1,j).height,c=at(i+1,j+1).height,d=at(i,j+1).height;
    if (at(i,j).flip) return u+v<=1 ? a*(1-u-v)+b*u+d*v : c*(u+v-1)+d*(1-u)+b*(1-v);
    return u>=v ? a*(1-u)+b*(u-v)+c*v : a*(1-v)+c*u+d*(v-u);
}

Sample Scene::sample(const Cell& cell,float u,float v,float pick,Foliage tier) const {
    auto alpha=[&](int layer){
        const int mask=cell.masks[layer];
        if (!mask) return 0.f;
        unsigned char a[4];
        for (int i=0;i<4;++i) a[i]=(mask&(1<<i))?255:0;
        return fp::bladeAlpha(a,mask&16,u,v);
    };
    fp::BladeBlend b(alpha(0),alpha(1));
    auto& base=tiles[cell.tiles[0]]; auto& primary=tiles[cell.tiles[1]]; auto& extra=tiles[cell.tiles[2]];
    const int texel=std::min(7,int(v*8))*8+std::min(7,int(u*8));
    Vec tint=base.mip[texel]*b.base+primary.mip[texel]*b.overlay+extra.mip[texel]*b.extra;
    return {tiles[cell.tiles[b.pick(pick)]].style(tier),
            b.cover(base.style(tier),primary.style(tier),extra.style(tier)),tint};
}
} // namespace veg
