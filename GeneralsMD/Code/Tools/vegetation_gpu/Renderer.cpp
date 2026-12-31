// No engine instance, DX8 state or game renderer mutations. Both runs go through
// the same SDL batch recorder and own their buffers until the batch is submitted.
#include "Renderer.h"
#include "FalloutHaze.h"
#include "PatchJobs.h"
#include "Vegetation/VegetationGpu.h"
#include "Interactions.h"
#include "Artwork.h"
#include "Shaders.h"
#include "Vegetation/FireVolume.h"
#include "SdlGpuFrame.h"
#include "sdl3shadercompile.h"
#include "sdl3storage.h"
#include <SDL3/SDL.h>
#include <cstring>
#include <map>
#include <stdexcept>

namespace veg {
namespace {
enum Pipeline { Land, Tuft, Blade, Instance, Shadow, UI, MarkedLand, MarkedTuft, MarkedBlade, MarkedInstance,
                Object, Billboard, Count };
using namespace gpu;
struct Uniform {
    Float4 eye,right,up,forward,params,detail,wind[fp::SWAY_TYPES+1],marks;
};
static_assert(sizeof(Uniform)==18*16);
Float4 vector(Vec v) {return {v.x,v.y,v.z,0};}

struct Geometry {
    Buffer vb,ib;
    unsigned count=0;
    uint64_t bytes=0;
};
struct Resident {
    Geometry geometry,contact;
    Texture shade;
    std::vector<uint32_t> ends;
    std::vector<Plant> plants;
    unsigned total=0,last=0;
    bool shadows=false;
    unsigned needed(float fraction) const {return unsigned(fraction*total+.5f);}
    uint64_t hostBytes() const {return plants.capacity()*sizeof(Plant)+ends.capacity()*sizeof(uint32_t);}
    uint64_t contactBytes() const {
        return contact.bytes+(shade?(plants.empty()?4u:1u)*fp::BladeShade::SIZE*fp::BladeShade::SIZE:0);
    }
};
using Cache=std::map<unsigned,Resident>;
struct Pending {
    SdlRecordedDraw draw;
    Uniform values;
};
Program pipeline(SdlGpuFrame& f,Pipeline kind,const char* v,const char* p,bool winter=false) {
    static_assert(Surface::Cells==4 && Surface::Side==34 && Surface::Columns==16,
                  "Keep the terrain cell and mask atlas layout in sync with Shaders.h");
    static_assert(artwork::Dust==11,"Keep the powder tint in sync with Shaders.h");
    static_assert(artwork::ScorchNoise==6 && artwork::FilterPad==4 && artwork::Side==128 &&
                  artwork::Across==4 && artwork::Guard==16,
                  "Keep the scorch noise tile in sync with Shaders.h");
    const bool markVertex=kind>=MarkedLand && kind<=MarkedInstance;
    const bool markPixel=kind==MarkedLand;
    std::string vs,ps;
    if(markVertex) vs=std::string("#define SURFACE_VERTEX\n")+shader::surface;
    if(markPixel) ps=std::string("#define SURFACE_PIXEL\n")+shader::surface;
    if(markPixel || kind==Land) ps+=shader::soil;
    if(kind==Land || kind==Tuft || kind==Shadow || markPixel || kind==MarkedTuft ||
       kind==Object || kind==Billboard) ps+=shader::texture;
    if(winter) {vs="#define WINTER\n"+vs;ps="#define WINTER\n"+ps;}
    bool indexed=kind==Instance || kind==MarkedInstance || kind==Billboard;
    auto vertex=compile(f,vs+shader::common+v,true,indexed || markVertex || kind==Object);
    auto pixel=compile(f,ps+p,false,false);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader=vertex.get();
    info.fragment_shader=pixel.get();
    SDL_GPUVertexBufferDescription buffer{0,sizeof(Vertex),SDL_GPU_VERTEXINPUTRATE_VERTEX,0};
    const SDL_GPUVertexAttribute attrs[]={
        {0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,offsetof(Vertex,position)},
        {1,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,offsetof(Vertex,attrib)},
        {2,0,SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM,offsetof(Vertex,tint)},
        {3,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,offsetof(Vertex,u)}
    };
    if(!indexed) info.vertex_input_state={&buffer,1,attrs,4};
    info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode=SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.enable_depth_clip=true;
    info.depth_stencil_state.enable_depth_test=kind!=UI;
    info.depth_stencil_state.enable_depth_write=kind!=Shadow && kind!=UI && kind!=Billboard;
    info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    const auto target=f.Back_Buffer_Target();
    SDL_GPUColorTargetDescription colour{};
    colour.format=SDL_GPUTextureFormat(f.Target_Colour_Format(target));
    auto& blend=colour.blend_state;
    blend.enable_blend=kind==Shadow || kind==UI || kind==Billboard;
    blend.src_color_blendfactor=SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    blend.dst_color_blendfactor=SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend.src_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
    blend.dst_alpha_blendfactor=blend.dst_color_blendfactor;
    blend.color_blend_op=blend.alpha_blend_op=SDL_GPU_BLENDOP_ADD;
    info.target_info.color_target_descriptions=&colour;
    info.target_info.num_color_targets=1;
    info.target_info.has_depth_stencil_target=true;
    info.target_info.depth_stencil_format=SDL_GPUTextureFormat(f.Target_Depth_Format(target));
    return take(f,SDL_CreateGPUGraphicsPipeline(f.Device(),&info));
}

std::vector<Pixel> terrainAtlas(const Scene& s,int rows) {
    std::vector<Pixel> pixels(32*34*34*rows);
    // Pull border texels from the adjacent quadrant of the original
    // terrain image. Duplicating each 32px tile's own edge leaves a grid
    // of hard seams at close zoom. No extra atlas storage is needed.
    for(int n=0;n<int(s.tiles.size());++n) {
        const auto& tile=s.tiles[n];
        const int size=tile.across;
        const int q=n-tile.first;
        auto neighbor=[&](int dx,int dy) {
            if(!size) return n;
            const int x=((q/4)%(size/2)*2+(q&1)+size+dx)%size;
            const int y=((q/4)/(size/2)*2+((q>>1)&1)+size+dy)%size;
            return tile.first+4*((y/2)*(size/2)+x/2)+2*(y&1)+(x&1);
        };
        for(int y=-1;y<=32;++y) for(int x=-1;x<=32;++x) {
            const int index=((n/32)*34+y+1)*(32*34)+(n%32)*34+x+1;
            const int k=neighbor((x==32)-(x<0),(y==32)-(y<0));
            const auto texel=s.tiles[k].pixels[((y+32)%32)*32+(x+32)%32];
            if(!s.mapLight) {pixels[index]=texel;continue;}
            Vec surface=rgb(texel);
            // Fold some soil colour into the high-contrast straw painting.
            // Individual stalks now provide the fine highlights above it.
            if(s.tiles[k].kind==fp::DRY_GRASS)
                surface=surface*.57f+Vec{.177f,.134f,.116f};
            const float grey=dot(surface,Vec{.26f,.59f,.15f});
            pixels[index]=colour(product(s.light,surface*.75f+Vec{grey,grey,grey}*.25f));
        }
    }
    return pixels;
}

std::vector<Pixel> fieldAtlas() {
    using namespace art::Tufts;
    std::vector<Pixel> pixels(variants*variants*size*size);
    for(int n=variants;n<layers;++n) {
        const auto tile=bake(n);
        for(int y=0;y<size;++y) for(int x=0;x<size;++x) {
            Pixel p=tile[y*size+x];
            pixels[((n/variants)*size+y)*(variants*size)+(n%variants)*size+x]=
                (p&0xff00ff00u)|((p>>16)&255)|((p&255)<<16);
        }
    }
    return pixels;
}

} // namespace

struct Renderer::Impl : gpu::PlantBuffer {
    const Scene& scene;
    PatchJobs jobs;
    std::vector<PatchJobs::Request> missing;
    std::vector<unsigned> missingField,missingBlades;
    int width=0,height=0,rows;
    unsigned serial=0;
    uint64_t deadline=0;
    bool newTerrain=false;
    Resource<SDL_GPUSampler> sampler;
    std::array<Program,Count> programs,frost;
    bool snow=false;
    Texture terrain,atlas,bladeAtlas;
    SurfaceCache mask;
    Texture artworkAtlas,shrubAtlas;
    std::array<unsigned,artwork::Models> shrubBodies{};
    uint64_t artBytes=0;
    std::array<Geometry,artwork::Models> models;
    Buffer quadIndices;
    artwork::Frame visuals;
    Stream objects,sprites,rootShadows;
    FireVolume fire{f};
    FalloutHaze haze;
    uint64_t atlasBytes=0;
    Cache ground,field,cpu,gpu;
    Foliage cpuTier=Foliage::Base,gpuTier=Foliage::Base;
    unsigned fieldKey(unsigned id,Foliage tier) const {
        return id+unsigned(tier)*unsigned(scene.field.size());
    }
    std::vector<Pending> pending;
    std::vector<SdlNativeUniformBlock> uniforms;
    std::vector<SdlNativeDrawPacket> packets;
    Uniform u{};
    Stats leftStats;
    int x0=0,x1=0;

