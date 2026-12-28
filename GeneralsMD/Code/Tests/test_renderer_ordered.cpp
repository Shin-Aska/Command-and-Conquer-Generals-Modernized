#include "PreRTS.h"
#include "Common/GameMemory.h"
#include "Common/Errors.h"
#include <atomic>
#include "PosixDevice9.h"
#include "SdlGpuFrame.h"
#include "SdlConstants.h"
#include "Platform/RigidLightSnapshot.h"
#include "Platform/RigidOrderedRanges.h"
#include "Platform/RigidOrderedShader.h"
#include "Platform/SunShadow.h"
#include "Platform/RenderLighting.h"
#include "dx8wrapper.h"
#include "dx8vertexbuffer.h"
#include "dx8indexbuffer.h"
#include "ww3d.h"
#include "wwmath.h"
#include "ffprobe.h"
#include "D3DXBytecodeCapability.h"
#include "RigidOrderedEligibility.h"
#include <algorithm>
#include "ffvertex.h"
#include "sdl3shadercompile.h"
#include <SDL3/SDL.h>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cmath>
const Char *g_strFile = "data\\Generals.str";
const Char *g_csfFile = "data\\%s\\Generals.csf";
static char prefix[]="";char *gAppPrefix=prefix;RenderWindow ApplicationHWnd=nullptr;Bool ApplicationIsBorderless=FALSE;
// Linux test links --wrap=calloc. An exact Plan-sized failure runs the REAL
// linked GameMemory nothrow path, not a mock throw. Typed enum failure is
// independently injected by the allocation/indirect regression targets.
static std::atomic<size_t> allocationFailureBytes{0};
static std::atomic<unsigned> allocationFailureHits{0};
extern "C" void *__real_calloc(size_t,size_t);
extern "C" void *__wrap_calloc(size_t count,size_t size) {
    size_t requested=allocationFailureBytes.load();
    if(requested && size && count<=SIZE_MAX/size && count*size==requested &&
    allocationFailureBytes.compare_exchange_strong(requested,0)) {
        ++allocationFailureHits;
        return nullptr;
    }
    return __real_calloc(count,size);
}
static bool AllocationFailureAsked(){const char *v=std::getenv("ZH_RIGID_ORDERED_ALLOC_FAIL");
    return v&&!std::strcmp(v,"plan");}
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks; if(!(x)){++failures; std::printf("FAIL %u: %s\n",__LINE__,#x);}} while(0)
struct Vertex {float x,y,z,nx,ny,nz;
    unsigned colour;
    float u,v;};
struct Result {std::vector<unsigned char> Colour;
    std::vector<float> Depth;uint64_t MdiGroups=0,MdiSubruns=0,MdiCalls=0;};
static bool AskedMDI(){const char *v=std::getenv("ZH_RIGID_ORDERED_INDIRECT");
    return !v || std::strcmp(v,"0")!=0;}
static bool ArenaRefusal(){const char *v=std::getenv("ZH_RIGID_ORDERED_TEST_CAPS");
    return v && std::strcmp(v,"arena1")==0;}
static uint32_t ExpectedMaxDraws(SdlGpuFrame *frame){const char *v=std::getenv("ZH_RIGID_ORDERED_TEST_CAPS");
    return v && std::strcmp(v,"chunk2")==0?2:frame->Ordered_Indirect_Limits().MaxDrawCount;}
static void CheckMDI(SdlGpuFrame *frame,const Result &r,bool accepted,unsigned subruns){const auto caps=frame->Ordered_Indirect_Limits();
    const bool expected=accepted && AskedMDI() && caps.MultiDraw && caps.FirstInstance && caps.MaxDrawCount>=2 && !ArenaRefusal();
    CHECK(r.MdiGroups==(expected?1u:0u));
    CHECK(r.MdiSubruns==(expected?subruns:0u));
    CHECK(r.MdiCalls==(expected?(uint64_t(subruns)+ExpectedMaxDraws(frame)-1)/ExpectedMaxDraws(frame):0u));}
static bool EnvMode(unsigned m){return m==18 || m==22 || m==23;}
static bool AlphaMode(unsigned m){return m==19 || m==20 || m==21 || m==24 || m==25;}
static bool CanOrdered(SdlGpuFrame *frame,unsigned mode){const Sint64 locations=SDL_GetNumberProperty(SDL_GetGPUDeviceProperties(frame->Device()),RigidOrderedShader::VertexAttributesProperty,0);
    return RigidOrderedRanges::Batch() && mode!=26 && locations>=0 && RigidOrderedShader::SupportsInput(4,uint64_t(locations));}
static bool OptionalEligible(unsigned m){return EnvMode(m)?RigidOrderedRanges::StaticEnvironment():AlphaMode(m)?m==19 && RigidOrderedRanges::StandardAlpha():true;}
struct Fixture {
    static constexpr unsigned High = 65536;
    IDirect3DVertexBuffer9 *HighVertices = nullptr;
    bool Borrowed=false,ViaWrapper=false;DX8VertexBufferClass *WrapperVertices=nullptr;DX8IndexBufferClass *WrapperIndices=nullptr;
    IDirect3D9 *Api=nullptr;PosixDevice9 *Device=nullptr;SdlGpuFrame *Frame=nullptr;
    IDirect3DVertexBuffer9 *Vertices=nullptr,*DynamicVertices=nullptr,*WideVertices=nullptr;IDirect3DIndexBuffer9 *Indices=nullptr,*Indices32=nullptr;IDirect3DTexture9 *Texture=nullptr;
    ~Fixture(){if(Device){Device->SetStreamSource(0,nullptr,0,0);
            Device->SetIndices(nullptr);
            Device->SetTexture(0,nullptr);
            if(Vertices)Vertices->Release();
            if(DynamicVertices)DynamicVertices->Release();
            if(WideVertices)WideVertices->Release();
            if(HighVertices)HighVertices->Release();
            if(Indices)Indices->Release();
            if(Indices32)Indices32->Release();
            if(Texture)Texture->Release();
            if(!Borrowed)Device->Release();}if(Api)Api->Release();}
    bool Create(PosixDevice9 *borrowed=nullptr) {
        if(borrowed){Borrowed=true;Device=borrowed;Frame=Device->Get_Gpu();}
        else {
            Api=Direct3DCreate9(D3D_SDK_VERSION);IDirect3DDevice9 *raw=nullptr;
            D3DPRESENT_PARAMETERS p={};p.BackBufferWidth=p.BackBufferHeight=64;p.BackBufferFormat=D3DFMT_X8R8G8B8;
            p.Windowed=1;p.EnableAutoDepthStencil=1;p.AutoDepthStencilFormat=D3DFMT_D24S8;
            if(!Api || Api->CreateDevice(0,D3DDEVTYPE_HAL,nullptr,0,&p,&raw)!=D3D_OK)return false;
            Device=static_cast<PosixDevice9 *>(raw);
            if(Device->Create_Gpu_Frame(true)!=D3D_OK)return false;Frame=Device->Get_Gpu();}
        Vertex vertices[]={
            {-.6f,-.5f,0,.3f,.1f,-1,0x70ff0000,0,1},{.6f,-.5f,0,.3f,.1f,-1,0x70ff0000,1,1},
            {-.6f,.5f,0,.3f,.1f,-1,0x70ff0000,0,0},{.6f,.5f,0,.3f,.1f,-1,0x70ff0000,1,0},
            {-.6f,-.5f,0,.3f,.1f,-1,0xb00000ff,0,1},{.6f,-.5f,0,.3f,.1f,-1,0xb00000ff,1,1},
            {-.6f,.5f,0,.3f,.1f,-1,0xb00000ff,0,0},{.6f,.5f,0,.3f,.1f,-1,0xb00000ff,1,0}};
        const float normals[4][3]={{-.6f,.4f,-.7f},{.5f,.1f,-.9f},{-.3f,-.6f,-.8f},{.7f,.5f,-.4f}};
        for(unsigned n=0;n<8;++n){vertices[n].nx=normals[n%4][0];vertices[n].ny=normals[n%4][1];vertices[n].nz=normals[n%4][2];}
        CHECK(Device->CreateVertexBuffer(sizeof(vertices),0,D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1,D3DPOOL_MANAGED,&Vertices,nullptr)==D3D_OK);
        CHECK(Device->CreateIndexBuffer(24,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&Indices,nullptr)==D3D_OK);
        void *data=nullptr;
        CHECK(Vertices && Vertices->Lock(0,0,&data,0)==D3D_OK);
        if(data)std::memcpy(data,vertices,sizeof(vertices));
        CHECK(Vertices->Unlock()==D3D_OK);
        CHECK(Device->CreateVertexBuffer(sizeof(vertices),D3DUSAGE_DYNAMIC,D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1,D3DPOOL_DEFAULT,&DynamicVertices,nullptr)==D3D_OK);
        data=nullptr;
        CHECK(DynamicVertices && DynamicVertices->Lock(0,0,&data,0)==D3D_OK);
        if(data)std::memcpy(data,vertices,sizeof(vertices));
        CHECK(DynamicVertices->Unlock()==D3D_OK);
        struct WideVertex{Vertex V;
            float U,V2;};WideVertex wide[8];
        for(unsigned n=0;n<8;++n)wide[n]={vertices[n],0,0};
        CHECK(Device->CreateVertexBuffer(sizeof(wide),0,D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX2,D3DPOOL_MANAGED,&WideVertices,nullptr)==D3D_OK);
        data=nullptr;
        CHECK(WideVertices && WideVertices->Lock(0,0,&data,0)==D3D_OK);
        if(data)std::memcpy(data,wide,sizeof(wide));
        CHECK(WideVertices->Unlock()==D3D_OK);
        const unsigned short indices[]={0,1,2,2,1,3,4,5,6,6,5,7};
        CHECK(Indices && Indices->Lock(0,0,&data,0)==D3D_OK);
        if(data)std::memcpy(data,indices,sizeof(indices));
        CHECK(Indices->Unlock()==D3D_OK);
        // Mode 15 exercises ordinary, ordered and indirect draws at offsets past
        // the 16-bit boundary. The shadow setup still uses the first four vertices.
        constexpr unsigned vertexBytes = (High + 8) * sizeof(Vertex);
        constexpr unsigned indexBytes = (High + 12) * sizeof(uint32_t);
        CHECK(Device->CreateVertexBuffer(vertexBytes,0,D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1,
            D3DPOOL_MANAGED,&HighVertices,nullptr)==D3D_OK);
        data=nullptr;
        CHECK(HighVertices->Lock(0,0,&data,0)==D3D_OK);
        if(data){
            std::memset(data,0,vertexBytes);
            std::memcpy(data,vertices,4*sizeof(Vertex));
            std::memcpy(static_cast<Vertex *>(data)+High,vertices,sizeof(vertices));
        }
        CHECK(HighVertices->Unlock()==D3D_OK);
        CHECK(Device->CreateIndexBuffer(indexBytes,0,D3DFMT_INDEX32,D3DPOOL_MANAGED,&Indices32,nullptr)==D3D_OK);
        data=nullptr;
        CHECK(Indices32->Lock(0,0,&data,0)==D3D_OK);
        if(data){
            std::memset(data,0,indexBytes);
            auto *out=static_cast<uint32_t *>(data);
            for(unsigned i=0;i<6;++i)out[i]=indices[i];
            for(unsigned i=0;i<12;++i)out[High+i]=High+indices[i];
        }
        CHECK(Indices32->Unlock()==D3D_OK);
        CHECK(Device->CreateTexture(2,2,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&Texture,nullptr)==D3D_OK);
        D3DLOCKED_RECT lock={};
        CHECK(Texture && Texture->LockRect(0,&lock,nullptr,0)==D3D_OK);
        const unsigned texels[]={0xb0ffffff,0x80b07030,0xc060c0e0,0x60309050};
        if(lock.pBits){std::memcpy(lock.pBits,texels,8);
            std::memcpy(static_cast<unsigned char*>(lock.pBits)+lock.Pitch,texels+2,8);}CHECK(Texture->UnlockRect(0)==D3D_OK);
        if(AskedMDI()){const char *required=std::getenv("ZH_RIGID_ORDERED_TEST_REQUIRE_MDI");
            if(required && !std::strcmp(required,"1")){const auto nativeCaps=Frame->Ordered_Indirect_Limits();
                CHECK(nativeCaps.MultiDraw && nativeCaps.FirstInstance && nativeCaps.MaxDrawCount>=2);
                CHECK(CanOrdered(Frame,0));}}
        if(const char *caps=std::getenv("ZH_RIGID_ORDERED_TEST_CAPS")) {
            const auto props=SDL_GetGPUDeviceProperties(Frame->Device());
            if(!std::strcmp(caps,"nomulti"))CHECK(SDL_SetBooleanProperty(props,SdlOrderedMultiDrawProperty,false));
            else if(!std::strcmp(caps,"nofirst"))CHECK(SDL_SetBooleanProperty(props,SdlOrderedFirstInstanceProperty,false));
            else if(!std::strcmp(caps,"limit1"))CHECK(SDL_SetNumberProperty(props,SdlOrderedMaxDrawProperty,1));
            else if(!std::strcmp(caps,"arena1"))Frame->Ordered_Indirect_Arena_Limit_For_Test(1);
            else if(!std::strcmp(caps,"vertex16"))CHECK(SDL_SetNumberProperty(props,RigidOrderedShader::VertexAttributesProperty,16));
            else if(!std::strcmp(caps,"chunk2"))Frame->Ordered_Indirect_Draw_Limit_For_Test(2);
            else CHECK(false);
        }
        return Vertices && Indices && Texture;
    }
    void Set(D3DRENDERSTATETYPE k,unsigned v){CHECK(Device->SetRenderState(k,v)==D3D_OK);}
    void Configure(bool reflection,unsigned mode) {
        if(ViaWrapper){DX8Wrapper::Apply_Render_State_Changes();
            DX8Wrapper::Flush_Deferred_D3D9_State();}
        CHECK(Device->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|(mode==26?D3DFVF_TEX2:D3DFVF_TEX1))==D3D_OK);
        CHECK(Device->SetStreamSource(0,mode==7?DynamicVertices:mode==26?WideVertices:mode==15?HighVertices:Vertices,0,mode==26?sizeof(Vertex)+8:sizeof(Vertex))==D3D_OK);
        CHECK(Device->SetIndices(mode==15?Indices32:Indices)==D3D_OK);
        CHECK(Device->SetTexture(0,Texture)==D3D_OK);
        CHECK(Device->SetTexture(1,nullptr)==D3D_OK);
        for(auto k:{D3DTSS_COLOROP,D3DTSS_ALPHAOP})CHECK(Device->SetTextureStageState(0,k,D3DTOP_MODULATE)==D3D_OK);
        for(auto k:{D3DTSS_COLORARG1,D3DTSS_ALPHAARG1})CHECK(Device->SetTextureStageState(0,k,D3DTA_TEXTURE)==D3D_OK);
        for(auto k:{D3DTSS_COLORARG2,D3DTSS_ALPHAARG2})CHECK(Device->SetTextureStageState(0,k,D3DTA_DIFFUSE)==D3D_OK);
        CHECK(Device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE)==D3D_OK);
        CHECK(Device->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,mode==2 ? D3DTSS_TCI_CAMERASPACENORMAL : 0)==D3D_OK);
        CHECK(Device->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,mode==2 ? D3DTTFF_COUNT2 : D3DTTFF_DISABLE)==D3D_OK);
        D3DMATRIX identity={};identity._11=identity._22=identity._33=identity._44=1;
        D3DMATRIX view=identity;
        if(mode>=12)view._41=.15f;
        if(reflection){view._22=-1;view._42=.1f;}
        D3DMATRIX projection={};projection._11=projection._22=1;projection._34=1;projection._33=100.0f/99;projection._43=-100.0f/99;
        if(reflection){projection._31=.07f;projection._32=-.03f;projection._13=.02f;} // mirrored + oblique projection preserved verbatim
        if(EnvMode(mode)){view._11=.96f;view._13=.28f;view._31=-.28f;view._33=.96f;view._41=.25f;view._42+=.07f;view._43=.35f;projection._31+=.05f;projection._32+=.03f;projection._13-=.01f;}
        CHECK(Device->SetTransform(D3DTS_VIEW,&view)==D3D_OK);
        CHECK(Device->SetTransform(D3DTS_PROJECTION,&projection)==D3D_OK);
        CHECK(Device->SetTransform(D3DTS_TEXTURE0,&identity)==D3D_OK);
        D3DVIEWPORT9 viewport={0,0,64,64,0,1};
        CHECK(Device->SetViewport(&viewport)==D3D_OK);
        Set(D3DRS_LIGHTING,1);Set(D3DRS_COLORVERTEX,1);Set(D3DRS_DIFFUSEMATERIALSOURCE,D3DMCS_COLOR1);
        Set(D3DRS_AMBIENTMATERIALSOURCE,D3DMCS_MATERIAL);Set(D3DRS_EMISSIVEMATERIALSOURCE,D3DMCS_MATERIAL);Set(D3DRS_SPECULARMATERIALSOURCE,D3DMCS_MATERIAL);
        Set(D3DRS_SPECULARENABLE,mode==1);Set(D3DRS_LOCALVIEWER,1);Set(D3DRS_AMBIENT,0x00303030);
        D3DLIGHT9 light={};light.Type=mode==1 ? D3DLIGHT_POINT : D3DLIGHT_DIRECTIONAL;light.Direction.z=1;
        light.Position.z=1;light.Range=20;light.Attenuation0=1;light.Attenuation2=.01f;
        light.Diffuse.r=.6f;light.Diffuse.g=.5f;light.Diffuse.b=.7f;light.Specular.r=light.Specular.g=light.Specular.b=.2f;
        CHECK(Device->SetLight(0,&light)==D3D_OK);
        CHECK(Device->LightEnable(0,1)==D3D_OK);
        for(unsigned n=1;n<PosixDevice9::LIGHT_COUNT;++n)CHECK(Device->LightEnable(n,0)==D3D_OK);
        D3DMATERIAL9 material={};
        material.Ambient.r=material.Ambient.g=material.Ambient.b=material.Diffuse.r=material.Diffuse.g=material.Diffuse.b=material.Diffuse.a=1;
        material.Specular.r=material.Specular.g=material.Specular.b=.3f;
        material.Power=5;
        CHECK(Device->SetMaterial(&material)==D3D_OK);
        Set(D3DRS_CULLMODE,D3DCULL_NONE);Set(D3DRS_ZENABLE,1);Set(D3DRS_ZWRITEENABLE,AlphaMode(mode)?0:1);Set(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
        Set(D3DRS_STENCILENABLE,mode==9 || mode==10 || mode==11 || mode==13);
        Set(D3DRS_TWOSIDEDSTENCILMODE,mode==11);Set(D3DRS_STENCILREF,0x28);Set(D3DRS_STENCILMASK,0xff);Set(D3DRS_STENCILWRITEMASK,0x78);
        Set(D3DRS_STENCILFUNC,D3DCMP_ALWAYS);Set(D3DRS_STENCILFAIL,D3DSTENCILOP_KEEP);Set(D3DRS_STENCILZFAIL,D3DSTENCILOP_KEEP);
        Set(D3DRS_STENCILPASS,mode==10?D3DSTENCILOP_INCRSAT:D3DSTENCILOP_REPLACE);
        Set(D3DRS_CCW_STENCILFUNC,D3DCMP_ALWAYS);Set(D3DRS_CCW_STENCILFAIL,D3DSTENCILOP_KEEP);Set(D3DRS_CCW_STENCILZFAIL,D3DSTENCILOP_KEEP);Set(D3DRS_CCW_STENCILPASS,D3DSTENCILOP_REPLACE);Set(D3DRS_CLIPPLANEENABLE,mode==17);
        if(mode==17){const float plane[4]={0,0,0,1};
            CHECK(Device->SetClipPlane(0,plane)==D3D_OK);}Set(D3DRS_ALPHATESTENABLE,mode==21);Set(D3DRS_ALPHABLENDENABLE,mode==4 || AlphaMode(mode));Set(D3DRS_SEPARATEALPHABLENDENABLE,mode==25);
        Set(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);Set(D3DRS_DESTBLEND,mode==20?D3DBLEND_ONE:D3DBLEND_INVSRCALPHA);Set(D3DRS_BLENDOP,D3DBLENDOP_ADD);Set(D3DRS_COLORWRITEENABLE,15);
        Set(D3DRS_FOGENABLE,mode==2);Set(D3DRS_FOGVERTEXMODE,D3DFOG_LINEAR);Set(D3DRS_FOGTABLEMODE,D3DFOG_NONE);
        const float fogStart=2,fogEnd=20;
        unsigned bits;
        std::memcpy(&bits,&fogStart,4);Set(D3DRS_FOGSTART,bits);
        std::memcpy(&bits,&fogEnd,4);Set(D3DRS_FOGEND,bits);Set(D3DRS_FOGCOLOR,0xff605040);
        Device->Set_Hemi_Ambient(false);
        Device->Set_Emissive(false);
        Device->Set_Team_Glow(false);
        Device->Set_Smoke_Glow(false);
        const float noEffect[4]={};
        Device->Set_Model_Effect(0,noEffect);
        Device->Set_Blast_Lights(nullptr,0);
        RenderLighting::VertexEnvironment full={};
        Device->Set_Light_Environments(full,nullptr);
        if(mode>=12) {
            const auto packet=[](const D3DLIGHT9 &v) {
                RenderLighting::VertexLight p={};p.Type=v.Type==D3DLIGHT_POINT?RenderLighting::LightType::Point:RenderLighting::LightType::Directional;
                std::memcpy(p.Diffuse,&v.Diffuse,sizeof(p.Diffuse));
                std::memcpy(p.Specular,&v.Specular,sizeof(p.Specular));
                std::memcpy(p.Ambient,&v.Ambient,sizeof(p.Ambient));
                std::memcpy(p.Position,&v.Position,sizeof(p.Position));
                std::memcpy(p.Direction,&v.Direction,sizeof(p.Direction));
                p.Range=v.Range;p.Falloff=v.Falloff;p.Attenuation[0]=v.Attenuation0;p.Attenuation[1]=v.Attenuation1;p.Attenuation[2]=v.Attenuation2;p.Theta=v.Theta;p.Phi=v.Phi;
                return p;
            };
            D3DLIGHT9 point={};point.Type=D3DLIGHT_POINT;point.Position.z=2;point.Range=20;point.Attenuation0=1;
            point.Diffuse.r=.2f;point.Diffuse.g=.3f;point.Diffuse.b=.1f;
            CHECK(Device->SetLight(1,&point)==D3D_OK);
            CHECK(Device->LightEnable(1,1)==D3D_OK);
            full.Count=2;full.Ambient=0x00303030;full.Lights[0]=packet(light);full.Lights[1]=packet(point);
            auto base=full;base.Count=1;
            Device->Set_Light_Environments(full,&base);
            CHECK(Device->Static_Lighting_Matches());
            const float blast[12]={0,0,2,20,.2f,.3f,.1f,1,0,0,0,0};
            Device->Set_Blast_Lights(blast,1);
        }
        if(EnvMode(mode)) {
            Set(D3DRS_LOCALVIEWER,mode!=22);
            const unsigned stage=mode==23?1u:0u;
            if(stage){CHECK(Device->SetTexture(1,Texture)==D3D_OK);
                CHECK(Device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_MODULATE)==D3D_OK);
                CHECK(Device->SetTextureStageState(1,D3DTSS_COLORARG1,D3DTA_TEXTURE)==D3D_OK);
                CHECK(Device->SetTextureStageState(1,D3DTSS_COLORARG2,D3DTA_CURRENT)==D3D_OK);
                CHECK(Device->SetTextureStageState(1,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1)==D3D_OK);
                CHECK(Device->SetTextureStageState(1,D3DTSS_ALPHAARG1,D3DTA_CURRENT)==D3D_OK);}
            D3DMATRIX canonical=identity;canonical._11=canonical._22=.5f;canonical._41=canonical._42=.5f;
            CHECK(Device->SetTransform(D3DTRANSFORMSTATETYPE(D3DTS_TEXTURE0+stage),&canonical)==D3D_OK);
            CHECK(Device->SetTextureStageState(stage,D3DTSS_TEXCOORDINDEX,D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR)==D3D_OK);
            CHECK(Device->SetTextureStageState(stage,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_COUNT2)==D3D_OK);
            if(ViaWrapper){EnvironmentMapperClass actualMapper(stage);actualMapper.Apply(0);
                DX8Wrapper::Flush_Deferred_D3D9_State();
                D3DMATRIX actual={};
                CHECK(Device->GetTransform(D3DTRANSFORMSTATETYPE(D3DTS_TEXTURE0+stage),&actual)==D3D_OK);
                CHECK(std::memcmp(&actual,&canonical,64)==0);}
        }
        if(mode==24)Set(D3DRS_LIGHTING,0);
        if(ViaWrapper) {
            RenderUInt32 actualClip=99;
            CHECK(Device->GetRenderState(D3DRS_CLIPPLANEENABLE,&actualClip)==D3D_OK);
            CHECK(actualClip==(mode==17?1u:0u));
            // Synchronize the real wrapper-owned immutable geometry after the
            // explicit device fixture states, leaving no deferred sampler/state.
            DX8Wrapper::Set_Vertex_Buffer(nullptr);
            DX8Wrapper::Set_Index_Buffer(nullptr,0);
            DX8Wrapper::Set_Vertex_Buffer(WrapperVertices);
            DX8Wrapper::Set_Index_Buffer(WrapperIndices,0);
            DX8Wrapper::Apply_Render_State_Changes();
            DX8Wrapper::Flush_Deferred_D3D9_State();
        }
    }
    Result Render(bool reflection,unsigned mode,bool ordinary,bool reverse=false) {
        using namespace RigidOrderedRanges;
        SuppressedForTest()=ordinary;ViewScope owner(mode==8?0:reflection?2:1);CategoryScope tier(EnvMode(mode)?Environment:AlphaMode(mode)?Alpha:Opaque);SunShadow::SceneScope scene(Device,true);Configure(reflection,mode);
        RenderPost::Settings settings;settings.Chain="off";
        Device->Begin_Post(settings);SdlTarget target={};
        std::string error;
        CHECK(Device->Current_Gpu_Target(target,error));
        const unsigned scope=mode==8?0:Device->Begin_Post_View(!reflection,1,100,reflection);
        // The active-clip refusal belongs to receiver drawing, not caster setup.
        if(mode==17)Set(D3DRS_CLIPPLANEENABLE,0);
        if(AlphaMode(mode)){Set(D3DRS_ALPHABLENDENABLE,0);Set(D3DRS_ZWRITEENABLE,1);Set(D3DRS_ALPHATESTENABLE,0);}
        if(mode>=12){CHECK(SunShadow::Begin(Device,32));
            D3DMATRIX caster={};caster._11=caster._22=caster._33=caster._44=1;caster._43=4;
            CHECK(Device->SetTransform(D3DTS_WORLD,&caster)==D3D_OK);
            CHECK(Device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,4,0,2)==D3D_OK);
            CHECK(SunShadow::End(Device));
            CHECK(SunShadow::Parameters(Device,0,.65f,0,0,0,1,0));
            CHECK(SunShadow::ReceivesView(Device));
            CHECK(Device->Static_Lighting_Matches());}
        if(mode==17)Set(D3DRS_CLIPPLANEENABLE,1);
        if(AlphaMode(mode)){Set(D3DRS_ALPHABLENDENABLE,1);Set(D3DRS_ZWRITEENABLE,0);Set(D3DRS_ALPHATESTENABLE,mode==21);}
        CHECK(Device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0xff192533,1,0)==D3D_OK);
        if(AlphaMode(mode)) {
            D3DMATRIX occluder={};occluder._11=occluder._22=occluder._33=occluder._44=1;occluder._41=-.45f;occluder._43=5;
            Set(D3DRS_ALPHABLENDENABLE,0);Set(D3DRS_ZWRITEENABLE,1);Set(D3DRS_ALPHATESTENABLE,0);
            CHECK(Device->SetTransform(D3DTS_WORLD,&occluder)==D3D_OK);
            CHECK(Device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,4,0,2)==D3D_OK);
            Set(D3DRS_ALPHABLENDENABLE,1);Set(D3DRS_ZWRITEENABLE,0);Set(D3DRS_ALPHATESTENABLE,mode==21);
        }
        Range ranges[24];
        D3DMATRIX worlds[24];
        for(unsigned n=0;n<24;++n){unsigned kind=mode==16?n%3:n%6==0 || n%6==1 || n%6==3?0:n%6==2?1:2;ranges[n]=kind==0?Range{0,0,6,0,4}:kind==1?Range{0,6,6,4,4}:Range{4,0,6,0,4};
            if(mode==15){
                ranges[n].FirstIndex+=High;
                if(kind==0)ranges[n].VertexCount+=High;
                else ranges[n].MinVertex+=High;
            }
            auto &w=worlds[n];w={};
            float angle=.05f*float(n%5),c=std::cos(angle),s=std::sin(angle);w._11=c*.7f;w._12=s*.7f;w._21=-s*.9f;w._22=c*.9f;w._33=w._44=1;w._41=(int(n%6)-2.5f)*1.3f;w._42=(int(n/6)-1.5f)*1.3f;w._43=6+.02f*n;
            if(mode==5 || mode==16){w={};w._11=w._22=w._33=w._44=1;w._43=mode==16?6.0f:6.0f+(int(n%3)-1)*.0000003f;}
            if(AlphaMode(mode)){w={};w._11=w._22=w._33=w._44=1;w._41=float(int(n%3)-1)*.04f;w._42=float(int(n%4)-1)*.025f;w._43=6.0f+(int(n%3)-1)*.0000003f;}
            if(mode==3 && n==7)w._11=w._12=0;
        }
        if(reverse)for(unsigned n=0;n<12;++n){std::swap(ranges[n],ranges[23-n]);
            std::swap(worlds[n],worlds[23-n]);}
        const auto setWorld=[&](unsigned n){if(ViaWrapper){Matrix4x4 matrix;
                std::memcpy(&matrix,&worlds[n],64);
                DX8Wrapper::Set_Transform(D3DTS_WORLD,matrix.Transpose());
                DX8Wrapper::Set_Index_Buffer_Index_Offset(ranges[n].BaseVertex);}else CHECK(Device->SetTransform(D3DTS_WORLD,&worlds[n])==D3D_OK);};
        const auto indirectBefore=Frame->Ordered_Indirect_Stats();
        bool accepted=false;
        if(!ordinary && mode!=3 && mode!=6 && (!EnvMode(mode) || StaticEnvironment())){setWorld(0);
            const auto before=Device->Draws_Recorded();
            Range attempted[24];
            std::memcpy(attempted,ranges,sizeof(ranges));
            if(mode==14)attempted[23].FirstIndex=99999;
            const unsigned allocationHitsBefore=allocationFailureHits.load();
            if(AllocationFailureAsked())allocationFailureBytes=sizeof(RigidOrderedRanges::Plan);
            accepted=ViaWrapper?DX8Wrapper::Draw_Ordered_Ranges(attempted,&worlds[0]._11,24):Draw(Device,attempted,&worlds[0]._11,24);
            allocationFailureBytes=0; // no failure may leak into ordinary replay
            if(AllocationFailureAsked() && mode!=4 && mode!=7 && mode!=8 && mode!=10 && mode!=14 && mode!=17 && OptionalEligible(mode) && CanOrdered(Frame,mode))
            CHECK(allocationFailureHits.load()==allocationHitsBefore+1);
            CHECK(Device->Draws_Recorded()==before+(accepted?24:0));
            const bool forced=Fault("prepare") || Fault("shader") || Fault("pipeline") || Fault("stage") || Fault("record") || AllocationFailureAsked();
            CHECK(accepted==(!forced && mode!=4 && mode!=7 && mode!=8 && mode!=10 && mode!=14 && mode!=17 && OptionalEligible(mode) && CanOrdered(Frame,mode)));
            if(accepted){setWorld(23);
                if(ViaWrapper)DX8Wrapper::Apply_Render_State_Changes();}
        }
        if(!accepted)for(unsigned n=0;n<24;++n){if(mode==6 && n==12)CHECK(Device->Clear(0,nullptr,D3DCLEAR_ZBUFFER,0,1,0)==D3D_OK);setWorld(n);
            if(mode==3)Set(D3DRS_TEXTUREFACTOR,n==12?0xff3060ff:0xffffffff);
            if(ViaWrapper)DX8Wrapper::Draw_Triangles(ranges[n].FirstIndex,ranges[n].IndexCount/3,ranges[n].MinVertex,ranges[n].VertexCount);else CHECK(Device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,ranges[n].BaseVertex,ranges[n].MinVertex,ranges[n].VertexCount,ranges[n].FirstIndex,ranges[n].IndexCount/3)==D3D_OK);
            if(mode==3 && n==11)CHECK(Frame->Flush());
        }
        if(mode==9 || mode==11 || mode==13){const bool saved=SuppressedForTest();
            SuppressedForTest()=true;struct TL{float x,y,z,w;
                unsigned colour;};
            const TL marker[]={{0,0,0,1,0xff00ff00},{64,0,0,1,0xff00ff00},{0,64,0,1,0xff00ff00},{0,64,0,1,0xff00ff00},{64,0,0,1,0xff00ff00},{64,64,0,1,0xff00ff00}};
            Set(D3DRS_STENCILFUNC,D3DCMP_EQUAL);Set(D3DRS_CCW_STENCILFUNC,D3DCMP_EQUAL);Set(D3DRS_STENCILPASS,D3DSTENCILOP_KEEP);Set(D3DRS_CCW_STENCILPASS,D3DSTENCILOP_KEEP);Set(D3DRS_ZENABLE,0);Set(D3DRS_ZWRITEENABLE,0);Set(D3DRS_LIGHTING,0);Set(D3DRS_FOGENABLE,0);
            CHECK(Device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE)==D3D_OK);
            CHECK(Device->SetTexture(0,nullptr)==D3D_OK);
            CHECK(Device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1)==D3D_OK);
            CHECK(Device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE)==D3D_OK);
            CHECK(Device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1)==D3D_OK);
            CHECK(Device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE)==D3D_OK);
            CHECK(Device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,marker,sizeof(TL))==D3D_OK);
            SuppressedForTest()=saved;
        }
        Result result;
        CHECK(Frame->Read_Back(target.Colour,64,64,result.Colour));
        CHECK(Frame->Read_Depth(target.Depth,64,64,result.Depth));
        if(mode==9 || mode==11 || mode==13){unsigned green=0;
            for(unsigned n=0;n+3<result.Colour.size();n+=4)if(result.Colour[n+1]>240 && result.Colour[n]<16 && result.Colour[n+2]<16)++green;
            CHECK(green>0 && green<4096);}
        if(mode!=8)Device->End_Post_View(scope);
        Device->Finish_Post(true);
        CHECK(Frame->Flush());
        const auto indirectAfter=Frame->Ordered_Indirect_Stats();result.MdiGroups=indirectAfter.Groups-indirectBefore.Groups;result.MdiSubruns=indirectAfter.EncodedSubruns-indirectBefore.EncodedSubruns;result.MdiCalls=indirectAfter.EncodedCalls-indirectBefore.EncodedCalls;
        return result;
    }
};

