#include "FalloutHaze.h"
#include "Interactions.h"
#include "Vegetation/VegetationGpu.h"
#include "Platform/HazardCloudCore.h"
#include "Platform/HazardCloudPolicy.h"

namespace veg {
namespace hc = HazardCloud;
using namespace gpu;

struct FalloutHaze::Layer final : hc::LayerCore, Upload {
    // One terrain-following cloud and heat field for the live strike.
    // Its cache does not grow with the number of ground fires.
    static constexpr unsigned Side=128;
    static constexpr unsigned W=Side*hc::CacheColumns,H=Side*hc::CacheRows;
    static constexpr auto Half=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    static constexpr auto Red=SDL_GPU_TEXTUREFORMAT_R16_FLOAT;
    static constexpr auto Height=SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    Texture terrain,density,light,cloud,background;
    unsigned sceneWidth=0,sceneHeight=0;
    unsigned width=0,height=0,draws=0;
    Resource<SDL_GPUSampler> smooth,point;
    Program fill,shade,march,blend,wave,heat;
    Vec origin{};
    hc::Uniforms u{};
    int hot[4]{};
    explicit Layer(SdlGpuFrame& frame):Upload(frame) {}

    Texture texture(unsigned w,unsigned h,SDL_GPUTextureFormat format) {
        SDL_GPUTextureCreateInfo desc{};
        desc.type=SDL_GPU_TEXTURETYPE_2D;
        desc.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
        if(format!=Height) desc.usage|=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        desc.format=format;desc.width=w;desc.height=h;
        desc.num_levels=desc.layer_count_or_depth=1;
        return take(f,SDL_CreateGPUTexture(f.Device(),&desc));
    }