    void materials(std::array<Program,Count>& target,bool winter) {
        target[Land]=pipeline(f,Land,shader::ground,shader::groundPixel,winter);
        target[Tuft]=pipeline(f,Tuft,shader::field,shader::fieldPixel,winter);
        target[Blade]=pipeline(f,Blade,shader::expanded,shader::bladeFragment,winter);
        target[Instance]=pipeline(f,Instance,shader::instanced,shader::bladeFragment,winter);
        target[MarkedLand]=pipeline(f,MarkedLand,shader::ground,shader::groundPixel,winter);
        target[MarkedTuft]=pipeline(f,MarkedTuft,shader::field,shader::fieldPixel,winter);
        target[MarkedBlade]=pipeline(f,MarkedBlade,shader::expanded,shader::bladeFragment,winter);
        target[MarkedInstance]=pipeline(f,MarkedInstance,shader::instanced,shader::bladeFragment,winter);
        target[Billboard]=pipeline(f,Billboard,shader::billboard,shader::billboardPixel,winter);
        target[Object]=pipeline(f,Object,shader::object,shader::objectPixel,winter);
    }

    Impl(SdlGpuFrame& frame,const Scene& source,unsigned workers)
        :PlantBuffer(frame),scene(source),jobs(source,workers),rows(int((source.tiles.size()+31)/32)) {
        materials(programs,false);
        programs[Shadow]=pipeline(f,Shadow,shader::contact,shader::contactPixel);
        programs[UI]=pipeline(f,UI,shader::overlay,shader::overlayPixel);
        initScatter();
        SDL_GPUSamplerCreateInfo desc{};
        desc.mag_filter=desc.min_filter=SDL_GPU_FILTER_LINEAR;
        desc.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
        desc.address_mode_u=desc.address_mode_v=desc.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        desc.max_lod=6;
        sampler=take(f,SDL_CreateGPUSampler(f.Device(),&desc));
        terrain=texture(32*34,rows*34,terrainAtlas(scene,rows));
        using namespace art::Tufts;
        atlas=texture(variants*size,variants*size,fieldAtlas(),5,&atlasBytes);
        auto pixels=art::bladeAtlas();
        // Convert the game's binary-alpha ARGB to premultiplied RGBA.
        for(auto& p:pixels) p=p>>24 ? (p&0xff00ff00u)|((p>>16)&255)|((p&255)<<16) : 0;
        bladeAtlas=texture(art::atlasSide,art::atlasSide,std::move(pixels),5,&atlasBytes);
    }