struct FakeVector {float X=0,Y=0,Z=0;};
struct FakeEnvironment {
    unsigned Count=1;
    bool Point=false,HasStatic=false;FakeVector Ambient,Direction,Diffuse,Position,PointAmbient,PointDiffuse;
    float Inner=2,Outer=10;FakeVector StaticAmbient;
    int Get_Light_Count() const{return Count;}const FakeVector &Get_Equivalent_Ambient()const{return Ambient;}
    const FakeVector &Get_Light_Direction(int)const{return Direction;}const FakeVector &Get_Light_Diffuse(int)const{return Diffuse;}
    bool isPointLight(int)const{return Point;}const FakeVector &getPointCenter(int)const{return Position;}
    float getPointIrad(int)const{return Inner;}float getPointOrad(int)const{return Outer;}
    const FakeVector &getPointAmbient(int)const{return PointAmbient;}const FakeVector &getPointDiffuse(int)const{return PointDiffuse;}
    bool Get_Static_Lighting(FakeEnvironment &out)const{if(!HasStatic)return false;out=*this;out.HasStatic=false;out.Ambient=StaticAmbient;
        return true;}
};
static void CheckMaterialEligibility(){
    using namespace RigidOrderedRanges;using namespace RigidOrderedEligibility;
    struct DerivedEnvironment:EnvironmentMapperClass {explicit DerivedEnvironment(unsigned stage):EnvironmentMapperClass(stage){}};
    struct CallbackEnvironment:EnvironmentMapperClass {unsigned *Calls;explicit CallbackEnvironment(unsigned *calls):EnvironmentMapperClass(0),Calls(calls){}int Mapper_ID()const override{++*Calls;
            return MAPPER_ID_ENVIRONMENT;}};
    unsigned callbacks=0;
    CallbackEnvironment custom(&callbacks);
    EnvironmentMapperClass environment(0),second(1);
    DerivedEnvironment derived(0);
    ClassicEnvironmentMapperClass classic(0);
    CHECK(!StaticMapper(&custom,0));
    CHECK(callbacks==0);
    CHECK(StaticMapper(&environment,0));
    CHECK(!StaticMapper(&environment,1));
    CHECK(StaticMapper(&second,1));
    CHECK(!StaticMapper(&derived,0));
    CHECK(!StaticMapper(&classic,0));
    VertexMaterialClass material;
    ShaderClass shader;
    shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ONE);
    shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ZERO);
    shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_ENABLE);
    shader.Set_Alpha_Test(ShaderClass::ALPHATEST_DISABLE);
    CHECK(Classify(&material,shader,false,false)==Opaque);
    material.Set_Mapper(&environment,0);
    CHECK(Classify(&material,shader,false,false)==(StaticEnvironment()?Environment:InvalidCategory));
    CHECK(Classify(&material,shader,true,false)==InvalidCategory);
    CHECK(Classify(&material,shader,false,true)==InvalidCategory);
    material.Set_Mapper(&custom,0);
    CHECK(Classify(&material,shader,false,false)==InvalidCategory);
    CHECK(callbacks==0);
    material.Set_Mapper(&derived,0);
    CHECK(Classify(&material,shader,false,false)==InvalidCategory);
    material.Set_Mapper(&classic,0);
    CHECK(Classify(&material,shader,false,false)==InvalidCategory);
    material.Set_Mapper(&second,0);
    CHECK(Classify(&material,shader,false,false)==InvalidCategory);
    material.Set_Mapper(nullptr,0);
    material.Set_Mapper(&second,1);
    CHECK(Classify(&material,shader,false,false)==(StaticEnvironment()?Environment:InvalidCategory));
    material.Set_Mapper(nullptr,1);
    shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_SRC_ALPHA);
    shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
    shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
    CHECK(Classify(&material,shader,false,false)==(StandardAlpha()?Alpha:InvalidCategory));
    material.Set_Mapper(&environment,0);
    CHECK(Classify(&material,shader,false,false)==InvalidCategory);
    material.Set_Mapper(nullptr,0);
    shader.Set_Alpha_Test(ShaderClass::ALPHATEST_ENABLE);
    CHECK(Classify(&material,shader,false,false)==InvalidCategory);
}

