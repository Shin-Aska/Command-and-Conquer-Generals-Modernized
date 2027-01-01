// Exercise WW3D's real sorting pool, including merging adjacent nodes with equal
// material state. Direct device draws cannot catch coverage lost while queued.
#include "PreRTS.h"
#include "Common/GameMemory.h"
#include "Platform/SunShadow.h"
#include "Platform/RenderPost.h"
#include "Platform/RenderEffects.h"
#include "SdlGpuFrame.h"
#include "SdlSceneContext.h"
#include <cstring>
#include "PosixDevice9.h"
#include "dx8wrapper.h"
#include "dx8vertexbuffer.h"
#include "dx8indexbuffer.h"
#include "dx8fvf.h"
#include "sortingrenderer.h"
#include "shader.h"
#include "vertmaterial.h"
#include "SunRepeatMapper.h"
#include "ffshader.h"
#include "ww3d.h"
#include "wwmath.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

const Char *g_strFile = "data\\Generals.str";
const Char *g_csfFile = "data\\%s\\Generals.csf";
static char appPrefix[] = "";
char *gAppPrefix = appPrefix;
RenderWindow ApplicationHWnd = NULL;
Bool ApplicationIsBorderless = FALSE;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { ++failures; \
    std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

// Use the actual wrapper path: direct SetTransform fixtures cannot catch a
// Camera::Apply VIEW still deferred while native PROJECTION is already current.
static void check_deferred_main_camera(PosixDevice9 *device)
{
    DX8Wrapper::Set_Transform(D3DTS_VIEW, Matrix3D(1));
    DX8Wrapper::Set_Projection_Transform_With_Z_Bias(Matrix4x4(true), 0, 1);
    DX8Wrapper::Apply_Render_State_Changes();
    RenderPost::Settings settings; RenderPost::BeginMain(settings);
    Matrix3D camera(1); camera.Set_Translation(Vector3(12, -7, 3));
    DX8Wrapper::Set_Transform(D3DTS_VIEW, camera);
    D3DMATRIX before; CHECK(device->GetTransform(D3DTS_VIEW, &before) == D3D_OK);
    CHECK(before._41 == 0 && before._42 == 0 && before._43 == 0); // deliberately deferred
    const auto first = RenderPost::BeginView(true, 1, 100);
    SdlMainViewSnapshot view; CHECK(PosixRenderer_Main_View(view));
    CHECK(view.ViewProjection[12] == 12 && view.ViewProjection[13] == -7 && view.ViewProjection[14] == 3);
    CHECK(view.WorldFromClip[12] == -12 && view.WorldFromClip[13] == 7 && view.WorldFromClip[14] == -3);
    const auto key = view.ViewKey; RenderPost::EndView(first);
    camera.Set_Translation(Vector3(-4, 9, 2)); DX8Wrapper::Set_Transform(D3DTS_VIEW, camera);
    const auto second = RenderPost::BeginView(true, 1, 100);
    CHECK(PosixRenderer_Main_View(view)); CHECK(view.ViewKey != key);
    CHECK(view.ViewProjection[12] == -4 && view.ViewProjection[13] == 9 && view.ViewProjection[14] == 2);
    CHECK(view.WorldFromClip[12] == 4 && view.WorldFromClip[13] == -9 && view.WorldFromClip[14] == -2);
    RenderPost::EndView(second);
    DX8Wrapper::Set_Transform(D3DTS_VIEW, Matrix3D(1)); DX8Wrapper::Apply_Render_State_Changes();
}

// Exercise the public opaque-phase dispatch, including its independent weather
// work, rather than only calling the AO module with a hand-built depth input.
static void check_opaque_post_dispatch(PosixDevice9 *device)
{
    DX8Wrapper::Set_Transform(D3DTS_VIEW, Matrix3D(1));
    Matrix4x4 projection(true);
    projection[0][0] = projection[1][1] = .025f;
    projection[2][2] = .001f;
    DX8Wrapper::Set_Projection_Transform_With_Z_Bias(projection, 1, 100);
    auto *frame = device->Get_Gpu();
    const auto render = [&](bool option, bool permission, bool weather = false,
                            bool classic = false, bool eligible = true, bool reflection = false) {
        RenderPost::Environment environment;
        if (weather) {
            environment.MapIdentity = environment.MapGeneration = 1;
            environment.Haze.BeforeWater = true;
            environment.Haze.Strength = 1;
            environment.Haze.Top = environment.Haze.Thickness = 1000;
            environment.Haze.Reach = 1000;
            for (float &channel : environment.Haze.Colour) channel = 1;
        }
        RenderPost::SetEnvironment(environment);
        RenderPost::Settings settings;
        settings.Chain = "copy"; settings.WorldAO = option; settings.Classic = classic;
        RenderPost::BeginMain(settings);
        const auto scope = RenderPost::BeginView(eligible, 1, 100, reflection);
        SdlTarget scene; std::string error;
        CHECK(device->Current_Gpu_Target(scene, error));
        frame->Set_Target(scene);
        frame->Clear_Back_Buffer(true, true, false, weather ? 0x40000000 : 0x40FFFFFF, .5f, 0);
        frame->Clear_Rect(0, 0, 32, 64, false, true, false, 0, .49f, 0);
        RenderPost::OpaqueScene(permission);
        std::vector<uint8_t> pixels;
        CHECK(frame->Read_Back(scene.Colour, 64, 64, pixels));
        RenderPost::FinishScene(); RenderPost::EndView(scope);
        return pixels;
    };
    const auto denied = render(true, false);
    CHECK(denied.size() == 64 * 64 * 4);
    if (denied.size() == 64 * 64 * 4) for (size_t at = 0; at < denied.size(); at += 4) {
        CHECK(denied[at] == 255 && denied[at+1] == 255 && denied[at+2] == 255 && denied[at+3] == 0x40);
    }
    const auto allowed = render(true, true);
    CHECK(allowed.size() == denied.size() && allowed != denied);
    CHECK(render(false, true) == denied); // permission cannot enable the native option
    const auto weather = render(false, false, true);
    CHECK(weather.size() == denied.size());
    bool hazed = false;
    for (size_t at = 0; at + 3 < weather.size(); at += 4) {
        hazed |= weather[at] > 0 || weather[at+1] > 0 || weather[at+2] > 0;
        CHECK(weather[at+3] == 0x40);
    }
    CHECK(hazed); // denying AO still reaches the early weather haze provider
    CHECK(render(true, true, false, true) == denied);
    CHECK(render(true, true, false, false, false) == denied);
    CHECK(render(true, true, false, false, true, true) == denied);
    DX8Wrapper::Set_Projection_Transform_With_Z_Bias(Matrix4x4(true), 0, 1);
    DX8Wrapper::Apply_Render_State_Changes();
}

static void check_sorted_model_packets(PosixDevice9 *device)
{
    RenderPost::Settings settings; RenderPost::BeginMain(settings);
    DX8Wrapper::Set_Transform(D3DTS_WORLD, Matrix3D(1)); DX8Wrapper::Set_Transform(D3DTS_VIEW, Matrix3D(1));
    DX8Wrapper::Set_Projection_Transform_With_Z_Bias(Matrix4x4(true), 0, 1);
    const auto scope = RenderPost::BeginView(true, 1, 100);
    auto *frame = device->Get_Gpu(); frame->Set_Target(frame->Back_Buffer_Target());
    frame->Clear_Back_Buffer(true, true, false, 0xFF000000, 1, 0);
    ShaderClass shader; shader.Set_Texturing(ShaderClass::TEXTURING_DISABLE);
    shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE); shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_SRC_ALPHA);
    shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA); DX8Wrapper::Set_Shader(shader);
    auto *material = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
    DX8Wrapper::Set_Material(material); material->Release_Ref();
    DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE); DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
    DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE, D3DFILL_SOLID); DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
    auto *vb = new SortingVertexBufferClass(24); auto *ib = new SortingIndexBufferClass(24);
    {
        VertexBufferClass::WriteLockClass lock(vb); auto *vertices = static_cast<VertexFormatXYZNDUV2 *>(lock.Get_Vertex_Array());
        const unsigned corner[] = {0, 1, 2, 2, 1, 3};
        for (unsigned strip = 0; strip < 4; ++strip) for (unsigned v = 0; v < 6; ++v) {
            const unsigned c = corner[v]; auto &vertex = vertices[strip*6+v]; vertex = {};
            vertex.x = -1 + strip*.5f + ((c&1) ? .5f : 0); vertex.y = (c&2) ? 1 : -1;
            vertex.z = .5f; vertex.nz = 1; vertex.diffuse = 0xFFCC3300;
        }
    }
    { IndexBufferClass::WriteLockClass lock(ib); for (unsigned i = 0; i < 24; ++i) lock.Get_Index_Array()[i] = i; }
    DX8Wrapper::Set_Vertex_Buffer(vb); DX8Wrapper::Set_Index_Buffer(ib, 0);
    const unsigned effects[] = {DRAW_EFFECT_OUTAGE, DRAW_EFFECT_EMP, DRAW_EFFECT_REVEALED, DRAW_EFFECT_NONE};
    const float none[4] = {};
    for (unsigned strip = 0; strip < 4; ++strip) {
        float parameters[4] = {1, 1, .123f, .25f}; RenderEffects::SetDrawEffect(effects[strip], parameters);
        SortingRendererClass::Insert_Triangles(SphereClass(Vector3(0, 0, .5f), 10), strip*6, 2, strip*6, 6);
        RenderEffects::SetDrawEffect(0, none); // queue must own both effect and parameters
        parameters[0] = 999; parameters[1] = 0; parameters[2] = 50; parameters[3] = 0;
    }
    SortingRendererClass::Flush(); std::vector<uint8_t> pixels;
    CHECK(frame->Read_Back(frame->Back_Buffer(), 64, 64, pixels));
    if (pixels.size() == 64*64*4) {
        const auto at = [&](unsigned strip, unsigned channel) { return pixels[(32*64 + strip*16 + 8)*4 + channel]; };
        CHECK(at(3,2) == 204 && at(3,1) == 51 && at(3,0) == 0);
        CHECK(at(0,2) < 204); CHECK(at(1,0) > 0);
        CHECK(at(2,2) != at(3,2) || at(2,1) != at(3,1) || at(2,0) != at(3,0));
    } else CHECK(false);
    float requested[4]; CHECK(RenderEffects::RequestedDrawEffect(requested) == DRAW_EFFECT_NONE);
    vb->Release_Ref(); ib->Release_Ref(); RenderPost::EndView(scope);
}