    Geometry mesh(const Mesh& source,unsigned step=1) {
        Geometry result;
        if(!source.indices.empty()) {
            result.vb=copy(source.vertices,SDL_GPU_BUFFERUSAGE_VERTEX,step,result.bytes);
            result.ib=copy(source.indices,SDL_GPU_BUFFERUSAGE_INDEX,step,result.bytes);
            result.count=unsigned(source.indices.size());
        }
        return result;
    }

    void install(Resident& slot,PatchData data,bool compact,bool shadows) {
        slot.total=data.total;
        slot.shadows=shadows;
        slot.ends=std::move(data.ends);
        slot.plants=std::move(data.plants);
        slot.shade.reset();
        constexpr unsigned side=fp::BladeShade::SIZE;
        if(compact) {
            slot.contact=mesh(data.contact);
            if(!data.shadow.empty()) {
                // Only one intensity channel is used by the contact pass.
                SDL_GPUTextureCreateInfo desc{};
                desc.type=SDL_GPU_TEXTURETYPE_2D;
                desc.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
                desc.format=SDL_GPU_TEXTUREFORMAT_R8_UNORM;
                desc.width=desc.height=side;
                desc.layer_count_or_depth=desc.num_levels=1;
                slot.shade=take(f,SDL_CreateGPUTexture(f.Device(),&desc));
                uint32_t at;
                auto dst=f.Upload_Space(side*side,at);
                require(dst!=nullptr,"Contact upload");
                for(unsigned i=0;i<side*side;++i) dst[i]=uint8_t(data.shadow[i]);
                f.Queue_Texture_Upload(slot.shade.get(),0,side,side,at);
            }
        } else {
            // The game appends contacts to the slot's chunky VB and IB, after
            // the final blade prefix. Attribute only the extra capacity to contacts.
            auto& m=data.mesh;
            unsigned base=unsigned(m.vertices.size());
            auto bytes=roundUp(base,2048)*sizeof(Vertex)+roundUp(unsigned(m.indices.size()),2048)*sizeof(uint16_t);
            m.vertices.insert(m.vertices.end(),data.contact.vertices.begin(),data.contact.vertices.end());
            for(auto index:data.contact.indices) m.indices.push_back(uint16_t(index+base));
            if(m.vertices.size()>65535 || m.indices.size()>65535)
                throw std::runtime_error("Combined patch exceeds the game's 16-bit geometry limits");
            slot.geometry=mesh(m,2048);
            slot.contact.count=unsigned(data.contact.indices.size());
            slot.contact.bytes=slot.geometry.bytes-bytes;
            slot.geometry.bytes=bytes;
            if(!data.shadow.empty()) slot.shade=texture(side,side,std::move(data.shadow));
        }
    }