    Program pipeline(hc::Pass pass,SDL_GPUTextureFormat format,bool vectors=false) {
        auto vs=compile(f,hc::vertexShader(),true,false);
        auto source=hc::pixelShader(pass,true);
        // A single source lets the compiler drop the second field and stop
        // sampling at the first opaque surface. Use the shared integration
        // and lighting, with steps proportional to the occupied ray length.
        if(pass==hc::Pass::Volume) source="#define main twoFields\n"+source+R"(
#undef main
float4 main(float4 position:SV_Position):SV_Target {
    float2 pixel=volumeFullPixel(position.xy);
    float depth=SceneDepth.SampleLevel(DepthSampler,pixel*Scene.xy,0);
    float3 origin=volumeWorldAt(pixel,0);
    float3 delta=volumeWorldAt(pixel,depth)-origin;
    float limit=max(length(delta),.001);
    float3 direction=delta/limit;
    float first,last;
    if(!volumeInterval(origin,direction,Field0,Shape0,Footprints.x,0,limit,first,last)) return 0;
    int steps=int(clamp(ceil((last-first)*max(abs(direction.z),.38)*.56),5,48));
    float3 radiance=0;
    float transmittance=1;
    float jitter=.4+.2*volumeHash(float3(floor(pixel),17));
    volumeIntegrate(origin,direction,first,last,true,false,steps,jitter,radiance,transmittance);
    return float4(radiance,1-transmittance);
}
)";
        // This camera always uses z_ndc = 1.0001 - 1 / distance.
        // Reconstruct the four depth differences directly instead of
        // multiplying the full inverse matrix at every full-size tap.
        if(pass==hc::Pass::Composite) source="#define main stockComposite\n"+source+R"(
#undef main
float4 main(float4 p:SV_Position):SV_Target {
    float2 size=round(1./Scene.xy);
    float2 grid=(p.xy-1.5)*.5;
    float2 lower=floor(grid),f=frac(grid);
    if(p.x>=size.x-.5) {lower.x=ceil(size.x*.5)-1;f.x=0;}
    if(p.y>=size.y-.5) {lower.y=ceil(size.y*.5)-1;f.y=0;}
    float z=SceneDepth.SampleLevel(DepthSampler,p.xy*Scene.xy,0);
    float range=max(.000001,1.0001-z);
    float4 total=0;
    float weight=0;
    [unroll] for(int j=0;j<2;++j) [unroll] for(int i=0;i<2;++i) {
        float2 at=clamp(lower+float2(i,j),0,ceil(size*.5)-1);
        float tap=SceneDepth.SampleLevel(DepthSampler,volumeFullPixel(at)*Scene.xy,0);
        float d=(z-tap)*.32/(range*max(.000001,1.0001-tap));
        float w=(i?f.x:1-f.x)*(j?f.y:1-f.y)*rcp(1+d*d);
        total+=CloudImage.Load(int3(at,0))*w;
        weight+=w;
    }
    return total/max(.002,weight);
}
)";
        // Compute a smooth displacement field using the shared heat volume.
        // Break up the phase across the expanding front so neighbouring
        // plumes do not all bend in the same direction at the same time.
        if(pass==hc::Pass::Heat && vectors) source="#define main stockHeat\n"+source+R"(
#undef main
float4 main(float4 p:SV_Position):SV_Target {
    float2 size=round(1./Scene.xy);
    float2 pixel=p.xy*(size/ceil(.5*size));
    float depth=SceneDepth.SampleLevel(DepthSampler,pixel*Scene.xy,0);
    float3 eye=volumeWorldAt(pixel,0),world=volumeWorldAt(pixel,depth);
    float limit=max(length(world-eye),.001);
    float3 dir=(world-eye)/limit;
    // Intersect a common plane through the hot air. Using object depth
    // for the phase would split the wave at every tree or vehicle edge.
    float2 local=eye.xy+dir.xy*((Field0.z-eye.z)/min(dir.z,-.04))-Field0.xy;
    float behind=CachePass.z-length(local);
    if(behind<=-15) return 0;
    float4 source=Source0;
    float t=source.w;
    float eddy=volumeNoise(float3(local*.043,t*.68))-.5;
    source.w=t*1.28+eddy*.91+.12*sin(dot(local,float2(.12,-.084))+t*1.9);
    // Near vertical, rays converge on the camera axis and the projected
    // wave phase becomes singular. Keep the same point in the hot layer
    // but approach parallel rays facing the camera's horizontal heading.
    float3 axis=float3(normalize(CachePass.xy),-.85);
    float steep=smoothstep(.65,.91,sqrt(saturate(1.-dot(CachePass.xy,CachePass.xy))));
    float3 waveDir=normalize(lerp(dir,normalize(axis),steep));
    float anchor=max(0.,(Field0.z+Shape0.x*1.6-eye.z)/min(-.04,dir.z));
    float3 waveEye=eye+(dir-waveDir)*anchor;
    bool inside=volumeHeatContains(world,Field0,Shape0,Footprints.x,0);
    float2 offset=volumeHeatOffset(waveEye,waveDir,limit,inside,Field0,Shape0,source,Footprints.x,0);
    float front=smoothstep(-15.,13.,behind)*(1.+.4*exp2(-.0019*behind*behind));
    offset*=Settings.y*clamp(Viewport.w/810.,.5,1.6)*front;
    if(dot(offset,offset)<.0001) return 0;
    // Smoothly approach the copy margin without flattening the wave peaks.
    offset*=rsqrt(1.+dot(offset,offset)/(CachePass.w*CachePass.w));
    // Intersect the ray with the terrain-following top and the cylindrical
    // side of the hot air. Keep entry distance in view units for FP16.
    float2 cap=eye.xy+dir.xy*max(0.,(Field0.z+Shape0.x*4.2-eye.z)/min(-.04,dir.z));
    float top=volumeGround(cap,Field0,Shape0,Footprints.x,0)+Shape0.x*5.2;
    float enter=(top-eye.z)/min(dir.z,-.001);
    float2 delta=eye.xy-Field0.xy;
    float radius=Field0.w+Footprints.x;
    float a=max(dot(dir.xy,dir.xy),.000001),b=dot(delta,dir.xy);
    float disc=b*b-a*(dot(delta,delta)-radius*radius);
    if(disc<0.) return 0;
    enter=max(enter,(-b-sqrt(disc))/a);
    if(enter>=limit) return 0;
    float viewZ=rcp(max(.0001,1.0001-depth));
    return float4(offset,1.+max(0.,enter)*(viewZ-1.)/limit,1);
}
)";
        if(pass==hc::Pass::Heat && !vectors) source="#define main stockHeat\n"+source+R"(