static void check_sorted_coverage(PosixDevice9 *device, bool reverse)
{
    CHECK(SunShadow::Begin(device, 64));
    DX8Wrapper::Set_Transform(D3DTS_WORLD, Matrix3D(1));
    DX8Wrapper::Set_Transform(D3DTS_VIEW, Matrix3D(1));
    DX8Wrapper::Set_Projection_Transform_With_Z_Bias(Matrix4x4(true), 0, 1);
    ShaderClass shader;
    shader.Set_Texturing(ShaderClass::TEXTURING_DISABLE);
    shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
    shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_SRC_ALPHA);
    shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
    DX8Wrapper::Set_Shader(shader);
    VertexMaterialClass *material = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
    DX8Wrapper::Set_Material(material);
    material->Release_Ref();
    DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
    DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
    DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE, D3DFILL_SOLID);
    DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);

    SortingVertexBufferClass *vb = new SortingVertexBufferClass(24);
    SortingIndexBufferClass *ib = new SortingIndexBufferClass(24);
    {
        VertexBufferClass::WriteLockClass lock(vb);
        auto *vertices = static_cast<VertexFormatXYZNDUV2 *>(lock.Get_Vertex_Array());
        const unsigned corners[] = {0, 1, 2, 2, 1, 3};
        for (unsigned strip = 0; strip < 4; ++strip) {
            const float left = -1.0f + strip * .5f, right = left + .5f;
            const float x[] = {left, right, left, right};
            const float y[] = {-1, -1, 1, 1};
            for (unsigned v = 0; v < 6; ++v) {
                vertices[strip * 6 + v] = {};
                auto &vertex = vertices[strip * 6 + v];
                vertex.x = x[corners[v]]; vertex.y = y[corners[v]];
                vertex.z = .5f; vertex.nz = 1; vertex.diffuse = 0xffffffff;
            }
        }
    }
    {
        IndexBufferClass::WriteLockClass lock(ib);
        for (unsigned i = 0; i < 24; ++i) lock.Get_Index_Array()[i] = i;
    }
    DX8Wrapper::Set_Vertex_Buffer(vb);
    DX8Wrapper::Set_Index_Buffer(ib, 0);
    // Equal spheres force the same sorting pool; all other draw state is identical.
    // These nodes must not merge across different cloak opacities or into opaque.
    const float opacity[] = {0, .5f, 1, 1};
    const float cleared[4] = {};
    for (unsigned entry = 0; entry < 4; ++entry) {
        const unsigned strip = reverse ? 3 - entry : entry;
        const float parameters[] = {0, 0, 0, opacity[strip]};
        SunShadow::SetCasterEffect(device, strip == 3 ? DRAW_EFFECT_NONE : DRAW_EFFECT_CLOAK_SHADOW, parameters);
        SortingRendererClass::Insert_Triangles(SphereClass(Vector3(0, 0, .5f), 10), strip * 6, 2, strip * 6, 6);
        SunShadow::SetCasterEffect(device, DRAW_EFFECT_NONE, cleared);
    }
    SortingRendererClass::Flush();
    CHECK(SunShadow::GetCasterEffect(device).Effect == DRAW_EFFECT_NONE);
    vb->Release_Ref(); ib->Release_Ref();
    DX8Wrapper::Flush_Deferred_D3D9_State();
    CHECK(SunShadow::End(device));
    std::vector<float> depth;
    CHECK(device->Read_Sun_Shadow(depth));
    if (depth.size() == 64 * 64) {
        // Interior 8x32 rectangles, away from edges, under the cloak's interleaved gradient noise
        // (numpy over these texels: 63 and 129 of 256).
        // Cloak contributes half the opacity: 0%, 25%, 50%; ordinary mesh is 100%.
        const unsigned expected[] = {0, 64, 128, 256};
        for (unsigned strip = 0; strip < 4; ++strip) {
            unsigned occupied = 0;
            for (unsigned y = 16; y < 48; ++y)
                for (unsigned x = strip * 16 + 4; x < strip * 16 + 12; ++x)
                    occupied += depth[y * 64 + x] < 1;
            std::printf("sorted coverage%s, strip %u: %u / 256\n", reverse ? " reversed" : "", strip, occupied);
            CHECK(occupied + 6 >= expected[strip] && occupied <= expected[strip] + 6);
        }
    } else CHECK(false);
    DX8Wrapper::Invalidate_Cached_Render_States();
}