    SdlRecordedDraw& draw(Pipeline kind,unsigned count,SDL_GPUTexture* tex=nullptr) {
        pending.push_back({{},u});
        auto& d=pending.back().draw;
        const bool marked=mask.active && kind<=Instance;
        const auto id=marked?int(kind)+MarkedLand:int(kind);
        d.Pipeline=(snow && frost[id]?frost[id]:programs[id]).get();
        d.IndexSize=2;d.Count=count;
        d.Viewport[2]=float(width);d.Viewport[3]=float(height);d.Viewport[5]=1;
        d.Scissor[0]=x0;d.Scissor[2]=x1-x0;d.Scissor[3]=height;
        if(tex) {
            d.SamplerCount=1;
            d.Textures[0]=tex;
            d.Samplers[0]=sampler.get();
        }
        if(marked && kind==Land) {
            d.SamplerCount=2;
            d.Textures[1]=mask.texture.get();
            d.Samplers[1]=sampler.get();
        }
        if(marked) {
            d.VertexSamplerCount=1;
            d.VertexTextures[0]=mask.texture.get();
            d.VertexSamplers[0]=sampler.get();
        }
        return d;
    }

    void triangles(Pipeline kind,const Geometry& g,unsigned count,SDL_GPUTexture* tex=nullptr) {
        if(!count) return;
        auto& d=draw(kind,count,tex);
        d.VertexBuffer=g.vb.get();
        d.IndexBuffer=g.ib.get();
    }

    void effects(const Interactions& world,const View& view,Stats& stats,const Options& options) {
        const float wind=options.wind;
        const auto bytes=f.Pending_Upload_Bytes();
        const auto before=pending.size();
        const bool initial=!artworkAtlas;
        if(!artworkAtlas) {
            constexpr unsigned size=artwork::AtlasSize;
            artworkAtlas=texture(size,size,artwork::atlas(),artwork::Levels,&artBytes);
            quadIndices=copy(std::vector<uint16_t>{0,1,2,0,2,3},SDL_GPU_BUFFERUSAGE_INDEX,1,artBytes);
        }
        visuals.compose(world,view,wind,snow,options.falloutFires,
                        options.mode==Mode::Current?Foliage::Base:options.foliage);
        stats.shrubs=visuals.shrubs;stats.flowers=visuals.flowers;
        stats.ferns=visuals.ferns;stats.edgeTrees=visuals.edgeTrees;stats.scrub=visuals.scrub;
        stage(objects,visuals.objects);
        stage(sprites,visuals.quads);
        // The opaque object pass has its own use of the parameter slot.
        u.params=vector(scene.sun);
        unsigned base=0;
        for(int i=0;i<artwork::Models;++i) {
            unsigned n=unsigned(visuals.groups[i].size());
            // Keep the standard assets in warmup. The two demo meshes
            // occupy no GPU memory until a tank is actually visible.
            if((initial && i<artwork::TankHull) || (n && !models[i].count)) {
                const auto type=artwork::Model(i);
                if(artwork::isShrub(i) || i==artwork::Fern) {
                    if(!shrubAtlas)
                        shrubAtlas=texture(artwork::ShrubWidth,artwork::ShrubHeight,artwork::shrubAtlas(),
                                           artwork::Levels,&artBytes);
                    models[i]=mesh(i==artwork::Fern?artwork::fern():artwork::shrub(type,shrubBodies[i]));
                } else models[i]=mesh(artwork::model(type));
                artBytes+=models[i].bytes;
            }
            if(!n) continue;
            const bool extra=i>=artwork::Bush;
            if(extra && options.mode==Mode::Split && !options.match)
                x0=std::clamp(int(width*options.split),1,width-1);
            const bool shrub=artwork::isShrub(i),leafAtlas=shrub || i==artwork::Fern;
            u.detail.x=float(base);
            u.detail.w=leafAtlas?2.f:(i<artwork::Crawler || extra)?1.f:0.f;
            unsigned count=models[i].count;
            if(shrub) count=artwork::shrubIndices(shrubBodies[i],count,view.span);
            triangles(Object,models[i],count,leafAtlas?shrubAtlas.get():artworkAtlas.get());
            auto& d=pending.back().draw;
            d.InstanceCount=n;d.VertexStorageCount=1;
            d.VertexStorageBuffers[0]=objects.buffer.get();
            base+=n;
        }
        auto quads=[&](Stream& stream,unsigned count) {
            if(!count) return;
            auto& d=draw(Billboard,6,artworkAtlas.get());
            d.IndexBuffer=quadIndices.get();d.InstanceCount=count;
            d.VertexStorageCount=1;
            d.VertexStorageBuffers[0]=stream.buffer.get();
            stats.sprites+=count;
        };
        // The same scissor as the extra plants keeps their shadows off
        // the original side of an unmatched split comparison.
        if(options.contacts) {
            stage(rootShadows,visuals.rootShadows);
            quads(rootShadows,unsigned(visuals.rootShadows.size()));
        }
        x0=0;
        stats.visibleTrees=visuals.visible;
        stats.falling=visuals.fallen;
        quads(sprites,unsigned(visuals.quads.size()));
        stats.effectDraws=unsigned(pending.size()-before);
        if(world.fallout.active(world.tick)) {
            record();
            stats.effectDraws+=haze.draw(f,world,view,options.falloutHeat);
            stats.falloutLeft=world.fallout.end-world.tick;
        } else haze.retire();
        if(!visuals.emitters.empty()) {
            record();
            const auto target=f.Back_Buffer_Target();
            FireView sceneView{view.eye,view.forward,view.right,view.up,view.tanX,view.tanY,
                               0,0,unsigned(width),unsigned(height),1.0001f,1.f,
                               world.tick/float(Hertz),wind,snow && !world.contacts.empty()};
            stats.effectDraws+=fire.draw(target,target.Depth,sceneView,visuals.emitters);
        }
        // Bend the complete strike, including fire and smoke, before HUD and labels.
        stats.effectDraws+=haze.refract(view);
        stats.hazeBytes=haze.bytes();
        stats.effectBytes+=stats.hazeBytes;
        stats.groundFires=visuals.groundFires;
        stats.radiationDamage=world.totals.radiationDamage;
        stats.hotZones=world.activeContacts();
        stats.tick=world.tick;stats.spraying=world.tank.firing;
        stats.probeHp=world.tank.probeHp;stats.exposed=world.tank.exposed;
        stats.contactDamage=world.totals.contactDamage;stats.scorchedTrees=world.totals.scorchedTrees;
        for(const auto& v:world.vehicles) if(v.probe) {
            Vec offset=v.position+Vec{0,0,14}-view.eye;
            float depth=dot(offset,view.forward);
            if(depth>1) {
                stats.probeX=.5f+.5f*dot(offset,view.right)/(view.tanX*depth);
                stats.probeY=.5f-.5f*dot(offset,view.up)/(view.tanY*depth);
            }
        }
        stats.fireTargetBytes=fire.targetBytes();
        stats.effectBytes+=artBytes+objects.capacity+sprites.capacity+rootShadows.capacity+fire.bufferBytes();
        stats.objectUpload+=unsigned(f.Pending_Upload_Bytes()-bytes);
    }

