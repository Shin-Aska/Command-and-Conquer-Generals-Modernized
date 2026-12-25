// Standalone reproduction of W3DGrassBuffer::buildBlades and drawChunks. Placement,
// clump geometry, field texture generation and distance handover use the production helpers.
#include "Grass.h"
#include "W3DDevice/GameClient/TerrainSubdivide.h"
#include <cstring>
#include <optional>
#include <stdexcept>

namespace veg {
// The intensity, height, reach and clump budget follow Zero Hour Reforged's
// Ultra foliage (215597522, 3b8c3c083). The compact renderer limits instances
// directly, so a large number of sparse patches never suppresses the blades.
Selection::Selection(const Scene& s,const View& v,const Options& o)
    :tier(o.grassTier(s)),level(coverSpan(v.span,tier==Foliage::Ultra)) {
    for(unsigned i=0;i<s.field.size();++i)
        if(v.sees(s.field[i])) ground.push_back(i);
    level.blades=std::min(1.f,level.blades*o.density);
    if (level.blades>0) {
        auto include=[&](unsigned i) {
            if(!s.curved[i].sites(tier) || !v.sees(s.curved[i])) return;
            eligible+=s.curved[i].sites(tier);
            blades.push_back(i);
        };
        if(o.mode==Mode::Instanced) {
            for(auto id:ground) {
                const auto& group=s.children[id];
                for(unsigned j=0;j<group.count;++j) include(group.ids[j]);
            }
            if(!o.stream) std::sort(blades.begin(),blades.end());
        } else {
            for(unsigned i=0;i<s.curved.size();++i) include(i);
        }
        // Current reproduces the 80-slot handover. For the two equal-work modes,
        // apply exactly the same distance and clump limits without the slot fade.
        if(o.mode==Mode::Current) level.limitDetail(eligible,int(blades.size()));
        const float budget=coverBudget(tier==Foliage::Ultra);
        if(eligible)
            level.blades=std::min(level.blades,o.density*budget/(detail::DENSE_ROUNDS*eligible));
    }
    int cells=0;
    for(unsigned i:ground) {
        if(s.field[i].sites(tier) && o.field && level.tufts()>0) {
            field.push_back(i);
            cells+=s.field[i].sites(tier);
        }
    }
    level.limitField(cells);
    auto sort=[&](std::vector<unsigned>& ids,const std::vector<Patch>& patches) {
        auto distance=[&](unsigned i) {
            const Patch& p=patches[i];
            Vec d=p.center-v.focus;
            float dx=std::max(0.f,fabsf(d.x)-p.side*CellSize*.5f);
            float dy=std::max(0.f,fabsf(d.y)-p.side*CellSize*.5f);
            return dx*dx+dy*dy;
        };
        std::sort(ids.begin(),ids.end(),[&](unsigned a,unsigned b){
            return distance(a)!=distance(b)?distance(a)<distance(b):a<b;
        });
    };
    if(o.stream) sort(blades,s.curved);
    if(o.stream || field.size()>detail::FIELD_SLOTS) sort(field,s.field);
    if(field.size()>detail::FIELD_SLOTS) field.resize(detail::FIELD_SLOTS);
}

namespace {
struct Corner {int x,y;};
constexpr Corner corners[]={{0,0},{1,0},{1,1},{0,1}};
struct Stalk {
    int kind,x,y;
    Vec pos,root,tip;
    float height,sway,edge,flowers,shade;
};

// Even discarded sites contribute to the prefix length and ambient shading.
// Their wind, lighting, tint and terrain elevation are never consumed.
bool visit(const Scene& scene,int i,int j,int round,bool field,Stalk& out,bool keep,Foliage tier) {
    const bool lush=tier==Foliage::Ultra;
    const Cell& cell=scene.at(i,j);
    const detail::Site site(i,j,round,!field);
    int sx=site.x,sy=site.y;
    auto random=[&](int n){return art::randomAt(sx,sy,n);};
    Sample sample;
    if(!cell.masks[0] && !cell.masks[1]) {
        const auto& tile=scene.tiles[cell.tiles[0]];
        const int t=std::min(7,int(site.v*8))*8+std::min(7,int(site.u*8));
        sample={tile.style(tier),1.f,keep?tile.mip[t]:Vec{}};
    } else sample=scene.sample(cell,site.u,site.v,random(115),tier);
    const float x=scene.world(i)+site.u*CellSize, y=scene.world(j)+site.v*CellSize;
    float taper=1.f,densityScale=1.f;
    if(lush && cell.crowns) {
        float r2=2.f;
        for(int slot=0,bits=cell.crowns;bits;bits>>=1,++slot) {
            if(!(bits&1)) continue;
            const int dx=slot%3-1,dy=slot/3-1;
            const Cell& root=scene.at(i+dx,j+dy);
            const float du=(site.u-dx)*255-root.bushU,dv=(site.v-dy)*255-root.bushV;
            r2=std::min(r2,(du*du+dv*dv)/(root.bushRadius*root.bushRadius));
        }
        const float r=sqrtf(r2);
        taper=.34f+.66f*art::smooth((r-.17f)*1.08f);
        if(!sample.kind && !cell.grass && !cell.steppe) {
            if(r>=1.3f) return false;
            sample.kind=fp::DRY_GRASS;
            const float drift=art::smooth((noise(x/3.7f,y/3.7f,635)-.27f)*2.3f);
            sample.coverage=art::smooth((1.03f+.27f*drift-r)*1.69f);
            densityScale=.14f+.61f*drift;
            taper*=.44f+.45f*drift;
        }
    }
    int kind=sample.kind;
    if(!kind) return false;
    if(lush && kind!=fp::DRY_GRASS && noise(x/45,y/45,106)>.62f) kind=fp::FLOWERS;
    const auto& style=art::styles[kind];
    const float patch=noise(x/14,y/14,92);
    float density=style.density*(cell.canopy>=3?.4f:cell.canopy==2?.7f:1);
    if(kind==fp::DRY_GRASS || kind==fp::WOODLAND)
        density*=.5f+.8f*art::smooth((patch-.2f)*1.8f);
    const bool dryPatch=adjustCover(kind,lush,tier!=Foliage::Base && cell.steppe,cell.grass,
                                     x,y,patch,noise,densityScale,taper);
    if(random(33)>=density*densityScale) return false;
    const float edge=art::smooth(sample.coverage*1.65f)*taper;
    if(edge<.08f) return false;
    const float h=(kind==fp::TURF?2.3f+1.4f*patch:1.1f+1.8f*patch)
        *style.height*(.76f+.48f*random(34))*edge*coverScale(kind,lush);
    const float flowers=kind==fp::FLOWERS?art::smooth((noise(x/8,y/8,105)-.42f)*3.8f):0;
    if(!keep) {
        out={kind,sx,sy,{x,y,0},{},{},h,0,edge,flowers,0};
        return true;
    }
    float sway=float(fp::swayType(x,y,1,0,220.f))
        +(kind==fp::TURF||kind==fp::WOODLAND?.09f:kind==fp::DRY_GRASS?.05f:0.f);
    const float dry=art::smooth((noise(x/32,y/32,43)-.37f)*2.7f);
    Vec root=style.root*.35f+sample.tint*.34f;
    Vec tip=(style.tip*.48f+sample.tint*.75f)*(.96f+.08f*dry);
    if(dryPatch) strawColour(patch,random(104),root,tip);
    if(scene.mapLight) {
        root=product(root,scene.light);
        tip=product(tip,scene.light*.78f+Vec{.22f,.22f,.22f});
    }
    out={kind,sx,sy,{x,y,field?0.f:scene.elevation(x,y)-.12f},root,tip,h,sway,edge,flowers,cell.shade};
    return true;
}

void tuft(Mesh& mesh,const Stalk& c,const Scene& scene) {
    using namespace art::Tufts;
    auto random=[&](int n){return art::randomAt(c.x,c.y,n);};
    int variant=int(fp::hash(c.x,c.y,162)%variants);
    if(c.kind==fp::FLOWERS) variant=variant%(variants/2)+(random(163)<c.flowers?variants/2:0);
    const float half=width*(.36f+.26f*random(164))*sqrtf(c.edge)*(c.kind==fp::TURF?.8f:1.f);
    const float a=art::Tau*random(165);
    const float top=c.height*scale(c.kind)*(c.kind==fp::TURF?1.14f:1.04f);
    const auto& base=art::styles[c.kind].tip;
    const Pixel gain=colour(Vec{c.tip.x/base.x,c.tip.y/base.y,c.tip.z/base.z}*(.5f*c.shade));
    const float dx=half*cosf(a),dy=half*sinf(a);
    const float z0=scene.elevation(c.pos.x-dx,c.pos.y-dy)-.12f;
    const float z1=scene.elevation(c.pos.x+dx,c.pos.y+dy)-.12f;
    for(auto q:corners) {
        float u=q.x?dx:-dx,v=q.x?dy:-dy,z=q.x?z1:z0;
        mesh.vertices.push_back({{c.pos.x+u,c.pos.y+v,z+top*q.y},{c.sway,packOffset(u,v),z},gain,
                                 (variant+(q.x?.94f:.06f))/variants,
                                 (c.kind+(q.y?.94f:.06f))/variants});
    }
    mesh.quad(false);
}

// Without a contact texture the only consumers of BladeShade are rootLight()
// samples on the retained prefix. Bin those texels once. Subsequent (hidden)
// plants can then stamp exactly the same falloff into only the relevant pixels.
struct RootSamples {
    static constexpr int Size=fp::BladeShade::SIZE, Side=8, Bins=Size/Side;
    static_assert(Size%Side==0);
    struct Bin {
        uint64_t used=0;
        uint8_t n=0,points[Side*Side];
    };
    Bin grid[Bins][Bins];

