// World vegetation uses the active scene target, its real raster viewport and
// the game's shroud. No overlay state or logic objects cross this boundary.
#include "Vegetation/VegetationDraw.h"
#include "Vegetation/VegetationCover.h"
#include "Vegetation/VegetationShaders.h"
#include "Vegetation/FireVolume.h"
#include "SdlPipelineCache.h"
#include "PosixDevice9.h"
#include "SdlResourceMirror.h"
#include "Platform/HazardCloud.h"
#include "Platform/GrassFieldShader.h"
#include "Platform/FloodFoliageShader.h"
#include <cstdio>
#include <cstdlib>

namespace veg {
using namespace gpu;
namespace {
enum Layer { MarksLayer, Blades, Crops, Tufts, GroundTint, DistantTufts, FadingTufts, Cover, Layers };
struct Material {
    Resource<SDL_GPUShader> vertex,pixel;
};
struct Uniform {
    float clip[16];
    Float4 params,detail;
    float wind[fp::SWAY_TYPES+1][4];
    Float4 marks,fog,lightDir[SceneGrass::LightCount],diffuse[SceneGrass::LightCount],ambient;
    Float4 bends[2],bendSizes,breeze,floodRows[2];
};
static_assert(sizeof(Uniform)==32*16);
static_assert(sizeof(MarkVertex)==16 && MaxRadiationZones==8);


SDL_GPUTexture *sample(PosixDevice9& device,IDirect3DBaseTexture9 *texture) {
    if(!texture) return device.Get_Mirrors()->White();
    std::string error;
    auto *image=device.Get_Mirrors()->Texture(texture,error);
    device.Post_Texture(texture,image);
    require(image!=nullptr,"Vegetation texture: "+error);
    return image;
}
SdlTarget sceneTarget(PosixDevice9& device) {
    SdlTarget target{};
    std::string error;
    auto *frame=device.Get_Gpu();
    if(!device.Current_Gpu_Target(target,error) || !target.Colour || !target.Depth)
        throw std::runtime_error("Missing vegetation target: "+error);
    auto v=device.Raster_Viewport();
    require(v.Width && v.Height && v.X+v.Width<=target.Width && v.Y+v.Height<=target.Height,
            "Invalid vegetation viewport");
    require(!frame->Batch_Is_Full() || frame->Flush(),"Vegetation batch submission");
    return target;
}
bool report() {
    static const bool enabled=std::getenv("ZH_VEGETATION_REPORT")!=nullptr;
    return enabled;
}
} // namespace

class SceneRenderer : public PlantBuffer {
    std::array<Material,Layers> materials;
    Resource<SDL_GPUSampler> sampler;
    Buffer corners,vertices,indices;
    struct Prototype {
        Buffer vertices,indices;
        unsigned body=0,count=0;
        artwork::CoverDetail detail;
    };
    std::array<Prototype,2*(artwork::Fern-artwork::Bush+1)> cover;
    Texture leaves;
    Prototype& prototype(unsigned shape) {
        const auto type=artwork::coverModel(shape);
        const bool alternate=artwork::alternateForm(shape);
        auto& model=cover.at(2*(type-artwork::Bush)+alternate);
        if(!leaves) leaves=texture(artwork::ShrubWidth,artwork::ShrubHeight,artwork::shrubAtlas(),6);
        if(!model.count) {
            const Mesh mesh=type==artwork::Fern?artwork::fern(&model.detail):
                artwork::shrub(type,model.body,alternate,&model.detail);
            uint64_t bytes=0;
            model.vertices=copy(mesh.vertices,SDL_GPU_BUFFERUSAGE_VERTEX,1,bytes);
            model.indices=copy(mesh.indices,SDL_GPU_BUFFERUSAGE_INDEX,1,bytes);
            model.count=unsigned(mesh.indices.size());
            if(type==artwork::Fern) model.body=model.count;
        }
        return model;
    }
    SurfaceCache mask;
    FireVolume fire;
    SdlPipelineCache pipelines;
    uint64_t map=0,meshRevision=0,grassBatch=0,fireBatch=0;
    unsigned grassFrames=0,fireFrames=0;
    std::vector<Uniform> values;
    std::vector<SdlNativeUniformBlock> blocks;
    std::vector<SdlNativeDrawPacket> draws;
    void initGrass() {
        if(sampler) return;
        static_assert(Surface::Side==34 && Surface::Columns==16 && Surface::Cells==4);
        static_assert(art::Tufts::variants==8 && fp::SWAY_TYPES==10);
        const std::string game="#define GAME_VEGETATION\n";
        const std::string marked=game+"#define SURFACE_VERTEX\n"+shader::surface+shader::common+FloodFoliageShader;
        auto build=[&](Layer kind,const std::string& vs,const std::string& ps) {
            materials[kind].vertex=compile(f,vs,true,kind!=MarksLayer);
            materials[kind].pixel=compile(f,ps,false,false);
        };
        build(MarksLayer,game+shader::common+shader::markVertex,
              game+"#define GROUND_IMPRESSIONS\n"+shader::surface+shader::soil+shader::markFragment);
        auto field=[&](Layer layer,const std::string& defines) {
            build(layer,marked+defines+GrassFieldShader+shader::fieldInstance,defines+shader::fieldFragment);
        };
        field(Tufts,"");
        field(GroundTint,"#define FIELD_GROUND\n");
        field(DistantTufts,"#define FIELD_DISTANT\n");
        field(FadingTufts,"#define FIELD_FADING\n");
        build(Cover,marked+shader::coverVertex,shader::coverFragment);
        build(Crops,marked+"#define CROP_LEAVES\n"+shader::instanced,shader::bladeFragment);
        build(Blades,marked+shader::instanced,shader::bladeFragment);
        initScatter();
        // One shared input for every topology. A real vertex layout lets the
        // scene use its usual MSAA colour and alpha-tested depth replay.
        std::vector<uint32_t> ids(55);
        for(uint32_t i=0;i<ids.size();++i) ids[i]=i;
        uint64_t bytes=0;
        corners=copy(ids,SDL_GPU_BUFFERUSAGE_VERTEX,1,bytes);
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter=info.mag_filter=SDL_GPU_FILTER_LINEAR;
        info.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
        info.address_mode_u=info.address_mode_v=info.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.max_lod=6;
        sampler=take(f,SDL_CreateGPUSampler(f.Device(),&info));
    }
    SdlRecordedDraw command(Layer layer,const SdlTarget& target,const D3DVIEWPORT9& v,bool fading=false) {
        const bool decal=layer==MarksLayer;
        SdlPipelineKey key{};
        key.VertexShader=materials[layer].vertex.get();
        key.PixelShader=materials[layer].pixel.get();
        key.Layout.AttributeCount=1;
        key.Layout.Format[0]=decal?SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4:SDL_GPU_VERTEXELEMENTFORMAT_UINT;
        key.Layout.Stride=decal?sizeof(MarkVertex):sizeof(uint32_t);
        if(layer==Cover) {
            auto& layout=key.Layout;
            layout.AttributeCount=4;
            layout.Stride=sizeof(Vertex);
            for(unsigned k=0;k<4;++k) layout.Location[k]=k;
            layout.Format[0]=layout.Format[1]=SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
            layout.Format[2]=SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
            layout.Format[3]=SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
            layout.Offset[1]=offsetof(Vertex,attrib);
            layout.Offset[2]=offsetof(Vertex,tint);
            layout.Offset[3]=offsetof(Vertex,u);
        }
        key.ColourFormat=f.Target_Colour_Format(target);
        key.DepthFormat=f.Target_Depth_Format(target);
        key.Primitive=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        key.Fill=SDL_GPU_FILLMODE_FILL;
        key.Cull=SDL_GPU_CULLMODE_NONE;
        key.WriteMask=decal?7:15;
        key.DepthTest=true;
        key.DepthWrite=!decal && layer!=GroundTint && layer!=DistantTufts;
        key.DepthCompare=SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        key.BlendEnable=!key.DepthWrite || layer==FadingTufts || fading;
        key.SourceColour=key.SourceAlpha=SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        key.DestinationColour=key.DestinationAlpha=SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        key.ColourOperation=key.AlphaOperation=SDL_GPU_BLENDOP_ADD;
        SdlRecordedDraw draw{};
        draw.Pipeline=pipelines.Pipeline(key);
        require(draw.Pipeline!=nullptr,"Create vegetation pipeline");
        if(f.Scene_Samples()) f.Prepare_Multisample_Draw(target,pipelines,key,draw);
        draw.Viewport[0]=float(v.X);draw.Viewport[1]=float(v.Y);
        draw.Viewport[2]=float(v.Width);draw.Viewport[3]=float(v.Height);
        draw.Viewport[4]=v.MinZ;draw.Viewport[5]=v.MaxZ;
        for(int i=0;i<4;++i) draw.Scissor[i]=int(draw.Viewport[i]);
        return draw;
    }
public:
    bool grassFailed=false,fireFailed=false;
    explicit SceneRenderer(SdlGpuFrame& frame):PlantBuffer(frame),fire(frame),pipelines(frame.Device()) {}
    void prewarmGrass(PosixDevice9& device,const SdlTarget& target) {
        initGrass();
        // Build the same colour, MSAA and depth keys without submitting a
        // draw or creating any marks on the battlefield.
        for(auto layer:{MarksLayer,Blades,Crops,Tufts,GroundTint,DistantTufts,FadingTufts,Cover})
            command(layer,target,device.Raster_Viewport());
        for(auto layer:{Blades,Crops,Tufts})
            command(layer,target,device.Raster_Viewport(),true);
    }
    bool grass(PosixDevice9& device,const SceneGrass& data) {
        const auto target=sceneTarget(device);
        const auto viewport=device.Raster_Viewport();
        const auto& surface=*data.surface;
        if(grassFrames && grassBatch==f.Batch()) require(f.Flush(),"Previous vegetation view");
        initGrass();
        if(map!=surface.id) {
            stream=InstanceStream{};
            meshRevision=0;
            map=surface.id;
        }
        stream.begin(data.slots);
        bool fadingBlades=false,fadingTufts=false;
        for(const auto& batch:data.batches) {
            stream.select(batch.slot,batch.plants,batch.count,batch.revision,batch.fade);
            if(batch.fade && batch.fade->solid<batch.count) {
                if(batch.plants[0].shape()==0) fadingTufts=true;
                else fadingBlades=true;
            }
        }
        stream.finish(false);
        const auto update=updatePlants();
        const bool ground=data.marks && !data.marks->indices.empty();
        Uniform u{};
        std::memcpy(u.clip,data.clip,sizeof(u.clip));
        std::memcpy(u.wind,data.wind,sizeof(u.wind));
        u.breeze={data.breeze[0],data.breeze[1],data.breeze[2],data.breeze[3]};
        u.params={data.sunlight,data.spread,data.cutoff,data.lean};
        u.fog={data.shroud[0],data.shroud[1],data.shroud[2],data.shroud[3]};
        const auto fade=fp::GrassDetail::groundBlend(data.grassSpan<0 ? data.span : data.grassSpan);
        u.ambient={data.ambient.x,data.ambient.y,data.ambient.z,fade};
        for(unsigned k=0;k<SceneGrass::LightCount;++k) {
            const auto dir=data.lightDir[k],rgb=data.diffuse[k];
            u.lightDir[k]={dir.x,dir.y,dir.z,0};
            u.diffuse[k]={rgb.x,rgb.y,rgb.z,0};
        }
        u.detail.y=float(surface.width);
        const auto& bends=surface.bends;
        const auto pixels=mask.prepare(f,surface,u.marks,ground || !surface.wilt.empty() || bends.active());
        if(mask.active && !surface.wilt.empty()) u.lightDir[0].w=float(mask.wiltRow);
        if(mask.active && bends.active()) {
            u.detail.z=data.bendMix;
            for(unsigned i=0;i<2;++i) {
                const auto& map=bends.maps[i];
                if(!map.pixels.empty())
                    u.bends[i==bends.current?1:0]={map.x,map.y,1.f/map.step,float(mask.bendRows[i])};
            }
            u.bendSizes={float(bends.prior().width),float(bends.prior().height),
                         float(bends.latest().width),float(bends.latest().height)};
        }
        values.clear();blocks.clear();draws.clear();
        auto append=[&](SdlRecordedDraw draw) {
            values.push_back(u);
            draws.push_back({target,draw,nullptr,1});
        };
        if(ground && mask.active) {
            if(meshRevision!=data.marks->revision) {
                uint64_t bytes=0;
                vertices=copy(data.marks->vertices,SDL_GPU_BUFFERUSAGE_VERTEX,1,bytes);
                indices=copy(data.marks->indices,SDL_GPU_BUFFERUSAGE_INDEX,1,bytes);
                meshRevision=data.marks->revision;
            }
            auto draw=command(MarksLayer,target,viewport);
            draw.VertexBuffer=vertices.get();
            draw.IndexBuffer=indices.get();draw.IndexSize=4;
            draw.Count=unsigned(data.marks->indices.size());
            draw.VertexSamplerCount=1;
            draw.VertexTextures[0]=sample(device,data.fog);draw.VertexSamplers[0]=sampler.get();
            draw.SamplerCount=1;draw.Textures[0]=mask.texture.get();draw.Samplers[0]=sampler.get();
            append(draw);
        }
        unsigned bushes=0;
        if(stream.size()) {
            auto *shroud=sample(device,data.fog);
            auto *flood=sample(device,data.flood);
            if(data.flood) std::memcpy(u.floodRows,data.floodRows,sizeof(u.floodRows));
            auto *stamp=mask.active?mask.texture.get():device.Get_Mirrors()->White();
            SdlRecordedDraw blades{},crops{},understory{};
            auto submit=[&](unsigned shape,SdlRecordedDraw draw) {
                draw.IndexSize=2;
                draw.InstanceCount=stream.count(shape);
                draw.VertexSamplerCount=3;
                draw.VertexTextures[0]=stamp;draw.VertexTextures[1]=shroud;draw.VertexTextures[2]=flood;
                draw.VertexSamplers[0]=draw.VertexSamplers[1]=draw.VertexSamplers[2]=sampler.get();
                draw.VertexStorageCount=1;draw.VertexStorageBuffers[0]=storage.get();
                u.detail.x=float(stream.base(shape));
                u.detail.w=shape==0 ? data.farField : shape==artwork::coverShape(artwork::Fern)?1.f:0.f;
                // Cover has no tuft lean. Reuse that uniform for the storm fade.
                u.params.w=artwork::isCover(shape)?data.storm:data.lean;
                append(draw);
            };
            auto grassMesh=[&](unsigned shape,SdlRecordedDraw draw) {
                require(groups[shape].count>0,"Invalid grass topology");
                draw.VertexBuffer=corners.get();
                draw.IndexBuffer=templates.get();
                draw.Count=groups[shape].count;draw.First=groups[shape].first;
                submit(shape,draw);
            };
            if(stream.count(0)) {
                auto *atlas=sample(device,data.tufts);
                auto field=[&](Layer layer) {
                    auto draw=command(layer,target,viewport,fadingTufts);
                    if(layer!=GroundTint) {
                        draw.SamplerCount=1;
                        draw.Textures[0]=atlas;draw.Samplers[0]=sampler.get();
                    }
                    grassMesh(0,draw);
                };
                // Draw the soft layers underneath the receding cutout. Its
                // surviving pixels still write depth through the transition.
                if(fade>0) {
                    field(GroundTint);
                    field(DistantTufts);
                }
                if(fade<1) field(fade>0?FadingTufts:Tufts);
            }
            for(unsigned shape=1;shape<Shapes;++shape) {
                if(!stream.count(shape)) continue;
                if(artwork::isCover(shape)) {
                    if(!understory.Pipeline) understory=command(Cover,target,viewport);
                    auto draw=understory;
                    auto& model=prototype(shape);
                    draw.VertexBuffer=model.vertices.get();
                    draw.IndexBuffer=model.indices.get();
                    const auto range=model.detail.select(data.span);
                    draw.First=range.first;
                    draw.Count=range.count?range.count:artwork::shrubIndices(model.body,model.count,data.span);
                    draw.SamplerCount=1;
                    draw.Textures[0]=leaves.get();draw.Samplers[0]=sampler.get();
                    bushes+=stream.count(shape);
                    submit(shape,draw);
                } else {
                    auto& draw=shape==fp::ROW_CROP ? crops : blades;
                    if(!draw.Pipeline) {
                        draw=command(shape==fp::ROW_CROP ? Crops : Blades,target,viewport,fadingBlades);
                        draw.SamplerCount=1;
                        draw.Textures[0]=sample(device,data.bladeAtlas);
                        draw.Samplers[0]=sampler.get();
                    }
                    grassMesh(shape,draw);
                }
            }
        }
        // Validate the complete batch before appending anything to the visible scene.
        const bool scars=ground && mask.active;
        blocks.resize(draws.size()+unsigned(scars));
        unsigned next=0;
        for(size_t i=0;i<draws.size();++i) {
            draws[i].Blocks=&blocks[next];
            blocks[next++]={0,0,&values[i],sizeof(Uniform)};
            // Ground marks precede every plant draw. Only their fragment
            // shader sees the small, bounded list of live heat sources.
            if(!i && scars) {
                blocks[next++]={1,0,data.zones,sizeof(data.zones)};
                draws[i].Count=2;
            }
        }
        require(f.Record_Native_Draw_Batch(draws.data(),unsigned(draws.size())),"Vegetation draw");
        grassBatch=f.Batch();
        ++grassFrames;
        if(report() && (grassFrames<=3 || grassFrames%30==0))
            std::fprintf(stderr,"Vegetation: tick=%d blades=%u tufts=%u upload=%u pages=%u mask=%u draws=%zu storage=%u"
                " tracks=%u scorches=%u blasts=%u toppled=%u singed=%u structures=%u rejected=%u shrubs=%u span=%.1f ash=%zu wilt=%d bends=%u mix=%.3f\n",
                data.tick,stream.size()-stream.count(0)-bushes,stream.count(0),update.instanceBytes,
                surface.occupied,pixels,draws.size(),capacity*unsigned(sizeof(Plant)),
                data.tracks,data.scorches,data.blasts,data.toppled,data.singed,data.structures,surface.rejected,bushes,data.span,
                surface.ash.size(),!surface.wilt.empty(),bends.active(),data.bendMix);
        return true;
    }