static void CheckLightSnapshots() {
    using namespace RigidLightSnapshot;
    FakeEnvironment scratch;
    Key first,second;
    CHECK(Capture(&scratch,first));
    scratch.Ambient.X=.25f;
    CHECK(Capture(&scratch,second));
    CHECK(!Same(first,second)); // same mutable pointer must split
    FakeEnvironment identical=scratch;
    CHECK(Capture(&identical,first));
    CHECK(Same(first,second)); // distinct equal packets may batch
    identical.HasStatic=true;
    identical.StaticAmbient.Z=.4f;
    CHECK(Capture(&identical,first));
    CHECK(!Same(first,second));
    scratch=identical;
    scratch.StaticAmbient.Z=.5f;
    CHECK(Capture(&scratch,second));
    CHECK(!Same(first,second));
    scratch=identical;
    scratch.Point=true;
    CHECK(Capture(&scratch,first));
    scratch.Position.X=3;
    CHECK(Capture(&scratch,second));
    CHECK(!Same(first,second));
    scratch.Position.X=0;
    scratch.Outer=11;
    CHECK(Capture(&scratch,second));
    CHECK(!Same(first,second));
    scratch.Count=0;
    CHECK(Capture(&scratch,first));
    scratch.Ambient.Y=.7f;
    CHECK(Capture(&scratch,second));
    CHECK(!Same(first,second));
    CHECK(!Capture<FakeEnvironment>(nullptr,first));
}