static void check_instanced_depth(PosixDevice9 *device, bool wide)
{
    // Put the only nondegenerate list triangle last. Truncating the start, count,
    // or vertex indices loses the depth coverage even if both paths do it.
    const unsigned firstVertex = wide ? 65536 : 0;
    const unsigned firstIndex = wide ? 65538 : 0;
    const unsigned triangles = wide ? 65537 : 1;
    const unsigned stripStart = firstIndex + triangles * 3;
    auto *vb = new DX8VertexBufferClass(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX2, firstVertex + 6);
    auto *ib = new DX8IndexBufferClass(stripStart + 3, DX8IndexBufferClass::USAGE_DEFAULT, wide);
    {
        VertexBufferClass::WriteLockClass lock(vb);
        auto *vertices = static_cast<VertexFormatXYZNDUV2 *>(lock.Get_Vertex_Array());
        if (wide) std::memset(vertices, 0, firstVertex * sizeof(*vertices));
        vertices += firstVertex;
        for (unsigned i = 0; i < 6; ++i) {
            vertices[i] = {};
            vertices[i].x = i % 3 == 1 ? .125f : -.125f;
            vertices[i].y = i % 3 == 2 ? .25f : -.25f;
            vertices[i].z = i < 3 ? .5f : .625f;
        }
    }
    {
        IndexBufferClass::WriteLockClass lock(ib);
        if (wide) {
            auto *indices = lock.Get_Index_Array32();
            std::memset(indices, 0, firstIndex * sizeof(*indices));
            for (unsigned i = firstIndex; i < stripStart - 3; ++i) indices[i] = firstVertex;
            for (unsigned i = 0; i < 6; ++i) indices[stripStart - 3 + i] = firstVertex + i;
        } else {
            for (unsigned i = 0; i < 6; ++i) lock.Get_Index_Array()[i] = i;
        }
    }
    Matrix3D left(1), identity(1), right(1);
    left.Set_Translation(Vector3(-.5f, 0, -.125f));
    right.Set_Translation(Vector3(.5f, 0, 0));
    right[1][1] = .5f;
    const float *worlds[] = { &left[0][0], nullptr, &right[0][0] };
    const unsigned stride = vb->FVF_Info().Get_FVF_Size();
    const SunShadow::InstancedCasterRun runs[] = {
        { vb->Get_DX8_Vertex_Buffer(), ib->Get_DX8_Index_Buffer(), stride, firstIndex, triangles * 3, 0, 2,
            D3DCULL_NONE, D3DCMP_LESSEQUAL, false },
        { vb->Get_DX8_Vertex_Buffer(), ib->Get_DX8_Index_Buffer(), stride, stripStart, 3, 2, 1,
            D3DCULL_NONE, D3DCMP_LESSEQUAL, true },
    };
    const auto capture = [&](bool instanced) {
        CHECK(SunShadow::Begin(device, 64));
        Matrix3D view(1);
        view.Set_Translation(Vector3(.03125f, -.0625f, 0));
        DX8Wrapper::Set_Transform(D3DTS_VIEW, view);
        Matrix4x4 projection(true);
        projection[0][0] = .875f;
        DX8Wrapper::Set_Projection_Transform_With_Z_Bias(projection, 0, 1);
        ShaderClass shader;
        shader.Set_Texturing(ShaderClass::TEXTURING_DISABLE);
        shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
        DX8Wrapper::Set_Shader(shader);
        auto *material = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
        DX8Wrapper::Set_Material(material);
        material->Release_Ref();
        DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
        DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE, D3DFILL_SOLID);
        DX8Wrapper::Set_Vertex_Buffer(vb);
        DX8Wrapper::Set_Index_Buffer(ib, 0);
        DX8Wrapper::Apply_Render_State_Changes();
        const unsigned before = device->Draws_Recorded();
        if (instanced) {
            device->Get_Gpu()->Fail_Next_Native_Record_For_Test();
            CHECK(!SunShadow::DrawInstancedCasters(device, runs, 2, worlds, 3));
            CHECK(device->Draws_Recorded() == before);
            CHECK(SunShadow::DrawInstancedCasters(device, runs, 2, worlds, 3));
            CHECK(device->Draws_Recorded() == before + 2);
        } else {
            DX8Wrapper::Set_Transform(D3DTS_WORLD, left);
            DX8Wrapper::Draw_Triangles(firstIndex, triangles, firstVertex, 3);
            DX8Wrapper::Set_Transform(D3DTS_WORLD, identity);
            DX8Wrapper::Draw_Triangles(firstIndex, triangles, firstVertex, 3);
            DX8Wrapper::Set_Transform(D3DTS_WORLD, right);
            DX8Wrapper::Draw_Strip(stripStart, 1, firstVertex + 3, 3);
            CHECK(device->Draws_Recorded() == before + 3);
        }
        DX8Wrapper::Invalidate_Cached_Render_States();
        CHECK(SunShadow::End(device));
        std::vector<float> depth;
        CHECK(device->Read_Sun_Shadow(depth));
        return depth;
    };
    const auto ordinary = capture(false);
    const auto instanced = capture(true);
    CHECK(ordinary == instanced);
    unsigned leftPixels = 0, middlePixels = 0, rightPixels = 0;
    for (float depth : instanced) {
        leftPixels += depth == .375f;
        middlePixels += depth == .5f;
        rightPixels += depth == .625f;
    }
    CHECK(leftPixels > 30 && middlePixels > 30 && rightPixels > 15);
    vb->Release_Ref();
    ib->Release_Ref();
}