    void record() {
        if(pending.empty()) return;
        uniforms.resize(pending.size());
        packets.resize(pending.size());
        const auto target=f.Back_Buffer_Target();
        for(size_t i=0;i<pending.size();++i) {
            uniforms[i]={0,0,&pending[i].values,sizeof(Uniform)};
            packets[i]={target,pending[i].draw,&uniforms[i],1};
        }
        require(f.Record_Native_Draw_Batch(packets.data(),unsigned(packets.size())),"Draw batch");
        pending.clear();
    }

    void instances(const Selection& selection,Stats& s) {
        stream.begin(scene.curved.size());
        for(auto id:selection.blades) {
            auto it=gpu.find(id);
            if(it==gpu.end()) continue;
            auto& slot=it->second;
            slot.last=serial;
            unsigned n=std::min(unsigned(slot.plants.size()),slot.needed(selection.level.blades));
            stream.select(id,slot.plants.data(),n,unsigned(selection.tier));
        }
        const auto target=unsigned(selection.level.blades*(selection.eligible*detail::DENSE_ROUNDS)+.5f);
        stream.finish(!deadline,s.waiting ? target : 0);
        auto update=updatePlants();
        s.edits=update.edits;
        s.replacements=update.replacements;
        s.instanceBytes=update.instanceBytes;
        if(s.edits) s.bladeUpload+=s.instanceBytes;
        for(unsigned shape=0;shape<Shapes;++shape) {
            const auto n=stream.count(shape);
            if(!n) continue;
            const auto& group=groups[shape];
            if(!group.count) throw std::runtime_error("Invalid topology");
            u.detail.x=float(stream.base(shape));
            auto& d=draw(Instance,group.count,bladeAtlas.get());
            d.IndexBuffer=templates.get();
            d.First=group.first;
            d.InstanceCount=n;
            d.VertexStorageCount=1;
            d.VertexStorageBuffers[0]=storage.get();
            ++s.bladeDraws;
            s.triangles+=n*(group.count/3);
            s.clumps+=n;
        }
        u.detail.x=0;
    }

    void verifyInstances() {
        require(f.Flush(),"Submit verification draw");
        if(!stream.size()) return;
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        info.size=stream.span()*sizeof(Plant);
        auto read=take(f,SDL_CreateGPUTransferBuffer(f.Device(),&info));
        auto* cmd=SDL_AcquireGPUCommandBuffer(f.Device());
        require(cmd!=nullptr,"Plant readback command buffer");
        auto* copy=SDL_BeginGPUCopyPass(cmd);
        if(!copy) {
            SDL_CancelGPUCommandBuffer(cmd);
            throw std::runtime_error("Plant readback copy pass failed");
        }
        const SDL_GPUBufferRegion src{storage.get(),0,info.size};
        const SDL_GPUTransferBufferLocation dst{read.get(),0};
        SDL_DownloadFromGPUBuffer(copy,&src,&dst);
        SDL_EndGPUCopyPass(copy);
        require(SDL_SubmitGPUCommandBuffer(cmd),"Submit plant readback");
        require(SDL_WaitForGPUIdle(f.Device()),"Wait for plant readback");
        void* ptr=SDL_MapGPUTransferBuffer(f.Device(),read.get(),false);
        require(ptr!=nullptr,"Map plant readback");
        const bool valid=stream.matches(ptr,info.size);
        SDL_UnmapGPUTransferBuffer(f.Device(),read.get());
        if(!valid) throw std::runtime_error("Device instances differ from the selected plant prefixes");
    }