static void Compare(Fixture &f,unsigned view,unsigned mode){using namespace RigidOrderedRanges;
    const auto ordinary=f.Render(view!=0,mode,true);
    if(mode==19){const auto reversed=f.Render(view!=0,mode,true,true);
        CHECK(ordinary.Colour!=reversed.Colour);
        CHECK(ordinary.Depth==reversed.Depth);}BatchStats()={};
    const auto candidate=f.Render(view!=0,mode,false);
    CHECK(ordinary.Colour==candidate.Colour);
    CHECK(ordinary.Depth.size()==candidate.Depth.size());
    CHECK(ordinary.Depth.empty() || std::memcmp(ordinary.Depth.data(),candidate.Depth.data(),ordinary.Depth.size()*4)==0);
    bool wrote=false;
    for(float z:candidate.Depth)if(z<.999f)wrote=true;
    CHECK(wrote || mode==17);
    const auto &m=BatchStats().Frame;
    const bool forced=Fault("prepare") || Fault("shader") || Fault("pipeline") || Fault("stage") || Fault("record") || AllocationFailureAsked();
    const bool accepted=!forced && mode!=3 && mode!=4 && mode!=6 && mode!=7 && mode!=8 && mode!=10 && mode!=14 && mode!=17 && OptionalEligible(mode) && CanOrdered(f.Frame,mode);
    CHECK(m.Sources[view+1]==(accepted?24:0));
    CHECK(m.Groups[view+1]==(accepted?1:0));
    CheckMDI(f.Frame,candidate,accepted,mode==16?24:16);
    if(accepted){CHECK(m.Packets[view+1]==(candidate.MdiGroups?1u:mode==16?24u:16u));
        if(mode==16)CHECK(m.MatrixSlots[view+1]==1 && m.UniqueWorlds[view+1]==1);}
    std::printf("ordered native wrapper=%u view=%u mode=%u sources=%llu groups=%llu packets=%llu slots=%llu unique=%llu mdi=%llu encoded_calls=%llu exact colour/depth\n",f.ViaWrapper,view,mode,(unsigned long long)m.Sources[view+1],(unsigned long long)m.Groups[view+1],(unsigned long long)m.Packets[view+1],(unsigned long long)m.MatrixSlots[view+1],(unsigned long long)m.UniqueWorlds[view+1],(unsigned long long)candidate.MdiGroups,(unsigned long long)candidate.MdiCalls);}