// Exact dynamic identity is necessary: an ID-matching subclass can override
// Calculate_Texture_Matrix (called virtually by inherited Apply), not just Apply.
class RepeatCustomEnvironment : public EnvironmentMapperClass {
public:
    RepeatCustomEnvironment() : EnvironmentMapperClass(0) {}
    void Calculate_Texture_Matrix(Matrix4x4 &matrix) override { ++Calls; matrix.Make_Identity(); }
    unsigned Calls = 0;
};
class RepeatTimeEnvironment : public EnvironmentMapperClass {
public:
    RepeatTimeEnvironment() : EnvironmentMapperClass(0) {}
    bool Is_Time_Variant() override { return true; }
};
class RepeatUnknownMapper : public TextureMapperClass {
public:
    RepeatUnknownMapper() : TextureMapperClass(0) {}
    void glueEnforcer() const override {}
    TextureMapperClass *Clone() const override { return NULL; }
    void Apply(int) override { ++Calls; }
    void Calculate_Texture_Matrix(Matrix4x4 &matrix) override { ++Calls; matrix.Make_Identity(); }
    unsigned Calls = 0;
};
static void check_repeat_mapper_admission()
{
    EnvironmentMapperClass actual(0), wrongStage(1);
    RepeatCustomEnvironment custom;
    RepeatTimeEnvironment time;
    RepeatUnknownMapper unknown;
    CHECK(SunRepeatMapper::CoordinateOnly(NULL, 0));
    CHECK(SunRepeatMapper::CoordinateOnly(&actual, 0));
    CHECK(!SunRepeatMapper::CoordinateOnly(&wrongStage, 0));
    CHECK(!SunRepeatMapper::CoordinateOnly(&actual, MeshMatDescClass::MAX_TEX_STAGES));
    CHECK(custom.Mapper_ID() == actual.Mapper_ID());
    CHECK(!SunRepeatMapper::CoordinateOnly(&custom, 0));
    CHECK(!SunRepeatMapper::CoordinateOnly(&time, 0));
    CHECK(!SunRepeatMapper::CoordinateOnly(&unknown, 0));
    CHECK(custom.Calls == 0 && unknown.Calls == 0); // proof invokes no custom virtual behavior
    auto *material = new VertexMaterialClass;
    auto *mapper = new EnvironmentMapperClass(0);
    material->Set_Mapper(mapper, 0); mapper->Release_Ref();
    CHECK(SunRepeatMapper::MaterialCoordinatesOnly(material));
    CHECK(SunRepeatMapper::Interval(D3DCMP_LESS, material, false));
    CHECK(SunRepeatMapper::Interval(D3DCMP_LESSEQUAL, material, false));
    CHECK(!SunRepeatMapper::Interval(D3DCMP_ALWAYS, material, false));
    CHECK(!SunRepeatMapper::Interval(D3DCMP_GREATER, material, false));
    CHECK(!SunRepeatMapper::Interval(D3DCMP_LESSEQUAL, material, true)); // queued procedural/delayed
    material->Release_Ref();
}