    bool flames(PosixDevice9& device,const HazardCloud::Camera& camera,
                const std::vector<Emitter>& sources,float seconds,float wind,bool winter,bool wall) {
        const auto target=sceneTarget(device);
        const auto v=device.Raster_Viewport();
        if(fireFrames && fireBatch==f.Batch()) require(f.Flush(),"Previous fire view");
        const float *m=camera.view,*p=camera.projection;
        if(fabsf(p[11])<.99f || p[0]<=0 || p[5]<=0 || p[14]>=0 || v.MaxZ<=v.MinZ) return false;
        const Vec right{m[0],m[4],m[8]}, up{m[1],m[5],m[9]}, axis{m[2],m[6],m[10]};
        const Vec eye=right*(-m[12])+up*(-m[13])+axis*(-m[14]);
        const float range=v.MaxZ-v.MinZ;
        const FireView view{eye,axis*p[11],right,up,1.f/p[0],1.f/p[5],v.X,v.Y,v.Width,v.Height,
                            v.MinZ+range*p[10]/p[11],-p[14]*range,seconds,wind,winter,wall};
        auto *depth=f.Scene_Depth(target);
        if(!depth) return false;
        const auto passes=fire.draw(target,depth,view,sources);
        fireBatch=f.Batch();
        ++fireFrames;
        if(report() && (fireFrames<=3 || fireFrames%30==0))
            std::fprintf(stderr,"Vegetation fire: seconds=%.3f sources=%zu passes=%u winter=%d bytes=%llu\n",
                seconds,sources.size(),passes,int(winter),(unsigned long long)(fire.targetBytes()+fire.bufferBytes()));
        return passes!=0;
    }
};

namespace {
template<class Render>
bool render(IDirect3DDevice9 *base,bool SceneRenderer::*failed,Render function) {
    if(!PosixRenderer_Has_Gpu(base)) return false;
    auto& device=*static_cast<PosixDevice9*>(base);
    try {
        if(!device.Vegetation) device.Vegetation=std::make_shared<SceneRenderer>(*device.Get_Gpu());
        auto& scene=*device.Vegetation;
        if(scene.*failed) return false;
        return function(scene,device);
    } catch(const std::exception& e) {
        if(device.Vegetation) device.Vegetation.get()->*failed=true;
        std::fprintf(stderr,"Interactive vegetation: %s. Using original rendering.\n",e.what());
        return false;
    }
}
}

bool prewarmGrass(IDirect3DDevice9 *device,bool forMaps,bool hdr) {
    if(!PosixRenderer_Has_Gpu(device)) return false;
    auto& d=*static_cast<PosixDevice9*>(device);
    if(d.Vegetation && !forMaps) return true;
    try {
        // Options can run over a live shell. Use scratch resources and the
        // next map's attachment formats without touching its scene or marks.
        auto target=forMaps?d.Get_Gpu()->Scene_Target():sceneTarget(d);
        if(hdr) target.ColourFormat=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        auto scene=std::make_shared<SceneRenderer>(*d.Get_Gpu());
        scene->prewarmGrass(d,target);
        if(forMaps && d.Get_Gpu()->Supports_Scene_Depth()) {
            // A map can start with burning trees. Do not allocate a volume
            // or upload noise until the first real fire is visible.
            FireVolume fire(*d.Get_Gpu());
            for(bool winter:{false,true})
                for(bool blue:{false,true}) fire.preparePipelines(target,winter,blue);
        }
        if(!forMaps) d.Vegetation=std::move(scene);
        return true;
    } catch(const std::exception& e) {
        // A failed preview must not disable vegetation on the real view.
        std::fprintf(stderr,"Vegetation preload: %s\n",e.what());
        return false;
    }
}
bool drawGrass(IDirect3DDevice9 *device,const SceneGrass& grass) {
    return render(device,&SceneRenderer::grassFailed,[&](SceneRenderer& renderer,PosixDevice9& d) {
        return renderer.grass(d,grass);
    });
}
bool drawFire(IDirect3DDevice9 *device,const HazardCloud::Camera& camera,
              const std::vector<Emitter>& sources,float seconds,float wind,bool winter,bool wall) {
    return render(device,&SceneRenderer::fireFailed,[&](SceneRenderer& renderer,PosixDevice9& d) {
        return renderer.flames(d,camera,sources,seconds,wind,winter,wall);
    });
}
void releaseScene(IDirect3DDevice9 *device) {
    if(!PosixRenderer_Has_Gpu(device)) return;
    auto& d=*static_cast<PosixDevice9*>(device);
    if(d.Vegetation && (!d.Get_Gpu()->Has_Pending_Work() || d.Get_Gpu()->Flush()))
        d.Vegetation.reset();
}
} // namespace veg