#undef main
float4 main(float4 p:SV_Position):SV_Target {
    float2 pixel=p.xy;
    float4 motion=CacheImage0.SampleLevel(CacheSampler0,pixel*Scene.xy,0);
    float2 offset=motion.xy;
    if(dot(offset,offset)<.0001) return 0;
    // Undo the interpolation with empty texels when recovering entry depth.
    // Check the original pixel and all four bilinear colour taps against it.
    // Shorten the bend at foreground silhouettes before falling back to zero.
    float nearest=1.0001-motion.w/max(.001,motion.z);
    if(SceneDepth.SampleLevel(DepthSampler,pixel*Scene.xy,0)<nearest) return 0;
    [loop] for(int i=0;i<3;++i) {
        float2 tap=clamp(pixel+offset,Viewport.xy,Viewport.xy+Viewport.zw-1.);
        if(all(SceneDepth.GatherRed(DepthSampler,tap*Scene.xy)>=nearest))
            return float4(HeatBackground.SampleLevel(HeatSampler,tap*Scene.xy,0).rgb,1);
        offset*=.5;
    }
    return 0;
}
)";
        auto ps=compile(f,source,false,false);
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader=vs.get();info.fragment_shader=ps.get();
        info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode=SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.enable_depth_clip=true;
        SDL_GPUColorTargetDescription color{};
        color.format=format;
        if(pass==hc::Pass::Composite || (pass==hc::Pass::Heat && !vectors)) {
            auto& b=color.blend_state;
            b.enable_blend=true;
            b.src_color_blendfactor=b.src_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
            b.dst_color_blendfactor=b.dst_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            b.color_blend_op=b.alpha_blend_op=SDL_GPU_BLENDOP_ADD;
        }
        info.target_info.color_target_descriptions=&color;
        info.target_info.num_color_targets=1;
        return take(f,SDL_CreateGPUGraphicsPipeline(f.Device(),&info));
    }

    bool initialize() override {
        SDL_GPUSamplerCreateInfo s{};
        s.address_mode_u=s.address_mode_v=s.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        s.min_filter=s.mag_filter=SDL_GPU_FILTER_NEAREST;
        point=take(f,SDL_CreateGPUSampler(f.Device(),&s));
        s.min_filter=s.mag_filter=SDL_GPU_FILTER_LINEAR;
        smooth=take(f,SDL_CreateGPUSampler(f.Device(),&s));
        fill=pipeline(hc::Pass::Density,Red);
        shade=pipeline(hc::Pass::Lighting,Half);
        march=pipeline(hc::Pass::Volume,Half);
        const auto color=SDL_GPUTextureFormat(f.Target_Colour_Format(f.Back_Buffer_Target()));
        blend=pipeline(hc::Pass::Composite,color);
        wave=pipeline(hc::Pass::Heat,Half,true);
        heat=pipeline(hc::Pass::Heat,color);
        setInteractionEnabled(false);
        return initialized=true;
    }
    void retire() {
        hot[2]=0;
        if(!terrain) return;
        terrain.reset();density.reset();light.reset();cloud.reset();background.reset();
        reset();invalidateBake();
    }
    void shutdown() override {retire();initialized=false;}
    uint64_t estimatedCacheBytes() const override {
        return (density?uint64_t(W)*H*10:0)+(cloud?uint64_t(width)*height*8:0)
              +(background?uint64_t(sceneWidth)*sceneHeight*4:0)
              +(terrain?terrainPixels.size()*sizeof(float):0);
    }

    void sample(const Interactions& world) {
        const auto& zone=world.fallout;
        const float age=zone.age(world.tick);
        const auto shape=HazardCloudPolicy::visualBuildup(1,true,age,Fallout::Duration/float(Hertz));
        const Vec p=zone.center;
        const bool changed=!terrain || p.x!=origin.x || p.y!=origin.y || p.z!=origin.z;
        if(changed || age<simulationTime) {reset();invalidateBake();}
        hc::FieldState state{};
        state.ground={p.x,p.y,p.z};
        state.height=18.61f;
        state.radius=Fallout::Radius;
        state.palette=1;
        state.fringe=139.24f; // Large radiation plume in the missile capture
        state.formation=shape.formation;
        state.release=shape.release;
        // Keep some ground contrast beneath the overlapping smoke and dust.
        state.density=.64f*shape.density*(std::min)(1.f,zone.left(world.tick)/3.f);
        setFields(&state,1);
        if(changed) {
            const float reach=state.radius+state.fringe+hc::MaximumDisplacement;
            constexpr auto side=hc::TerrainGridSide;
            std::array<float,side*side> grid;
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
                grid[y*side+x]=world.scene.elevation(p.x+reach*(2.f*x/(side-1)-1),p.y+reach*(2.f*y/(side-1)-1));
            setTerrain(0,grid.data());
            terrain=texture(side*2,side,Height);
            f.Queue_Texture_Upload(terrain.get(),0,side*2,side,upload(terrainPixels.data(),unsigned(terrainPixels.size()*sizeof(float))));
            origin=p;
        }
        // Fixed-time shots, pause and seeks must give the same curls.
        simulationTime=sourceAge[0]=age;
        peakDensity[0]=age>=6.f?1.f:shape.density;
        require(!failed,"Invalid preview radiation source");
    }

    void draw(const Program& program,const SdlTarget& output,const Texture& cache,const int* rect=nullptr) {
        const auto target=f.Back_Buffer_Target();
        SdlRecordedDraw d{};
        d.Pipeline=program.get();d.Count=3;
        d.Viewport[2]=float(output.Width);d.Viewport[3]=float(output.Height);d.Viewport[5]=1;
        d.Scissor[2]=output.Width;d.Scissor[3]=output.Height;
        if(rect) std::copy_n(rect,4,d.Scissor);
        // All declared bindings must be valid, even for the unused second
        // field. Never sample a texture that is also the current attachment.
        d.SamplerCount=7;
        for(int s=0;s<7;++s) {d.Textures[s]=terrain.get();d.Samplers[s]=point.get();}
        d.Textures[0]=target.Depth;
        if(cache) {d.Textures[3]=cache.get();d.Samplers[3]=smooth.get();}
        if(program==blend) {
            d.Textures[2]=cloud.get();d.Samplers[2]=smooth.get();
        } else if(program==heat) {
            d.Textures[5]=background.get();d.Samplers[5]=smooth.get();
        } else {
            f.Set_Target(output);f.Clear_Back_Buffer(true,false,false,0,1,0);f.Set_Target(target);
        }
        const SdlNativeUniformBlock constants{1,0,&u,sizeof(u)};
        require(f.Record_Native_Draw(output,d,&constants,1),"Draw radiation haze");
        ++draws;
    }

    bool render(const hc::Camera& cam) override {
        draws=0;
        const auto target=f.Back_Buffer_Target();
        float matrix[16];
        require(buildUniforms(cam,target.Width,target.Height,u,matrix),"Invalid preview radiation camera");
        hot[2]=0;
        if(u.Settings[1]>0) heatScissor(matrix,cam,target.Width,target.Height,hot);
        if(!isHeatEnabled()) background.reset();
        int low[4],full[4];
        volumeScissors(matrix,cam,target.Width,target.Height,low,full);
        const bool visible=low[2]>0 && low[3]>0 && full[2]>0 && full[3]>0;
        if(!visible && (hot[2]<=0 || hot[3]<=0)) return false;
        if(!cloud || width!=(cam.width+1)/2 || height!=(cam.height+1)/2) {
            width=(cam.width+1)/2;height=(cam.height+1)/2;
            cloud=texture(width,height,Half);
        }
        if(!visible) return false;
        if(!density) {
            density=texture(W,H,Red);
            light=texture(W,H,Half);
        }
        u.Cache0[0]=u.Cache0[1]=Side;
        u.Cache0[2]=hc::CacheSlices;u.Cache0[3]=hc::CacheColumns;
        if(takeBake(u)) {
            draw(fill,{density.get(),nullptr,W,H,0,Red},{});
            draw(shade,{light.get(),nullptr,W,H,0,Half},density);
        }
        draw(march,{cloud.get(),nullptr,width,height,0,Half},light,low);
        // The depth-aware upsampler reads the original scene depth. It
        // cannot also be the depth attachment of the destination pass.
        SdlTarget composite=target;
        composite.Depth=nullptr;
        draw(blend,composite,light,full);
        return true;
    }

    unsigned refract(const View& view) {
        if(hot[2]<=0 || hot[3]<=0) return 0;
        auto target=f.Back_Buffer_Target();
        if(!background || sceneWidth!=target.Width || sceneHeight!=target.Height) {
            sceneWidth=target.Width;sceneHeight=target.Height;
            background=texture(sceneWidth,sceneHeight,SDL_GPUTextureFormat(f.Target_Colour_Format(target)));
        }
        // Reuse the half-size cloud target once its colour has been composited.
        // Pad the scene copy for the maximum displacement and a bilinear tap.
        constexpr int maxBend=8,pad=maxBend+1;
        int32_t copy[4],low[4];
        for(int i=0;i<2;++i) {
            const int end=(std::min)(int(i?sceneHeight:sceneWidth),hot[i]+hot[i+2]+pad);
            copy[i]=(std::max)(0,hot[i]-pad);
            copy[i+2]=end-copy[i];
            low[i]=copy[i]/2;
            low[i+2]=(end+1)/2-low[i];
        }
        // The blast heats the air ahead of the slower dust buildup. Only the
        // heat passes see this timing and the repurposed cache constants.
        const float age=simulationTime;
        const float remaining=Fallout::Duration/float(Hertz)-age;
        u.CachePass[0]=view.forward.x;u.CachePass[1]=view.forward.y;
        u.CachePass[2]=Fallout::PressureRadius*(age*Hertz/WaveTicks);
        u.CachePass[3]=maxBend;
        u.Shape0[1]=(std::min)(1.f,remaining/3.f);
        u.Source0[0]=(std::max)(0.f,1.f-age/6.f);
        u.Settings[1]*=.84f*(std::min)(1.f,380.f/view.span);
        draw(wave,{cloud.get(),nullptr,width,height,0,Half},{},low);
        f.Record_Blit(target.Colour,copy,background.get(),copy,false);
        target.Depth=nullptr;
        draw(heat,target,cloud,hot);
        hot[2]=0;
        return 2;
    }
};