// Same physical source geometry through real legacy sun draws versus primary-only
// instancing. Coverage of the blended pass is deliberately interpolated per vertex.
static void check_repeat_geometry_depth(PosixDevice9 *device)
{
    auto *vb = new DX8VertexBufferClass(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX2, 6);
    auto *ib = new DX8IndexBufferClass(9);
    {
        VertexBufferClass::WriteLockClass lock(vb);
        auto *vertices = static_cast<VertexFormatXYZNDUV2 *>(lock.Get_Vertex_Array());
        for (unsigned i=0;i<6;++i) {
            vertices[i]={}; vertices[i].x=i%3==1?.75f:-.75f;
            vertices[i].y=i%3==2?.75f:-.75f; vertices[i].z=i<3?.5f:.25f;
            vertices[i].diffuse=i%3==0?0x00ffffff:0xffffffff; vertices[i].nz=1;
        }
    }
    { IndexBufferClass::WriteLockClass lock(ib); const unsigned short indices[]={0,1,2,0,1,2,3,4,5};
      std::memcpy(lock.Get_Index_Array(),indices,sizeof(indices)); }
    SunShadow::InstancedCasterRun primary={vb->Get_DX8_Vertex_Buffer(),ib->Get_DX8_Index_Buffer(),
        vb->FVF_Info().Get_FVF_Size(),0,3,0,2,D3DCULL_NONE,D3DCMP_LESSEQUAL,false};
    auto secondary=primary; secondary.StartIndex=3;
    Matrix3D worlds3d[]={Matrix3D(1),Matrix3D(1)}; worlds3d[0].Set_Translation(Vector3(-.125f,0,0));
    worlds3d[1].Set_Translation(Vector3(.125f,0,0));
    const float *worlds[]={&worlds3d[0][0][0],&worlds3d[1][0][0]};
    auto *environmentMaterial = new VertexMaterialClass;
    auto *environmentMapper = new EnvironmentMapperClass(0);
    environmentMaterial->Set_Mapper(environmentMapper, 0); environmentMapper->Release_Ref();
    CHECK(SunRepeatMapper::MaterialCoordinatesOnly(environmentMaterial));
    const auto capture=[&](bool omit,bool nearer,bool always,bool native,bool subset){
        CHECK(SunShadow::Begin(device,64));
        DX8Wrapper::Set_Transform(D3DTS_VIEW,Matrix3D(1));
        DX8Wrapper::Set_Projection_Transform_With_Z_Bias(Matrix4x4(true),0,1);
        ShaderClass shader; shader.Set_Texturing(ShaderClass::TEXTURING_ENABLE);
        shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
        DX8Wrapper::Set_Shader(shader);
        DX8Wrapper::Set_Material(environmentMaterial);
        DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING,FALSE);
        DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_SOLID);
        DX8Wrapper::Set_Vertex_Buffer(vb); DX8Wrapper::Set_Index_Buffer(ib,0);
        DX8Wrapper::Apply_Render_State_Changes();
        secondary.StartIndex=nearer?6:3; unsigned reason=999;
        CHECK(SunShadow::RedundantCasterGeometry(device,&primary,1,&secondary,1,&reason)==!nearer);
        auto mismatch = secondary; mismatch.CullMode = D3DCULL_CW;
        CHECK(!SunShadow::RedundantCasterGeometry(device,&primary,1,&mismatch,1,&reason));
        mismatch = secondary; mismatch.DepthFunction = D3DCMP_ALWAYS;
        CHECK(!SunShadow::RedundantCasterGeometry(device,&primary,1,&mismatch,1,&reason));
        if (native) CHECK(SunShadow::DrawInstancedCasters(device,&primary,1,worlds,2));
        else for (const auto &world:worlds3d) { DX8Wrapper::Set_Transform(D3DTS_WORLD,world); DX8Wrapper::Draw_Triangles(0,1,0,6); }
        if (always) {
            DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_ALWAYS);
            Matrix3D farther(1); farther.Set_Translation(Vector3(0,0,.25f));
            DX8Wrapper::Set_Transform(D3DTS_WORLD,farther); DX8Wrapper::Draw_Triangles(0,1,0,6);
        }
        if (!omit) {
            DX8Wrapper::Set_Material(NULL); // original secondary is ordinary UV, not environment mapped
            shader.Set_Texturing(ShaderClass::TEXTURING_DISABLE);
            shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_SRC_ALPHA);
            shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
            shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
            shader.Set_Primary_Gradient(subset?ShaderClass::GRADIENT_MODULATE:ShaderClass::GRADIENT_DISABLE);
            DX8Wrapper::Set_Shader(shader);
            for (const auto &world:worlds3d) { DX8Wrapper::Set_Transform(D3DTS_WORLD,world); DX8Wrapper::Draw_Triangles(secondary.StartIndex,1,0,6); }
        }
        DX8Wrapper::Invalidate_Cached_Render_States(); CHECK(SunShadow::End(device));
        std::vector<float> depth; CHECK(device->Read_Sun_Shadow(depth)); return depth;
    };
    CHECK(capture(false,false,false,false,false)==capture(true,false,false,true,false));
    CHECK(capture(false,false,false,false,true)==capture(true,false,false,true,true));
    CHECK(capture(false,true,false,false,true)!=capture(true,true,false,true,true));
    CHECK(capture(false,false,true,false,true)!=capture(true,false,true,true,true));
    DX8Wrapper::Set_Material(NULL); environmentMaterial->Release_Ref();
    vb->Release_Ref(); ib->Release_Ref();
}