    void remember(float x,float y,const fp::BladeShade& shade) {
        int u=int(x*shade.scale),v=int(y*shade.scale);
        if(x<0 || y<0 || u>=Size || v>=Size) return;
        auto& bin=grid[v/Side][u/Side];
        int local=v%Side*Side+u%Side;
        uint64_t bit=uint64_t(1)<<local;
        if(bin.used&bit) return;
        bin.used|=bit;
        bin.points[bin.n++]=uint8_t(local);
    }
    void add(float x,float y,float height,fp::BladeShade& s) const {
        const float h=std::min(height,5.f);
        const float cx=(x+.13f*h*s.alongX)*s.scale-.5f;
        const float cy=(y+.13f*h*s.alongY)*s.scale-.5f;
        const float radius=(.69f+.13f*h)*s.scale, extent=radius*1.37f;
        const float inv=1/(radius*radius),strength=std::min(64*h,128.f);
        const int x0=std::max(0,int(cx-extent))/Side, x1=std::min(Size-1,int(cx+extent))/Side;
        const int y0=std::max(0,int(cy-extent))/Side, y1=std::min(Size-1,int(cy+extent))/Side;
        for(int j=y0;j<=y1;++j) for(int i=x0;i<=x1;++i) {
            const auto& bin=grid[j][i];
            for(unsigned n=0;n<bin.n;++n) {
                const int u=i*Side+bin.points[n]%Side, v=j*Side+bin.points[n]/Side;
                auto& pixel=s.pixels[v*Size+u];
                if(pixel==255) continue;
                const float dx=u-cx,dy=v-cy,along=dx*s.alongX+dy*s.alongY;
                const float falloff=1-(dx*dx+dy*dy-.46f*along*along)*inv;
                if(falloff>0) pixel=uint8_t(std::min(255,pixel+int(strength*falloff*falloff)));
            }
        }
    }
};

void makeContacts(PatchData& data,const Scene& scene,const Patch& p,const fp::BladeShade& shade,
                  const std::array<bool,BladeSide*BladeSide>& planted) {
    constexpr int size=fp::BladeShade::SIZE;
    data.shadow.reserve(size*size);
    for (auto intensity:shade.pixels) data.shadow.push_back(((intensity*90u)>>8)*0x010101u | 0xff000000u);
    for(int j=0;j<p.side;++j) for(int i=0;i<p.side;++i) {
        if(!planted[j*BladeSide+i]) continue;
        int first=int(data.contact.vertices.size());
        for(int b=0;b<3;++b) for(int a=0;a<3;++a) {
            float x=scene.world(p.x+i)+a*CellSize*.5f,y=scene.world(p.y+j)+b*CellSize*.5f;
            data.contact.vertices.push_back({{x,y,scene.elevation(x,y)+.035f},{},0,
                                (i+a*.5f)/p.side,(j+b*.5f)/p.side});
        }
        size_t at=data.contact.indices.size();
        data.contact.indices.resize(at+24);
        TerrainSubdivide::cell(data.contact.indices.data()+at,first,scene.at(p.x+i,p.y+j).flip);
    }
}
} // namespace

Mesh groundMesh(const Scene& s,const Patch& p) {
    Mesh mesh;
    for(int y=p.y;y<std::min(p.y+p.side,s.height-1);y++) for(int x=p.x;x<std::min(p.x+p.side,s.width-1);x++) {
        const Cell& cell=s.at(x,y);
        for(int k=0;k<4;++k) {
            int i=x+corners[k].x,j=y+corners[k].y;
            Vec tiles{float(cell.tiles[0]),float(cell.tiles[1]),float(cell.tiles[2])};
            Vec channels{Scene::weight(cell.masks[0],k),Scene::weight(cell.masks[1],k),s.at(i,j).shade*.75f};
            mesh.vertices.push_back({{s.world(i),s.world(j),s.at(i,j).height},tiles,colour(channels),
                                     float(corners[k].x),float(corners[k].y)});
        }
        mesh.quad(cell.flip);
    }
    return mesh;
}

PatchData makeGrass(const Scene& scene,const Patch& p,bool field,bool expanded,float fraction,bool contacts,Foliage tier) {
    PatchData data;
    fp::BladeShade shade(CellSize,-scene.sun.x,-scene.sun.y);
    const int rounds=field?detail::ROUNDS:detail::DENSE_ROUNDS;
    const float ox=scene.world(p.x),oy=scene.world(p.y);
    // Keep a little zoom headroom. Only selected clumps are sent to the GPU.
    const unsigned keep=unsigned(p.sites(tier)*rounds*std::min(1.f,fraction*1.15f+.015f))+1;
    std::optional<RootSamples> samples;
    if(!field && !expanded && !contacts && keep<640) samples.emplace();
    std::array<bool,BladeSide*BladeSide> planted{};
    if(field || expanded) {
        data.mesh.vertices.reserve(std::min(63500,p.sites(tier)*rounds*(field?4:20)));
        data.mesh.indices.reserve(std::min(63500,p.sites(tier)*rounds*(field?6:24)));
        if(expanded) data.ends.reserve(p.sites(tier)*rounds);
    } else data.plants.reserve(keep);
    art::Mesh clump;
    int indices=0;
    static const auto sizes=[] {
        std::array<unsigned,Shapes> len{};
        for(unsigned i=0;i<Shapes;++i) len[i]=unsigned(templateIndices(i).size());
        return len;
    }();
    for(int round=0;round<rounds;round++) {
        if(!field && indices+p.sites(tier)*66>65535-2048-p.sites(tier)*24) break;
        for(int y=p.y;y<std::min(p.y+p.side,scene.height-1);y++)
            for(int x=p.x;x<std::min(p.x+p.side,scene.width-1);x++) {
                if(!scene.at(x,y).grows(tier)) continue;
                Stalk plant;
                if(!visit(scene,x,y,round,field,plant,field || expanded || data.total<keep,tier)) continue;
                ++data.total;
                if(field) {
                    tuft(data.mesh,plant,scene);
                    continue;
                }
                if(samples) {
                    if(data.total>keep) samples->add(plant.pos.x-ox,plant.pos.y-oy,plant.height,shade);
                    else samples->remember(plant.pos.x-ox,plant.pos.y-oy,shade);
                } else {
                    shade.add(plant.pos.x-ox,plant.pos.y-oy,plant.height);
                    planted[(y-p.y)*BladeSide+x-p.x]=true;
                }
                if(expanded) {
                    clump.vertices.clear();clump.indices.clear();
                    art::growClump(clump,plant.kind,plant.x,plant.y,plant.pos,plant.height,
                                   plant.root,plant.tip,plant.edge>.55f,plant.flowers,Sun);
                    auto offset=data.mesh.vertices.size();
                    for(const auto& v:clump.vertices)
                        data.mesh.vertices.push_back({v.p,{plant.sway,1,plant.pos.z},colour(v.light*plant.shade),v.u,v.v});
                    for(auto k:clump.indices) data.mesh.indices.push_back(uint16_t(offset+k));
                    indices=int(data.mesh.indices.size());
                    data.ends.push_back(unsigned(indices));
                } else {
                    unsigned shape=topology(plant.kind,plant.x,plant.y,plant.edge>.55f,plant.flowers);
                    indices+=sizes[shape];
                    if(data.total>keep) continue;
                    uint32_t seed=uint32_t(plant.x)*0x8da6b343u ^ uint32_t(plant.y)*0xd8163841u;
                    uint32_t light=std::min(255u,unsigned(plant.shade*192+.5f));
                    data.plants.push_back({plant.pos,plant.height,colour(plant.root),colour(plant.tip),seed,
                                           shape|(light<<9)|(uint32_t(plant.sway)<<25)});
                }
            }
    }
    if(field || !data.total) return data;
    // Saturating additions commute. Defer the prefix until all of its
    // sample coordinates are known, so it can use the sparse pass too.
    if(samples) for(const auto& c:data.plants)
        samples->add(c.root.x-ox,c.root.y-oy,c.height,shade);
    for(auto& v:data.mesh.vertices) if(v.position.z==v.attrib.z)
        v.attrib.y=shade.rootLight(v.position.x-ox,v.position.y-oy);
    for(auto& c:data.plants) {
        float ao=shade.rootLight(c.root.x-ox,c.root.y-oy);
        c.flags|=uint32_t(ao*255+.5f)<<17;
    }
    if(contacts) makeContacts(data,scene,p,shade,planted);
    return data;
}

void verifyGrass() {
    const Scene s("");
    Camera c=s.start;
    for (float span:{75.f,155.f,258.f,340.f,355.f,774.f}) {
        c.span=span;
        View view(c,s.elevation(c.x,c.y),16.f/9.f);
        Options o;o.mode=Mode::Current;
        Selection base(s,view,o);
        o.mode=Mode::Instanced;
        Selection trial(s,view,o);
        if(base.blades!=trial.blades || base.eligible!=trial.eligible)
            throw std::runtime_error("Field hierarchy lost a visible patch");
        if ((base.blades.size()>=detail::DETAIL_SLOTS && base.level.blades>0) ||
            ((span<355)!=(trial.level.blades>0))) throw std::runtime_error("LOD regression");
    }
    for(float span:{258.f,420.f,590.f}) {
        c.span=span;
        const View view(c,s.elevation(c.x,c.y),16.f/9);
        Options o;o.foliage=Foliage::Ultra;
        o.mode=Mode::Instanced;
        const Selection instances(s,view,o);
        o.mode=Mode::Expanded;
        const Selection expanded(s,view,o);
        o.mode=Mode::Current;
        const Selection control(s,view,o);
        if(control.tier!=Foliage::Base || instances.tier!=Foliage::Ultra || expanded.blades!=instances.blades ||
           expanded.level.blades!=instances.level.blades || (span<551)!=(instances.level.blades>0) ||
           (span==258 && (control.level.blades || !instances.eligible)))
            throw std::runtime_error("Ultra grass budget or visibility regression");
    }
    for(int kind=fp::WOODLAND;kind<=fp::DRY_GRASS;++kind) for(int k=0;k<250;++k) {
        art::Mesh m;
        art::growClump(m,kind,17,k,{},2,{},{},true,1);
        const auto indices=templateIndices(topology(kind,17,k,true,1));
        if(m.indices.size()!=indices.size()) throw std::runtime_error("Topology mismatch");
    }
    for(auto tier:{Foliage::Base,Foliage::Ultra}) for(size_t k=0;k<s.curved.size();k+=157) {
        const auto& p=s.curved[k];
        auto a=makeGrass(s,p,false,true,1,false,tier),b=makeGrass(s,p,false,false,1,false,tier);
        if(a.total!=b.total || b.total!=b.plants.size()) throw std::runtime_error("Placement mismatch");
        for(float fraction:{.005f,.11f,.18f}) {
            auto prefix=makeGrass(s,p,false,false,fraction,false,tier);
            if(prefix.total!=b.total || prefix.plants.size()>b.plants.size() ||
               prefix.plants.size()<unsigned(fraction*b.total+.5f) ||
               (!prefix.plants.empty() &&
                std::memcmp(b.plants.data(),prefix.plants.data(),prefix.plants.size()*sizeof(Plant))))
                throw std::runtime_error("Sparse root sample mismatch");
        }
        size_t count=0;
        for(size_t n=0;n<b.total;++n) {
            count+=templateIndices(b.plants[n].shape()).size();
            if(count!=a.ends[n]) throw std::runtime_error("Prefix mismatch");
        }
    }
}
} // namespace veg