    void installField(Resident& slot,const PatchData& data) {
        slot.geometry=mesh(data.mesh,2048);
        slot.total=data.total;
    }

    void prepare(const Selection& selection,const Options& o,Stats& s) {
        const auto fraction=selection.level.blades;
        const bool shadows=o.contacts && u.detail.y>0;
        missingBlades.clear();
        missingField.clear();
        if(fraction>0) for(unsigned id:selection.blades) {
            const auto it=gpu.find(id);
            if(it==gpu.end() || it->second.needed(fraction)>it->second.plants.size()
                || (shadows && !it->second.shadows))
                missingBlades.push_back(id);
        }
        for(unsigned id:selection.field)
            if(!field.count(fieldKey(id,selection.tier))) missingField.push_back(id);
        const unsigned nb=unsigned(missingBlades.size()),nf=unsigned(missingField.size());
        if(!nb && !nf) return;

        // Interleave both distance-sorted lists. A big change of view must not
        // spend the whole budget on one layer while leaving the other bare.
        missing.clear();
        for(unsigned b=0,t=0;b<nb || t<nf;) {
            if(t<nf && (b==nb || t*nb<=b*nf)) missing.push_back({missingField[t++],true});
            else missing.push_back({missingBlades[b++],false});
        }
        unsigned first=0;
        const auto until=deadline ? deadline-400000 : 0; // room to stage the completed work
        // A camera cut also uploads the terrain meshes. Leave room for those
        // transfers on the first frame, then use the normal time budget.
        const unsigned limit=deadline && newTerrain ? std::min(nb+nf,2*jobs.lanes()) : nb+nf;
        do {
            const unsigned minimum=first==0 ? unsigned(nb>0)+unsigned(nf>0) : 0;
            const unsigned n=jobs.run(missing.data()+first,limit-first,fraction,shadows,until,minimum,selection.tier);
            if(!n) break;
            for(unsigned i=0;i<n;++i) {
                const auto request=missing[first++];
                if(request.field) installField(field[fieldKey(request.id,selection.tier)],jobs.take(i));
                else {
                    const auto before=f.Pending_Upload_Bytes();
                    install(gpu[request.id],jobs.take(i),true,shadows);
                    s.bladeUpload+=f.Pending_Upload_Bytes()-before;
                }
            }
        } while(first<limit && (!until || SDL_GetTicksNS()<until));
        s.bakes+=first;
        s.waiting+=nb+nf-first;
    }

    void blades(const Selection& selection,const Options& o,Stats& s) {
        const bool compact=o.mode==Mode::Instanced;
        const auto fraction=selection.level.blades;
        auto& cache=compact?gpu:cpu;
        const uint64_t start=f.Pending_Upload_Bytes();
        // CPU references also bake the contact map for faded clumps.
        if(!compact) for(auto id:selection.blades) {
            auto it=cache.find(id);
            if(it==cache.end() || (o.contacts && !it->second.shadows)) {
                if(deadline && s.bakes && SDL_GetTicksNS()>=deadline) {
                    ++s.waiting;
                    if(it==cache.end()) continue;
                } else {
                    it=cache.try_emplace(id).first;
                    install(it->second,makeGrass(scene,scene.curved[id],false,true,fraction,o.contacts,selection.tier),false,o.contacts);
                    ++s.bakes;
                }
            }
            auto& slot=it->second;
            slot.last=serial;
            unsigned n=slot.needed(fraction);
            if(!n) continue;
            unsigned count=slot.ends.at(n-1);
            triangles(Blade,slot.geometry,count,bladeAtlas.get());
            ++s.bladeDraws;
            s.clumps+=n;s.triangles+=count/3;
        }
        if(compact) instances(selection,s);
        if(o.contacts && u.detail.y>0) for(auto id:selection.blades) {
            auto it=cache.find(id);
            if(it==cache.end()) continue;
            const auto& slot=it->second;
            if(!slot.shade || !slot.needed(fraction)) continue;
            if(compact) triangles(Shadow,slot.contact,slot.contact.count,slot.shade.get());
            else {
                triangles(Shadow,slot.geometry,slot.contact.count,slot.shade.get());
                pending.back().draw.First=slot.ends.back();
            }
        }
        s.bladeUpload+=f.Pending_Upload_Bytes()-start;
    }