int main()
{
    setenv("ZH_SUN_SHADOW_MODE", "mapped", 1);
    if (!SDL_Init(SDL_INIT_VIDEO)) return 77;
    SDL_SetHint("ZH_OFFSCREEN_FRAMES", "1");
    SDL_SetHint("ZH_OFFSCREEN_HZ", "0");
    initMemoryManager();
    WWMath::Init();
    const bool initialized = DX8Wrapper::Init(NULL);
    if (!initialized || WW3D::Set_Render_Device(0, 64, 64, 32, 1, false, false, false) != WW3D_ERROR_OK) {
        std::printf("SKIP: could not create offscreen renderer: %s\n", SDL_GetError());
        if (initialized) DX8Wrapper::Shutdown();
        WWMath::Shutdown();
        SDL_Quit();
        return 77;
    }
    auto *device = static_cast<PosixDevice9 *>(DX8Wrapper::_Get_D3D_Device());
    if (!device || !device->Get_Gpu()) {
        DX8Wrapper::Shutdown();
        WWMath::Shutdown();
        SDL_Quit();
        return 77;
    }
    check_deferred_main_camera(device);
    check_opaque_post_dispatch(device);
    WW3D::Enable_Sorting(true);
    check_sorted_coverage(device, false);
    check_sorted_coverage(device, true); // Reuses recycled nodes and reverses the final effect.
    check_instanced_depth(device, false);
    check_instanced_depth(device, true);
    check_repeat_mapper_admission();
    check_repeat_geometry_depth(device);
    check_sorted_model_packets(device);
    SortingRendererClass::Deinit();
    DX8Wrapper::Shutdown();
    WWMath::Shutdown();
    SDL_Quit();
    return failures ? 1 : 0;
}