int main(){using namespace RigidOrderedRanges;initMemoryManager();
    WWMath::Init();
    setenv("ZH_SUN_SHADOW_MODE","mapped",1);
    SetFaultForTest(std::getenv("ZH_RIGID_ORDERED_FAULT"));
    CheckLightSnapshots();
    CheckMaterialEligibility();
    CHECK(RigidOrderedShader::SupportsInput(4,20));
    CHECK(!RigidOrderedShader::SupportsInput(5,32));
    CHECK(!RigidOrderedShader::SupportsInput(4,16));
    if(!SDL_Init(SDL_INIT_VIDEO))return 77;
    {Fixture f;
        if(!f.Create())return 77;
        if(AllocationFailureAsked()&&!CanOrdered(f.Frame,0)){std::printf("SKIP allocator proof: ordered vertex input unavailable\n");
            return 77;}for(unsigned v=0;v<2;++v)for(unsigned m=0;m<27;++m)Compare(f,v,m);
        SuppressedForTest()=false;}
    SDL_SetHint("ZH_OFFSCREEN_FRAMES","1");
    SDL_SetHint("ZH_OFFSCREEN_HZ","0");
    CHECK(DX8Wrapper::Init(nullptr));
    CHECK(WW3D::Set_Render_Device(0,64,64,32,1,false,false,false)==WW3D_ERROR_OK);
    {auto *device=dynamic_cast<PosixDevice9 *>(DX8Wrapper::_Get_D3D_Device());
        if(!device || !device->Get_Gpu())return 77;
        Fixture f;
        CHECK(f.Create(device));
        f.ViaWrapper=true;
        f.WrapperVertices=new DX8VertexBufferClass(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1,8);
        f.WrapperIndices=new DX8IndexBufferClass(12);
        {VertexBufferClass::WriteLockClass lock(f.WrapperVertices);void *bytes=nullptr;
            CHECK(f.Vertices->Lock(0,0,&bytes,D3DLOCK_READONLY)==D3D_OK);
            if(bytes)std::memcpy(lock.Get_Vertex_Array(),bytes,8*sizeof(Vertex));
            CHECK(f.Vertices->Unlock()==D3D_OK);}
        {IndexBufferClass::WriteLockClass lock(f.WrapperIndices);
            const unsigned short values[]={0,1,2,2,1,3,4,5,6,6,5,7};
            std::memcpy(lock.Get_Index_Array(),values,sizeof(values));}
        FixedFunctionProbe_Enable(true);
        CombinerShaders_Enable(true);
        for(unsigned v=0;v<2;++v)for(unsigned m:{0u,5u,9u,12u,13u,14u,16u,17u,18u,19u,20u,21u,22u,23u,24u,25u}){const auto ordinary=f.Render(v!=0,m,true);
            FixedFunctionProbe_Dump("ordered-probe-ordinary.txt");
            BatchStats()={};
            const auto candidate=f.Render(v!=0,m,false);
            FixedFunctionProbe_Dump("ordered-probe-candidate.txt");
            CHECK(ordinary.Colour==candidate.Colour);
            CHECK(ordinary.Depth.size()==candidate.Depth.size());
            CHECK(ordinary.Depth.empty() || std::memcmp(ordinary.Depth.data(),candidate.Depth.data(),ordinary.Depth.size()*4)==0);
            const auto read=[](const char *path){std::string data;FILE *file=fopen(path,"rb");
                CHECK(file);
                if(file){char b[512];size_t n;
                    while((n=fread(b,1,sizeof(b),file)))data.append(b,n);fclose(file);}return data;};
            auto probe=read("ordered-probe-ordinary.txt");
            CHECK(probe.find("over 24 draw calls, one in 16 read (2)")!=std::string::npos);
            CHECK(probe==read("ordered-probe-candidate.txt"));
            bool forced=Fault("prepare") || Fault("shader") || Fault("pipeline") || Fault("stage") || Fault("record") || AllocationFailureAsked();
            const auto &stats=BatchStats().Frame;
            CHECK(stats.Sources[v+1]==(!forced && m!=14 && m!=17 && OptionalEligible(m) && CanOrdered(f.Frame,m)?24:0));
            CheckMDI(f.Frame,candidate,!forced && m!=14 && m!=17 && OptionalEligible(m) && CanOrdered(f.Frame,m),m==16?24:16);
            std::printf("ordered production wrapper view=%u mode=%u sources=%llu mdi=%llu encoded_calls=%llu exact colour/depth/probe\n",v,m,(unsigned long long)stats.Sources[v+1],(unsigned long long)candidate.MdiGroups,(unsigned long long)candidate.MdiCalls);
        }
        FixedFunctionProbe_Enable(false);
        CombinerShaders_Enable(false);
        SuppressedForTest()=false;
        DX8Wrapper::Set_Vertex_Buffer(nullptr);
        DX8Wrapper::Set_Index_Buffer(nullptr,0);
        DX8Wrapper::Apply_Render_State_Changes();
        f.WrapperVertices->Release_Ref();
        f.WrapperIndices->Release_Ref();
    }
    if(AllocationFailureAsked())CHECK(allocationFailureHits.load()>0);
    DX8Wrapper::Shutdown();
    WWMath::Shutdown();
    SDL_Quit();
    std::printf("ordered native equivalence checks=%u failures=%u\n",checks,failures);
    return failures?1:0;}
