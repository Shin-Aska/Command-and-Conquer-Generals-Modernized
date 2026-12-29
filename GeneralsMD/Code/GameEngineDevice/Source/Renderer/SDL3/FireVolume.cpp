#include "Vegetation/FireVolume.h"
#include "Vegetation/FireShaders.h"

namespace veg::gpu {
namespace {
Float4 vector(Vec v) {return {v.x,v.y,v.z,0};}
}

Program FireVolume::pipeline(const SdlTarget& target,Pass kind,const char* v,const char* p,bool winter,bool blue) {
    static_assert(Grid==96 && Layers==40 && NoiseSide==64 && NoiseAtlas==528,
                  "Keep density and noise layouts in sync with FireShaders.h");
    std::string defs;
    if(winter) defs+="#define WINTER\n";
    if(blue) defs+="#define BLACK_NAPALM\n";
    const bool blend=kind!=Integrate,add=kind==Deposit || kind==Intervals;
    auto vertex=compile(f,v,true,add);
    auto pixel=compile(f,defs+p,false,false);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader=vertex.get();
    info.fragment_shader=pixel.get();
    info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode=SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.enable_depth_clip=true;
    SDL_GPUColorTargetDescription colour{};
    colour.format=SDL_GPUTextureFormat(kind==Composite?f.Target_Colour_Format(target):f.Target_Format());
    auto& b=colour.blend_state;
    b.enable_blend=blend;
    b.src_color_blendfactor=b.src_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
    b.dst_color_blendfactor=b.dst_alpha_blendfactor=add?SDL_GPU_BLENDFACTOR_ONE:SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    b.color_blend_op=b.alpha_blend_op=kind==Intervals?SDL_GPU_BLENDOP_MAX:SDL_GPU_BLENDOP_ADD;
    info.target_info.color_target_descriptions=&colour;
    info.target_info.num_color_targets=1;
    info.target_info.has_depth_stencil_target=kind==Composite;
    if(kind==Composite) info.target_info.depth_stencil_format=SDL_GPUTextureFormat(f.Target_Depth_Format(target));
    return take(f,SDL_CreateGPUGraphicsPipeline(f.Device(),&info));
}

Texture FireVolume::lightTarget(unsigned w,unsigned h) {
    SDL_GPUTextureCreateInfo t{};
    t.type=SDL_GPU_TEXTURETYPE_2D;
    t.format=SDL_GPUTextureFormat(f.Target_Colour_Format(f.Back_Buffer_Target()));
    t.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
    t.width=w;t.height=h;t.layer_count_or_depth=t.num_levels=1;
    return take(f,SDL_CreateGPUTexture(f.Device(),&t));
}

void FireVolume::preparePipelines(const SdlTarget& scene,bool winter,bool blue) {
    require(f.Supports_Scene_Depth(),"Fire needs a readable scene depth buffer");
    if(!deposit[blue]) deposit[blue]=pipeline(scene,Deposit,shader::deposit,shader::depositPixel,false,blue);
    if(!spans) spans=pipeline(scene,Intervals,shader::intervals,shader::intervalsPixel);
    auto& march=integrate[winter][blue];
    if(!march) march=pipeline(scene,Integrate,shader::screen,shader::integrate,winter,blue);
    auto& finish=composites[{f.Target_Colour_Format(scene),f.Target_Depth_Format(scene)}];
    if(!finish) finish=pipeline(scene,Composite,shader::screen,shader::composite);
}

void FireVolume::prepare(const SdlTarget& scene,bool winter,bool blue) {
    preparePipelines(scene,winter,blue);
    if(volumeField) return;
    SDL_GPUSamplerCreateInfo s{};
    s.mag_filter=s.min_filter=SDL_GPU_FILTER_NEAREST;
    s.address_mode_u=s.address_mode_v=s.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    point=take(f,SDL_CreateGPUSampler(f.Device(),&s));
    s.mag_filter=s.min_filter=SDL_GPU_FILTER_LINEAR;
    sampler=take(f,SDL_CreateGPUSampler(f.Device(),&s));
    SDL_GPUTextureCreateInfo noise{};
    noise.type=SDL_GPU_TEXTURETYPE_2D;
    noise.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
    noise.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    noise.width=noise.height=NoiseAtlas;
    noise.layer_count_or_depth=noise.num_levels=1;
    volumeNoise=take(f,SDL_CreateGPUTexture(f.Device(),&noise));
    auto pixels=flowNoise();
    volumeBytes=pixels.size()*sizeof(Pixel);
    f.Queue_Texture_Upload(volumeNoise.get(),0,NoiseAtlas,NoiseAtlas,upload(pixels.data(),unsigned(volumeBytes)));
    std::vector<uint16_t> ids;
    for(unsigned layer=0;layer<Layers;++layer)
        for(int i:{0,1,2,0,2,3}) ids.push_back(uint16_t(4*layer+i));
    layerIndices=copy(ids,SDL_GPU_BUFFERUSAGE_INDEX,1,volumeBytes);
    volumeField=lightTarget(Grid,Grid*Layers);
}

// Deposit the medium and bound its projection after opaque geometry.
// Walk the resulting field to scene depth, then composite its light.
unsigned FireVolume::draw(const SdlTarget& sceneTarget,SDL_GPUTexture* sceneDepth,
                          const FireView& view,const std::vector<Emitter>& emitters) {
    if(!view.width || !view.height || emitters.empty()) return 0;
    const unsigned width=view.width,height=view.height;
    const float wind=view.wind;
    const bool blue=std::any_of(emitters.begin(),emitters.end(),[](const Emitter& e){return e.strength>=Emitter::Blue;});
    unsigned draws=0;
    Vec lo{1e8f,1e8f,1e8f},hi=lo*(-1);
    float xMin=1,xMax=-1,yMin=1,yMax=-1,nearZ=1e8f,farZ=0,maxHeight=0;
    bool hot=false;
    for(const auto& q:emitters) {
        Vec ext=q.radius;
        maxHeight=std::max(maxHeight,2*ext.z);
        if(q.strength>0) {hot=true;ext.x*=1.92f;ext.y*=1.92f;} // Warm light extends beyond the core.
        ext.x+=fabsf(q.shear)*ext.z;
        Vec a=q.center-ext,b=q.center+ext;
        lo={std::min(lo.x,a.x),std::min(lo.y,a.y),std::min(lo.z,a.z)};
        hi={std::max(hi.x,b.x),std::max(hi.y,b.y),std::max(hi.z,b.z)};
        const Vec d=q.center-view.eye;
        ext=ext+Vec{9,9,7};
        auto radius=[&](Vec axis){return fabsf(axis.x)*ext.x+fabsf(axis.y)*ext.y+fabsf(axis.z)*ext.z;};
        float middle=dot(d,view.forward),dz=radius(view.forward);
        float front=std::max(1.f,middle-dz),back=middle+dz;
        if(back<=1) continue;
        float x=dot(d,view.right),y=-dot(d,view.up),rx=radius(view.right),ry=radius(view.up);
        xMin=std::min(xMin,(x-rx)/((x<rx?front:back)*view.tanX));
        xMax=std::max(xMax,(x+rx)/((x>-rx?front:back)*view.tanX));
        yMin=std::min(yMin,(y-ry)/((y<ry?front:back)*view.tanY));
        yMax=std::max(yMax,(y+ry)/((y>-ry?front:back)*view.tanY));
        nearZ=std::min(nearZ,front);farZ=std::max(farZ,back);
    }
    if(xMin>=xMax || yMin>=yMax || xMin>=1 || xMax<=-1 || yMin>=1 || yMax<=-1) return 0;
    require(sceneDepth && sceneTarget.Colour && sceneTarget.Depth,"Missing fire target");
    prepare(sceneTarget,view.winter,blue);
    // March every third pixel at 1080p. Keep half resolution on small
    // windows and the original 800-pixel ceiling on large displays.
    const unsigned longSide=std::max(width,height);
    const unsigned lit=std::min((longSide+1)/2,std::clamp((longSide+2)/3,640u,800u));
    auto scaled=[longSide](unsigned size,unsigned limit){return (size*limit+longSide-1)/longSide;};
    const unsigned w=scaled(width,lit),h=scaled(height,lit);
    // Smoke alone needs fewer rays. Keep using the same allocation
    // when the last ember cools, including when seeking or replaying.
    const unsigned march=hot?lit:std::min(lit,std::clamp((longSide+3)/4,480u,600u));
    const unsigned raysX=scaled(width,march),raysY=scaled(height,march);
    // At gameplay zoom the wall can occupy only a few dozen pixels of
    // the light target. Focus its existing rays on that part of the view.
    // Keep an integer origin so moving the window never shifts a sample.
    const float span=.5f*std::max(std::min(xMax,1.f)-std::max(xMin,-1.f),
                                  std::min(yMax,1.f)-std::max(yMin,-1.f));
    // Leave room for the three-texel guard band at each edge. Compact
    // fires trade a little depth precision for more samples across the front.
    float zoom=1.f;
    if(view.wall && std::min(w,h)>=48 && span<.55f)
        zoom=span<.30f ? 2.f : 1.5f;
    const unsigned gridX=unsigned(raysX*zoom),gridY=unsigned(raysY*zoom);
    auto start=[](float edge,unsigned grid,unsigned size) {
        return std::clamp(int((.5f+.5f*edge)*grid)-3,0,int(grid-size));
    };
    const int left=start(xMin,gridX,raysX),top=start(yMin,gridY,raysY);
    const unsigned bw=(w+3)/4,bh=(h+3)/4;
    if(w!=lightW || h!=lightH) {
        volumeLight=lightTarget(w,h);
        volumeBounds=lightTarget(bw,bh);
        lightW=w;lightH=h;
    }
    const bool changed=stage(sources,emitters) || !valid || previousBlue!=blue;
    valid=false;
    previousBlue=blue;
    Vec size=hi-lo;
    float spacing=std::max(2.5f,std::max(size.x,size.y)/(Grid-5));
    float vertical=std::max(3.25f,size.z/(Layers-5));
    Vec mid=(hi+lo)*.5f;
    Vec origin={(floorf(mid.x/spacing)-Grid*.5f)*spacing,(floorf(mid.y/spacing)-Grid*.5f)*spacing,
                (floorf(mid.z/vertical)-Layers*.5f)*vertical};
    struct Medium { Float4 origin,cell,eye,right,up,forward,flow,depth,screen,rays; };
    Medium m{vector(origin),{spacing,spacing,vertical,hot?1.f:0.f},vector(view.eye-origin),
             vector(view.right*view.tanX),vector(view.up*view.tanY),vector(view.forward),
             {view.seconds,wind,zoom>1.f ? 2.35f : 1.80f,
              1-.76f*art::smooth((.79f-view.up.z)*1.45f)},
             {view.depthA,view.depthB,0,0},
             {float(view.x)/sceneTarget.Width,float(view.y)/sceneTarget.Height,
              float(width)/sceneTarget.Width,float(height)/sceneTarget.Height},
             {1.f/gridX,1.f/gridY,float(left),float(top)}};
    m.origin.w=view.winter?1.f:0.f;
    // Project one bounds texel onto each world axis in the vertex shader.
    m.right.w=1.f/bw;m.up.w=1.f/bh;
    m.eye.w=nearZ;m.forward.w=farZ;
    auto& finish=composites.at({f.Target_Colour_Format(sceneTarget),f.Target_Depth_Format(sceneTarget)});
    SdlTarget fieldTarget{volumeField.get(),nullptr,Grid,Grid*Layers};
    SdlTarget ranges{volumeBounds.get(),nullptr,bw,bh};
    SdlTarget light{volumeLight.get(),nullptr,w,h};
    auto preparePass=[&](Pass kind,const SdlTarget& target) {
        SdlRecordedDraw d{};
        d.Pipeline=kind==Intervals?spans.get():kind==Deposit?deposit[blue].get():
                   kind==Integrate?integrate[view.winter][blue].get():finish.get();
        d.Count=3;d.Viewport[5]=1;
        const unsigned vw=kind==Integrate?raysX:kind==Composite?width:target.Width;
        const unsigned vh=kind==Integrate?raysY:kind==Composite?height:target.Height;
        d.Viewport[2]=float(vw);d.Viewport[3]=float(vh);
        d.Scissor[2]=vw;d.Scissor[3]=vh;
        if(kind!=Composite) {
            f.Set_Target(target);
            f.Clear_Back_Buffer(true,false,false,0,1,0);
            f.Set_Target(sceneTarget);
        }
        if(kind!=Deposit) {
            const unsigned sx=kind==Integrate?gridX:vw,sy=kind==Integrate?gridY:vh;
            const int ox=kind==Integrate?left:0,oy=kind==Integrate?top:0;
            auto bound=[](float t,unsigned side,int margin){
                return std::clamp(int((.5f+.5f*t)*side)+margin,0,int(side));
            };
            d.Scissor[0]=bound(xMin,sx,-2)-ox;
            d.Scissor[1]=bound(yMin,sy,-2)-oy;
            d.Scissor[2]=bound(xMax,sx,3)-ox-d.Scissor[0];
            d.Scissor[3]=bound(yMax,sy,3)-oy-d.Scissor[1];
        }
        if(kind==Composite) {
            d.Viewport[0]=float(view.x); d.Viewport[1]=float(view.y);
            d.Scissor[0]+=view.x; d.Scissor[1]+=view.y;
        }
        return d;
    };
    // The grid transform depends solely on the sources. A paused orbit
    // reuses the density field but still tests the new camera and depth.
    if(changed) {
        auto grid=preparePass(Deposit,fieldTarget);
        grid.Count=6*std::min(Layers,1+unsigned(ceilf(maxHeight/vertical)));
        grid.IndexSize=2;grid.IndexBuffer=layerIndices.get();
        grid.InstanceCount=unsigned(emitters.size());
        grid.VertexStorageCount=1;grid.VertexStorageBuffers[0]=sources.buffer.get();
        const SdlNativeUniformBlock bounds{0,0,&m,sizeof(Float4)*2};
        require(f.Record_Native_Draw(fieldTarget,grid,&bounds,1),"Deposit fire");
        ++draws;
    }
    auto intervals=preparePass(Intervals,ranges);
    intervals.Count=6;intervals.IndexSize=2;intervals.IndexBuffer=layerIndices.get();
    intervals.InstanceCount=unsigned(emitters.size());
    intervals.VertexStorageCount=1;intervals.VertexStorageBuffers[0]=sources.buffer.get();
    const SdlNativeUniformBlock rayBox{0,0,&m,sizeof(m)};
    require(f.Record_Native_Draw(ranges,intervals,&rayBox,1),"Fire intervals");
    auto lightDraw=preparePass(Integrate,light);
    lightDraw.SamplerCount=4;
    lightDraw.Textures[0]=volumeField.get();lightDraw.Samplers[0]=sampler.get();
    lightDraw.Textures[1]=volumeNoise.get();lightDraw.Samplers[1]=sampler.get();
    lightDraw.Textures[2]=sceneDepth;lightDraw.Samplers[2]=point.get();
    lightDraw.Textures[3]=volumeBounds.get();lightDraw.Samplers[3]=point.get();
    const SdlNativeUniformBlock params{1,0,&m,sizeof(m)};
    require(f.Record_Native_Draw(light,lightDraw,&params,1),"Integrate fire");
    auto composite=preparePass(Composite,sceneTarget);
    composite.SamplerCount=1;
    composite.Textures[0]=volumeLight.get();composite.Samplers[0]=sampler.get();
    const Float4 crop[]={{float(gridX)/w,float(gridY)/h,(raysX-.5f)/w,(raysY-.5f)/h},
                         {float(left)/w,float(top)/h,0,0}};
    const SdlNativeUniformBlock region{1,0,&crop,sizeof(crop)};
    require(f.Record_Native_Draw(sceneTarget,composite,&region,1),"Composite fire");
    valid=true;
    return draws+3;
}

} // namespace veg::gpu