    // Rebuild tests can opt into the same time budget as drawChunks. Keep
    // visible patches ahead of idle residents, then evict the oldest first.
    void trim(Cache& cache,unsigned slots,uint64_t byteLimit=UINT64_MAX) {
        std::vector<std::pair<unsigned,unsigned>> idle;
        uint64_t occupied=0;
        unsigned count=0;
        auto cost=[](const Resident& r){return r.hostBytes()+r.contactBytes()+r.geometry.bytes;};
        for(auto& [id,r]:cache) {
            if(r.last==serial) {occupied+=cost(r);++count;}
            else idle.emplace_back(r.last,id);
        }
        std::sort(idle.rbegin(),idle.rend());
        for(auto [last,id]:idle) {
            auto it=cache.find(id);
            uint64_t bytes=cost(it->second);
            if(count>=slots || occupied+bytes>byteLimit) cache.erase(it);
            else {occupied+=bytes;++count;}
        }
    }

    Stats pass(const Selection& selection,const Options& o) {
        // An equal-size replacement can change every root and topology.
        // Keep CPU and GPU caches independent while the divider is active.
        const bool compact=o.mode==Mode::Instanced;
        auto& previous=compact?gpuTier:cpuTier;
        if(previous!=selection.tier) {
            (compact?gpu:cpu).clear();
            previous=selection.tier;
        }
        auto level=selection.level;
        Stats s;
        deadline=o.stream?SDL_GetTicksNS()+3000000:0;
        s.visible=unsigned(selection.blades.size());s.eligible=selection.eligible;
        s.coverage=level.blades;
        auto first=pending.size();
        u.params={o.light?.9f:0,level.spread(),int(255-level.tufts()*(144+36*level.spread()))/255.f,
                  .42f+1.04f*detail::fade((fabsf(u.forward.z)-.6f)*2.5f)+.55f*level.spread()};
        u.detail.y=detail::fade((level.blades-.2f)/.8f);
        if(o.mode==Mode::Instanced) prepare(selection,o,s);
        if(level.blades>0 && !selection.blades.empty()) blades(selection,o,s);
        unsigned fieldBakes=0;
        for(auto id:selection.field) {
            const auto key=fieldKey(id,selection.tier);
            auto it=field.find(key);
            if(it==field.end()) {
                if(o.mode==Mode::Instanced) continue; // already counted by prepare()
                if(deadline && fieldBakes && SDL_GetTicksNS()>=deadline) {++s.waiting;continue;}
                auto data=makeGrass(scene,scene.field[id],true,false,1,false,selection.tier);
                it=field.try_emplace(key).first;
                installField(it->second,data);
                ++s.bakes;++fieldBakes;
            }
            auto& slot=it->second;slot.last=serial;
            unsigned n=slot.needed(level.rounds/detail::ROUNDS);
            triangles(Tuft,slot.geometry,n*6,atlas.get());
            s.tufts+=n;
        }
        s.draws=unsigned(pending.size()-first);
        return s;
    }

    void account(Stats& s,bool compact) const {
        if(compact) {
            s.geometry=indexBytes+uint64_t(capacity)*sizeof(Plant)+scratch;
            s.scratchBytes=scratch;
            s.plantCache=stream.hostBytes()+scene.children.capacity()*sizeof(Scene::Children);
            s.workers=jobs.lanes();
        }
        for(const auto& entry:(compact?gpu:cpu)) {
            const auto& slot=entry.second;
            s.geometry+=slot.geometry.bytes;
            s.contacts+=slot.contactBytes();
            s.plantCache+=slot.hostBytes();
        }
        s.field=atlasBytes;
        for(const auto& entry:field) s.field+=entry.second.geometry.bytes;
    }