FalloutHaze::FalloutHaze()=default;
FalloutHaze::~FalloutHaze()=default;
void FalloutHaze::prepare(SdlGpuFrame& f) {
    if(layer) return;
    layer=std::make_unique<Layer>(f);
    require(layer->initialize(),"Initialize preview haze");
}
unsigned FalloutHaze::draw(SdlGpuFrame& f,const Interactions& world,const View& v,bool heat) {
    if(!world.fallout.active(world.tick)) return 0;
    prepare(f);
    const auto target=f.Back_Buffer_Target();
    // Row-vector form of the preview's project() for the game's depth reconstruction.
    const auto r=v.right,u=v.up,d=v.forward;
    const hc::Camera camera{
        {r.x,u.x,d.x,0,r.y,u.y,d.y,0,r.z,u.z,d.z,0,-dot(r,v.eye),-dot(u,v.eye),-dot(d,v.eye),1},
        {1/v.tanX,0,0,0,0,1/v.tanY,0,0,0,0,1.0001f,1,0,0,-1,0},
        0,0,target.Width,target.Height,0,1};
    layer->setHeatEnabled(heat);
    layer->sample(world);
    layer->render(camera);
    return layer->draws;
}
unsigned FalloutHaze::refract(const View& view) {return layer?layer->refract(view):0;}
void FalloutHaze::retire() {if(layer) layer->retire();}
uint64_t FalloutHaze::bytes() const {return layer?layer->estimatedCacheBytes():0;}
} // namespace veg
