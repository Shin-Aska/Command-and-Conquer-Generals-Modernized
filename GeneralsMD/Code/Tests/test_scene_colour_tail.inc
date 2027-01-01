#if defined(__linux__)
#include "SdlSceneCapture.h"
#include <limits>
static uint64_t submits=0,copies=0;static bool refuseAcquire=false,refuseCopy=false,refuseSubmit=false;
extern "C" SDL_GPUCommandBuffer *__real_SDL_AcquireGPUCommandBuffer(SDL_GPUDevice *);
extern "C" SDL_GPUCommandBuffer *__wrap_SDL_AcquireGPUCommandBuffer(SDL_GPUDevice *d) {if(refuseAcquire){refuseAcquire=false;SDL_SetError("ordered colour acquire refusal");return nullptr;}return __real_SDL_AcquireGPUCommandBuffer(d);}
extern "C" SDL_GPUCopyPass *__real_SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer *);
extern "C" SDL_GPUCopyPass *__wrap_SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer *c) {if(refuseCopy){refuseCopy=false;SDL_SetError("ordered colour copy refusal");return nullptr;}return __real_SDL_BeginGPUCopyPass(c);}
extern "C" SDL_GPUFence *__real_SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_GPUCommandBuffer *);
extern "C" SDL_GPUFence *__wrap_SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_GPUCommandBuffer *c) {++submits;if(refuseSubmit){refuseSubmit=false;SDL_CancelGPUCommandBuffer(c);SDL_SetError("ordered colour submit refusal");return nullptr;}return __real_SDL_SubmitGPUCommandBufferAndAcquireFence(c);}
extern "C" void __real_SDL_CopyGPUTextureToTexture(SDL_GPUCopyPass *,const SDL_GPUTextureLocation *,const SDL_GPUTextureLocation *,Uint32,Uint32,Uint32,bool);
extern "C" void __wrap_SDL_CopyGPUTextureToTexture(SDL_GPUCopyPass *p,const SDL_GPUTextureLocation *a,const SDL_GPUTextureLocation *b,Uint32 w,Uint32 h,Uint32 d,bool cycle) {++copies;__real_SDL_CopyGPUTextureToTexture(p,a,b,w,h,d,cycle);}
static std::vector<uint8_t> raw(SdlGpuFrame *frame,SDL_GPUTexture *texture,unsigned stride) {
    CHECK(frame->Flush());std::vector<uint8_t> result(16*16*stride);
    SDL_GPUTransferBufferCreateInfo info={};info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;info.size=unsigned(result.size());
    auto *transfer=SDL_CreateGPUTransferBuffer(frame->Device(),&info);auto *cmd=SDL_AcquireGPUCommandBuffer(frame->Device());CHECK(transfer && cmd);if(!transfer||!cmd)return {};
    auto *pass=SDL_BeginGPUCopyPass(cmd);CHECK(pass);if(!pass){SDL_CancelGPUCommandBuffer(cmd);SDL_ReleaseGPUTransferBuffer(frame->Device(),transfer);return {};}
    SDL_GPUTextureRegion source={};source.texture=texture;source.w=source.h=16;source.d=1;SDL_GPUTextureTransferInfo destination={};destination.transfer_buffer=transfer;
    SDL_DownloadFromGPUTexture(pass,&source,&destination);SDL_EndGPUCopyPass(pass);auto *fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);CHECK(fence);
    if(fence){CHECK(SDL_WaitForGPUFences(frame->Device(),true,&fence,1));const void *bytes=SDL_MapGPUTransferBuffer(frame->Device(),transfer,false);CHECK(bytes);if(bytes){std::memcpy(result.data(),bytes,result.size());SDL_UnmapGPUTransferBuffer(frame->Device(),transfer);}SDL_ReleaseGPUFence(frame->Device(),fence);}
    SDL_ReleaseGPUTransferBuffer(frame->Device(),transfer);return result;
}
static std::vector<uint8_t> capture_case(bool tail,bool hdr,bool serialize,bool pending,unsigned fault=0) {
    setenv("ZH_SCENE_COLOUR_TAIL",tail?"1":"0",1);Fixture f;if(!f.create()){CHECK(false);return {};}
    f.begin(hdr);
    CHECK(f.Frame->Batch_Draw_Limit()==2048);
    f.Frame->Serialize_Submits(serialize);CHECK(f.Frame->Flush()); // isolate injected failures from fixture setup uploads
    SdlSceneCaptureCache cache(*f.Frame);SdlSceneCaptureRequest request;request.Source=f.Target;request.Frame=f.Frame->Scene_Frame();request.Generation=f.Frame->Scene_Generation();request.ViewKey=51;request.Phase=SdlSceneCapturePhase::CloakScene;request.Colour=true;
    CHECK(cache.Prepare_Colour(request));
    if(hdr) {
        std::vector<uint16_t> values(16*16*4);const uint16_t lanes[]={0x4400,0x8000,0x0001,0x7e55,0x3c00,0x3800,0x3400,0x3c00};
        for(size_t i=0;i<values.size();++i)values[i]=lanes[i%8];uint32_t offset=0;void *space=f.Frame->Upload_Space(unsigned(values.size()*2),offset);std::memcpy(space,values.data(),values.size()*2);f.Frame->Queue_Texture_Upload(f.Target.Colour,0,16,16,offset);
    } else f.clear(0xff2060a0);
    if(!pending)CHECK(f.Frame->Flush());
    const uint64_t before=submits,copyBefore=copies,failureBefore=f.Frame->Flush_Failure_Serial();SdlSceneColourCapture snapshot;
    refuseAcquire=fault==1;refuseCopy=fault==2;refuseSubmit=fault==3;
    const bool accepted=cache.Capture_Colour(request,snapshot);
    if(fault) {
        CHECK(!accepted && !snapshot.Texture);CHECK(!refuseAcquire && !refuseCopy && !refuseSubmit);
        if(fault==1) {CHECK(f.Frame->Has_Pending_Work());CHECK(f.Frame->Flush());CHECK(copies==copyBefore);} // no unconsumed tail left behind
        if(fault==2) {
            CHECK(f.Frame->Flush_Failure_Serial()==failureBefore);
            const auto scene=raw(f.Frame,f.Target.Colour,4);CHECK(scene.size()==16*16*4);
            for(size_t i=0;i+3<scene.size();i+=4)CHECK(scene[i]==0xa0 && scene[i+1]==0x60 && scene[i+2]==0x20 && scene[i+3]==0xff);
        }
        // Recover through the same owner/cache: no failed capture can publish old pixels.
        f.clear(0xff2060a0);CHECK(cache.Capture_Colour(request,snapshot));
    } else {
        CHECK(accepted && snapshot.Texture);
        CHECK(submits-before==uint64_t(tail && pending && !serialize ? 1 : pending ? 2 : 1));
        CHECK(copies==copyBefore+1);
        const uint64_t captured=submits;SdlSceneColourCapture repeated;CHECK(cache.Capture_Colour(request,repeated));CHECK(repeated.Texture==snapshot.Texture && submits==captured);
    }
    // A later source clear must not change the accepted earlier snapshot.
    f.clear(0xff10c020);auto result=raw(f.Frame,snapshot.Texture,hdr?8:4);
    if(!fault && hdr) {
        const uint16_t lanes[]={0x4400,0x8000,0x0001,0x7e55,0x3c00,0x3800,0x3400,0x3c00};
        CHECK(result.size()==16*16*8);
        for(size_t i=0;i+1<result.size();i+=2) {uint16_t value=0;std::memcpy(&value,result.data()+i,2);CHECK(value==lanes[(i/2)%8]);}
    }
    if(!fault && !hdr) for(size_t i=0;i+3<result.size();i+=4)CHECK(result[i]==0xa0 && result[i+1]==0x60 && result[i+2]==0x20 && result[i+3]==0xff);
    f.end();return result;
}
static std::vector<uint16_t> shade_case(bool tail,bool hdr,bool fog) {
    setenv("ZH_SCENE_COLOUR_TAIL",tail?"1":"0",1);Fixture f;if(!f.create()){CHECK(false);return {};}
    f.begin(hdr);f.set(D3DRS_FOGENABLE,fog);f.set(D3DRS_FOGVERTEXMODE,D3DFOG_LINEAR);
    const float start=0,end=80;uint32_t bits=0;std::memcpy(&bits,&start,4);f.set(D3DRS_FOGSTART,bits);std::memcpy(&bits,&end,4);f.set(D3DRS_FOGEND,bits);f.set(D3DRS_FOGCOLOR,0xff8090b0);
    const float plain[4]={};f.mesh(DRAW_EFFECT_NONE,plain,false,0xff604020);
    const float glass[4]={.7f,2,0.123f,CombinerShader_Pack_Stealth(20,STEALTH_FRONT_WIND,false,.6f)};
    f.mesh(DRAW_EFFECT_CLOAK,glass,true,0x80cc3388);f.Frame->Clear_Rect(2,3,5,4,true,false,false,0xff402060,1,0);f.mesh(DRAW_EFFECT_CLOAK,glass,true,0x40808020);
    auto result=hdr?f.half():std::vector<uint16_t>{};if(!hdr){const auto bytes=f.read();result.assign(bytes.begin(),bytes.end());}f.end();return result;
}
static int scene_colour_tail_gpu() {
    if(!SDL_Init(SDL_INIT_VIDEO))return 77;
    for(bool hdr:{false,true})for(bool serialized:{false,true})for(bool pending:{false,true}) {
        const auto legacy=capture_case(false,hdr,serialized,pending),tail=capture_case(true,hdr,serialized,pending);CHECK(!legacy.empty()&&legacy==tail);
    }
    for(unsigned fault:{1u,2u,3u})CHECK(capture_case(false,false,false,true,fault)==capture_case(true,false,false,true,fault));
    for(bool hdr:{false,true})for(bool fog:{false,true})CHECK(shade_case(false,hdr,fog)==shade_case(true,hdr,fog));
    unsetenv("ZH_SCENE_COLOUR_TAIL");SDL_Quit();std::printf("ordered exact colour: %u checks, %u failures; pending2-to1 submit, bytes/HDR/fog/stealth/three refusals verified\n",checks,failures);return failures?1:0;
}
#else
static int scene_colour_tail_gpu() { return 0; }
#endif