    Stats render(const Camera& camera,const Options& o,int w,int h,float time,const Interactions* world) {
        // Reuse the terrain, mask, instances and density textures. A dry run
        // pays neither for extra weather pipelines nor per-pixel branching.
        snow=o.snow;
        if(snow && !frost[Land]) {
            materials(frost,true);
            fire.prepare(f.Back_Buffer_Target(),true);
        }
        width=w;height=h;x0=0;x1=w;
        leftStats={};
        ++serial;
        const View view(camera,scene.elevation(camera.x,camera.y),float(w)/h);
        u.eye=vector(view.eye);u.right=vector(view.right*(1/view.tanX));
        u.up=vector(view.up*(1/view.tanY));u.forward=vector(view.forward);
        u.detail={0,0,float(rows),0};
        for(int k=0;k<fp::SWAY_TYPES;++k) {
            float angle=o.wind*(.07f+.13f*sinf(1.7f*time-art::Tau*k/fp::SWAY_TYPES));
            u.wind[1+k]={sinf(angle),0,cosf(angle)-1,sinf(angle)};
        }
        Options side=o;
        if(o.mode==Mode::Split) side.mode=Mode::Instanced;
        Selection visible(scene,view,side);
        if((o.mode==Mode::Expanded || (o.mode==Mode::Split && o.match)) && visible.level.blades>0) {
            // Only the unbounded CPU comparison can allocate a full 16-bit VB,
            // IB and contact map for thousands of patches. Leave headroom for
            // host and transfer copies and the batch's 32-bit upload offsets.
            constexpr uint64_t perPatch=65536*(sizeof(Vertex)+sizeof(uint16_t))
                +fp::BladeShade::SIZE*fp::BladeShade::SIZE*sizeof(Pixel);
            const int ram=SDL_GetSystemRAM();
            const uint64_t budget=uint64_t(ram>0?std::min(1024,ram/16):1024)*1024*1024;
            if(visible.blades.size()*perPatch>budget) throw ReferenceTooLarge();
        }
        f.Clear_Back_Buffer(true,true,true,0xff202c39,1,0);
        mask.active=false;
        const bool marked=world && world->surface.occupied && std::any_of(visible.ground.begin(),visible.ground.end(),
            [&](unsigned id){return SurfaceCache::touches(world->surface,scene.field[id]);});
        const unsigned maskUpload=world?mask.prepare(f,world->surface,u.marks,marked):0;
        // The terrain pass uses Params for radial ash coordinates. Only
        // actual soot from the sparse surface can reveal this material.
        u.params={};
        if(marked && world->fallout.end>0) {
            const auto& zone=world->fallout;
            const float fade=art::smooth(1.f-(world->tick-zone.end)/(32.f*Hertz));
            u.params={zone.center.x,zone.center.y,1.f/Fallout::Radius,fade};
            if(o.falloutFires && zone.active(world->tick))
                u.detail.w=zone.age(world->tick);
        }
        unsigned created=0;
        for(auto id:visible.ground) {
            auto& slot=ground[id];
            if(!slot.last) {
                slot.geometry=mesh(groundMesh(scene,scene.field[id]));
                ++created;
            }
            slot.last=serial;
            triangles(Land,slot.geometry,slot.geometry.count,terrain.get());
        }
        u.detail.w=0;
        newTerrain=created && created*2>=visible.ground.size();
        if(o.mode==Mode::Split) {
            Options other=o;
            other.mode=o.match?Mode::Expanded:Mode::Current;
            x1=std::clamp(int(w*o.split),1,w-1);
            leftStats=pass(Selection(scene,view,other),other);
            x0=x1;x1=w;
        }
        Stats stats=pass(visible,side);
        x0=0;
        stats.maskUpload=maskUpload;
        stats.effectBytes=mask.bytes();
        if(world) {
            stats.pages=world->surface.occupied;stats.burning=world->burning;
            stats.maskCacheBytes=world->surface.cacheBytes;
            stats.fires=unsigned(world->flames.size());stats.bursts=unsigned(world->bursts.size());
            stats.vehicles=unsigned(world->vehicles.size());stats.buildings=unsigned(world->buildings.size());
            effects(*world,view,stats,o);
        }
        stats.uploaded+=f.Pending_Upload_Bytes()+(stats.edits?stats.instanceBytes:0)+maskUpload;
        record();
        // Synchronous runs retain only the active view. With streaming, apply
        // the game's LRU capacities. For the compact path, count bytes instead
        // of letting the number of patches cause a visible coverage cutoff.
        trim(ground,0);
        trim(field,o.stream?detail::FIELD_SLOTS:0);
        trim(cpu,o.stream && o.mode!=Mode::Instanced?detail::DETAIL_SLOTS:0);
        trim(gpu,o.stream && side.mode==Mode::Instanced?512:0,6*1024*1024);
        if(gpu.empty() && storage) {
            storage.reset();templates.reset();changes.reset();transfer.reset();
            capacity=indexBytes=scratch=transferSize=0;
            stream=InstanceStream{};
        }
        if(o.mode==Mode::Split) account(leftStats,false);
        account(stats,side.mode==Mode::Instanced);
        return stats;
    }

    void overlay(const Mesh& data) {
        if(data.indices.empty()) return;
        auto& d=draw(UI,unsigned(data.indices.size()));
        auto stage=[&](const auto& values,uint32_t& offset){
            const auto n=uint32_t(values.size()*sizeof(values[0]));
            auto p=f.Stage(n,offset);
            require(p!=nullptr,"Overlay upload");
            std::memcpy(p,values.data(),n);
        };
        stage(data.vertices,d.VertexOffset);
        stage(data.indices,d.IndexOffset);
        record();
    }
};

Renderer::Renderer(SdlGpuFrame& f,const Scene& s,unsigned workers):impl(new Impl(f,s,workers)) {}
Renderer::~Renderer()=default;
Stats Renderer::render(const Camera& c,const Options& o,int w,int h,float t,const Interactions* world) {
    return impl->render(c,o,w,h,t,world);
}
const Stats& Renderer::left() const {return impl->leftStats;}
void Renderer::prepareFallout() {impl->haze.prepare(impl->f);}
void Renderer::prepareFire() {impl->fire.prepare(impl->f.Back_Buffer_Target());}
void Renderer::verifyInstances() {impl->verifyInstances();}
void Renderer::overlay(const Mesh& mesh) {impl->overlay(mesh);}
} // namespace veg
