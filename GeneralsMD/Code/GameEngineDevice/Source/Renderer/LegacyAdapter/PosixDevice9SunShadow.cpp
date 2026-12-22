#include "LegacyRenderDispatch.h"
#include "Common/Errors.h"
#include "Platform/OptionalAllocation.h"
// Render-only sun capture. The snapshot owns COM references across caster queue flushes.
#include "PosixDevice9.h"
#include "PosixResources9.h"
#include "SdlGpuFrame.h"
#include "SdlConstants.h"
#include "SdlLegacyPipeline.h"
#include "SdlProgramCache.h"
#include "SdlRenderMatrix.h"
#include "SdlResourceMirror.h"
#include "engineshader.h"
#include "Platform/SunShadowMode.h"
#include "Platform/SunShadow.h"
#include "Platform/SunRepeatGeometryFast.h"
#include "Platform/SunSmoke.h"
#include "ffshader.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>

// One list for declaration, capture and restoration, including shader register banks.
#define SUN_VALUES(X) \
    X(RenderStates) X(TextureStageStates) X(SamplerStates) X(Transforms) X(Viewport) X(LogicalViewport) \
    X(Material) X(Lights) X(LightsEnabled) X(ClipPlanes) X(StreamOffsets) X(StreamStrides) \
    X(DeclarationIsCurrent) X(FVF) X(VertexShaderConstants) X(PixelShaderConstants) X(SmokeGlow) \
    X(Headlights) X(HeadlightGain) X(HeadlightCount) X(BlastLights) X(BlastLightCount) \
    X(HemiAmbient) X(EmissiveDraw) X(TeamGlowDraw) X(GlowDraw) X(ParticlesAllowed) X(SoftParticlesDraw) X(FireLookDraw) X(ModelEffectsAllowed) X(ModelEffect) X(ModelEffectParameters) X(TeamGlowAllowed) X(StaticLightingAvailable) \
    X(FullEnvironmentLights) X(FullEnvironmentCount) X(FullEnvironmentAmbient) \
    X(StaticLights) X(StaticLightsEnabled) X(StaticAmbient) X(TerrainLighting) X(TerrainRelight) X(TerrainReliefEnabled) X(TerrainSun)
#define SUN_REFS(X) X(DepthStencil) X(Indices) X(Declaration) X(VertexShader) X(PixelShader) X(TerrainHeights) X(TerrainReliefMap)
#define SUN_REF_ARRAYS(X) X(RenderTargets) X(Textures) X(Streams)

struct PosixDevice9::SunCapture {
#define FIELD(name) decltype(PosixDevice9::name) name = {};
    SUN_VALUES(FIELD) SUN_REFS(FIELD) SUN_REF_ARRAYS(FIELD)
#undef FIELD
    SdlTarget Target = {};
    float ViewProjection[16] = {};
    float CommittedViewProjection[16] = {};
    unsigned FirstDraw = 0, Draws = 0;
    bool Receiving = false;
    bool HardwareDepthCommitted = false;
    bool SmokeFilled = false;
    float SmokeStrength = 0;
    uint64_t SceneGeneration = 0;
    uint64_t FlushFailureSerial = 0;
    SdlTarget Scene = {};
    D3DMATRIX SceneView = {}, SceneProjection = {};
    D3DVIEWPORT9 SceneViewport = {};
    float FromClip[16] = {}, WorldFromClip[16] = {}, Parameters[4] = {}, Softness[4] = {};
    SDL_GPUSampler *Sampler = nullptr; // owned by the device's sampler cache
    explicit SunCapture(PosixDevice9 &device) {
#define COPY(name) std::memcpy(&name, &device.name, sizeof(name));
        SUN_VALUES(COPY)
#undef COPY
#define HOLD(name) Posix_Bind(name, device.name);
#define HOLDS(name) for (unsigned i = 0; i < sizeof(name)/sizeof(name[0]); ++i) Posix_Bind(name[i], device.name[i]);
        SUN_REFS(HOLD) SUN_REF_ARRAYS(HOLDS)
#undef HOLD
#undef HOLDS
    }
    void Restore(PosixDevice9 &device) {
#define COPY(name) std::memcpy(&device.name, &name, sizeof(name));
        SUN_VALUES(COPY)
#undef COPY
#define BIND(name) Posix_Bind(device.name, name);
#define BINDS(name) for (unsigned i = 0; i < sizeof(name)/sizeof(name[0]); ++i) Posix_Bind(device.name[i], name[i]);
        SUN_REFS(BIND) SUN_REF_ARRAYS(BINDS)
#undef BIND
#undef BINDS
        Release();
    }
    void Release() {
#define DROP(name) if (name) { name->Release(); name = nullptr; }
#define DROPS(name) for (auto &object : name) if (object) { object->Release(); object = nullptr; }
        SUN_REFS(DROP) SUN_REF_ARRAYS(DROPS)
#undef DROP
#undef DROPS
    }
    ~SunCapture() { Release(); }
};
#undef SUN_VALUES
#undef SUN_REFS
#undef SUN_REF_ARRAYS

bool PosixDevice9::Begin_Sun_Shadow(unsigned size)
{
    // Refusing re-entry must leave the outer capture intact.
    if (SunActive || SunSceneExclusions) return false;
    SunReady = false;
    if (!Gpu || (!SunReceiverFailure.empty() && SunShadow::RequestedMode() == SunShadow::Mode::Mapped)) return false;
    SdlTarget target;
    std::string error;
    if (!Gpu->Sun_Shadow_Target(size, target, error)) {
        if (SunCaptureFailure != error)
            fprintf(stderr,"SunShadow: capture unavailable (%s); legacy shadows\n",error.c_str());
        SunCaptureFailure = error;
        return false;
    }
    SunCaptureFailure.clear();
    if (!SunSceneDepth) SunReceiversAtSceneStart = SunSolidReceivers + SunGroundReceivers;
    Sun = std::make_shared<SunCapture>(*this);
    Sun->Target = target;
    Sun->FirstDraw = DrawsRecorded;
    Sun->FlushFailureSerial = Gpu->Flush_Failure_Serial();
    SunActive = true;
    SunCasterEffect = DRAW_EFFECT_NONE;
    SunFailed = false;
    Viewport = {0, 0, size, size, 0.0f, 1.0f};
    LogicalViewport = Viewport;
    Gpu->Set_Target(target);
    Gpu->Clear_Back_Buffer(false, true, false, 0, 1.0f, 0);
    return true;
}

bool PosixDevice9::Sun_Target(SdlTarget &target) const
{
    if (!SunActive || !Sun) return false;
    target = Sun->Target;
    return true;
}

#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)

bool PosixDevice9::Prove_Redundant_Sun_Geometry(const SunShadow::InstancedCasterRun *primary, unsigned primaryCount,
    const SunShadow::InstancedCasterRun *secondary, unsigned secondaryCount, unsigned *reason)
{
    auto fail = [&](unsigned r) { if (reason) *reason = r; return false; };
    // These are the effective native raster conditions, not asset shader guesses.
    // The ordinary fixed-function caster program writes depth only; alpha may discard
    // a secondary subset, but cannot introduce fragments beyond its input triangles.
    if (!SunActive || !Sun || SunFailed || SunCasterEffect || VertexShader || PixelShader
        || RenderStates[D3DRS_CLIPPLANEENABLE] || RenderStates[D3DRS_FILLMODE] != D3DFILL_SOLID
        || Viewport.X || Viewport.Y || Viewport.Width != Sun->Target.Width || Viewport.Height != Sun->Target.Height
        || Viewport.MinZ != 0.0f || Viewport.MaxZ != 1.0f) return fail(SunRepeatGeometry::State);
    if (!primary || !secondary || !primaryCount || !secondaryCount || primaryCount > 4096 || secondaryCount > 4096)
        return fail(SunRepeatGeometry::Bound);
    auto describe = [](const SunShadow::InstancedCasterRun &run, SunRepeatGeometry::View &view) {
        if (!run.Vertices || !run.Indices) return false;
        auto *vertices = static_cast<PosixVertexBuffer9 *>(run.Vertices);
        auto *indices = static_cast<PosixIndexBuffer9 *>(run.Indices);
        if (vertices->storage().lockCount() || indices->storage().lockCount()) return false;
        view = {vertices, vertices->storage().length(), run.Stride,
            indices->storage().bytes(), indices->storage().length(),
            indices->format() == D3DFMT_INDEX32 ? 4u : 2u, run.StartIndex, run.IndexCount,
            run.CullMode, unsigned(run.DepthFunction), run.Strip};
        return true;
    };
    auto prove = [&](const SunRepeatGeometry::View *first, const SunRepeatGeometry::View *later) {
        const unsigned result = SunRepeatGeometry::ProveFast(first, primaryCount, later, secondaryCount);
        if (reason) *reason = result;
        return result == SunRepeatGeometry::Proven;
    };
    // No descriptor-vector allocation for the ordinary physical 1+1 layout.
    if (primaryCount == 1 && secondaryCount == 1) {
        SunRepeatGeometry::View first, later;
        if (!describe(primary[0], first) || !describe(secondary[0], later)) return fail(SunRepeatGeometry::Format);
        return prove(&first, &later);
    }
    try {
        std::vector<SunRepeatGeometry::View> first(primaryCount), later(secondaryCount);
        for (unsigned i = 0; i < primaryCount; ++i) if (!describe(primary[i], first[i])) return fail(SunRepeatGeometry::Format);
        for (unsigned i = 0; i < secondaryCount; ++i) if (!describe(secondary[i], later[i])) return fail(SunRepeatGeometry::Format);
        return prove(first.data(), later.data());
    } catch (const std::bad_alloc &) { return fail(SunRepeatGeometry::Allocation); }
    catch (ErrorCode error) { if (error != ERROR_OUT_OF_MEMORY) throw; return fail(SunRepeatGeometry::Allocation); }
}

bool PosixDevice9::Draw_Instanced_Sun_Casters(const SunShadow::InstancedCasterRun *runs, unsigned runCount,
    const float *const *worlds, unsigned instanceCount)
{
    if (!SunActive || !Sun || SunFailed || RenderStates[D3DRS_CLIPPLANEENABLE]
        || !runs || !runCount || runCount > 4096 || !worlds || !instanceCount)
        return false;

    const Uint64 start = Timing_Is_Asked() ? SDL_GetTicksNS() : 0;
    auto *vertexShader = Programs->Instanced_Sun_Program(true).Shader;
    auto *pixelShader = Programs->Instanced_Sun_Program(false).Shader;
    if (!vertexShader || !pixelShader) return false;

    RenderUInt32 states[RENDER_STATE_COUNT] = {};
    states[D3DRS_FILLMODE] = RenderStates[D3DRS_FILLMODE];
    states[D3DRS_ZENABLE] = D3DZB_TRUE;
    states[D3DRS_ZWRITEENABLE] = 1;
    states[D3DRS_DEPTHBIAS] = RenderStates[D3DRS_DEPTHBIAS];
    states[D3DRS_SLOPESCALEDEPTHBIAS] = RenderStates[D3DRS_SLOPESCALEDEPTHBIAS];

    std::string refusal;
    std::vector<SdlNativeDrawPacket> packets(runCount);
    Mirrors->Collect_Dead();
    uint64_t batch;
    do {
        batch = Gpu->Batch();
        for (unsigned i = 0; i < runCount; ++i) {
            const auto &run = runs[i];
            if (!run.Vertices || !run.Indices || run.Stride < 3 * sizeof(float) || run.IndexCount < 3
                || (!run.Strip && run.IndexCount % 3 != 0) || !run.InstanceCount
                || run.FirstInstance >= instanceCount || run.InstanceCount > instanceCount - run.FirstInstance
                || (run.DepthFunction != D3DCMP_LESS && run.DepthFunction != D3DCMP_LESSEQUAL)) return false;

            auto *vertices = static_cast<PosixVertexBuffer9 *>(run.Vertices);
            auto *indices = static_cast<PosixIndexBuffer9 *>(run.Indices);
            const unsigned indexSize = indices->format() == D3DFMT_INDEX32 ? 4 : 2;
            if (vertices->storage().lockCount() || indices->storage().lockCount()
                || run.Stride > vertices->storage().length()
                || (uint64_t(run.StartIndex) + run.IndexCount) * indexSize > indices->storage().length()) return false;

            states[D3DRS_CULLMODE] = run.CullMode;
            states[D3DRS_ZFUNC] = run.DepthFunction;
            SdlPipelineKey key;
            if (!Sdl_Pipeline_Key(states, run.Strip ? D3DPT_TRIANGLESTRIP : D3DPT_TRIANGLELIST,
                vertexShader, pixelShader, D3DFVF_XYZ, 0, Sun->Target.DepthFormat, key, refusal)) return false;
            key.ShadowCasterStride = run.Stride;

            auto &packet = packets[i];
            packet.Target = Sun->Target;
            auto &draw = packet.Draw;
            draw.Pipeline = Pipelines->Pipeline(key);
            if (!draw.Pipeline) return false;
            draw.VertexBuffer = Mirrors->Buffer(vertices, vertices->storage(), refusal);
            draw.IndexBuffer = Mirrors->Buffer(indices, indices->storage(), refusal);
            if (!draw.VertexBuffer || !draw.IndexBuffer) return false;
            draw.IndexSize = indexSize;
            draw.First = run.StartIndex;
            draw.Count = run.IndexCount;
            draw.InstanceCount = run.InstanceCount;
            // Match the D3D9 viewport in Gpu_Draw, including the half-pixel offset.
            draw.Viewport[0] = draw.Viewport[1] = 0.5f;
            draw.Viewport[2] = float(Sun->Target.Width);
            draw.Viewport[3] = float(Sun->Target.Height);
            draw.Viewport[5] = 1.0f;
            draw.Scissor[2] = int32_t(Sun->Target.Width);
            draw.Scissor[3] = int32_t(Sun->Target.Height);
        }
        if (Gpu->Flush_Failure_Serial() != Sun->FlushFailureSerial) return false;
        // A mirror update may submit the batch. Mark all the borrowed buffers again in the new batch.
    } while (Gpu->Batch() != batch);

    constexpr unsigned matrixStride = 16 * sizeof(float);
    const uint64_t instanceBytes = uint64_t(instanceCount) * matrixStride;
    if (instanceBytes + Gpu->Stage_Offset_Next() > UINT32_MAX) return false;
    uint32_t offset = 0;
    uint8_t *matrices = Gpu->Stage(uint32_t(instanceBytes), offset);
    const float *view = &Transforms[D3DTS_VIEW]._11;
    const float *projection = &Transforms[D3DTS_PROJECTION]._11;
    float identityWvp[16];
    multiply(view, projection, identityWvp);
    for (unsigned i = 0; i < instanceCount; ++i) {
        const float *world = worlds[i];
        float wvp[16];
        if (world) {
            const float transposed[16] = {
                world[0], world[4], world[8], 0, world[1], world[5], world[9], 0,
                world[2], world[6], world[10], 0, world[3], world[7], world[11], 1,
            };
            float worldView[16];
            multiply(transposed, view, worldView);
            multiply(worldView, projection, wvp);
        }
        std::memcpy(matrices + size_t(i) * matrixStride, world ? wvp : identityWvp, matrixStride);
    }
    for (unsigned i = 0; i < runCount; ++i) {
        packets[i].Draw.InstanceStride = matrixStride;
        packets[i].Draw.InstanceOffset = offset + runs[i].FirstInstance * matrixStride;
    }
    if (!Gpu->Record_Native_Draw_Batch(packets.data(), runCount)) return false;
    DrawsRecorded += runCount;
    if (start) TimingDrawMs += double(SDL_GetTicksNS() - start) / 1.0e6;
    return true;
}
#endif

void PosixDevice9::Update_Sun_Shadow_Matrix()
{
    const float *view = &Transforms[D3DTS_VIEW]._11;
    const float *projection = &Transforms[D3DTS_PROJECTION]._11;
    multiply(view, projection, Sun->ViewProjection);
    // Capture uses the D3D9 viewport displaced by +0.5 pixels. Convert nominal sun
    // clip coordinates to the texel centers actually written by that viewport.
    for (unsigned row=0; row<4; ++row) {
        Sun->ViewProjection[row*4] += Sun->ViewProjection[row*4+3] / Sun->Target.Width;
        Sun->ViewProjection[row*4+1] -= Sun->ViewProjection[row*4+3] / Sun->Target.Height;
    }
}

bool PosixDevice9::Commit_Hardware_Sun_Depth()
{
    if (!Gpu || !SunActive || !Sun || SunFailed || SunSceneExclusions
        || SunShadow::RequestedMode() != SunShadow::Mode::Mapped
        || Sun->HardwareDepthCommitted || DrawsRecorded != Sun->FirstDraw) return false;
    Update_Sun_Shadow_Matrix();
    // Begin's D32 clear stays ahead of the atomically queued merge and raster draws.
    // Queries write a separate R32 texture, so replay needs no intervening submit.
    // Allocation/pipeline changes retain their own reader-flush lifetime barriers.
    const bool recorded = Merge_Hardware_Sun_Depth(Sun->Target, Sun->ViewProjection, false);
    if (Gpu->Flush_Failure_Serial() != Sun->FlushFailureSerial) SunFailed = true;
    const bool committed = recorded && !SunFailed;
    // Native packets preserve the frame target themselves; make the continuation
    // explicit as raster casters must load and min-compose with this same attachment.
    Gpu->Set_Target(Sun->Target);
    Sun->HardwareDepthCommitted = committed;
    if (committed) std::memcpy(Sun->CommittedViewProjection, Sun->ViewProjection, sizeof(Sun->ViewProjection));
    return committed;
}

bool PosixDevice9::End_Sun_Shadow(bool *submission_ok)
{
    if (submission_ok) *submission_ok = false;
    if (!SunActive || !Sun) return false;
    Update_Sun_Shadow_Matrix();
    if (Sun->HardwareDepthCommitted) {
        const bool exact = std::memcmp(Sun->CommittedViewProjection, Sun->ViewProjection,
            sizeof(Sun->ViewProjection)) == 0;
        // Omitted casters are valid only for the committed matrix. No receiver has
        // sampled yet: refuse mapped ownership and retain the full volume fallback.
        if (!exact) {
            SunFailed = true;
            std::fprintf(stderr, "HardwareRaySun: committed sun matrix changed before End; volume fallback\n");
        }
        static const bool verify = [] {
            const char *value = std::getenv("ZH_HARDWARE_SUN_VERIFY_MATRIX");
            return value && std::strcmp(value, "1") == 0;
        }();
        if (verify) {
            static unsigned reports = 0;
            if (++reports == 1 || reports % 120 == 0)
                std::fprintf(stderr, "HardwareRaySun: pre-commit/End matrix agreement=%s\n", exact ? "exact" : "FAILED");
        }
    }
    Sun->Draws = DrawsRecorded - Sun->FirstDraw;
    // Submission failure must reach the stencil fallback before the engine decides who owns shadows.
    const bool submitted = Gpu->Flush();
    // Flush consumes failed recorded/submitted batches. A successful final flush
    // cannot hide an earlier failure that lost the queued clear or native merge.
    const bool flush_failed = Gpu->Flush_Failure_Serial() != Sun->FlushFailureSerial;
    if (flush_failed) SunFailed = true;
    SunActive = false;
    SunCasterEffect = DRAW_EFFECT_NONE;
    Sun->Restore(*this);
    SdlTarget scene;
    std::string error;
    const bool restored = Resolve_Target(scene, error);
    if (restored) Gpu->Set_Target(scene);
    // Reset can proceed after submission even when the shadow capture is unusable.
    if (submission_ok) *submission_ok = submitted && !flush_failed;
    // Direct-device callers may still use the additive path. The engine commits
    // before selecting casters; never merge its static depth twice at End.
    if (submitted && restored && !SunFailed && !Sun->HardwareDepthCommitted)
        Merge_Hardware_Sun_Depth(Sun->Target, Sun->ViewProjection);
    SunReady = submitted && restored && !SunFailed;
    if (!SunReady) Clear_Hardware_Sun();
    return SunReady;
}

void PosixDevice9::Clear_Sun_Shadow()
{
    if (SunActive) End_Sun_Shadow();
    SunReady = false;
}

bool PosixDevice9::Fill_Sun_Smoke(const float *casters, unsigned count, float strength)
{
    if (!Gpu || SunActive || SunSceneExclusions) return false;
    if (Sun) Sun->SmokeFilled = false;
    if (!casters || !count) return Gpu->Fill_Sun_Smoke(nullptr,nullptr,0);
    if (!Sun || !SunReady || SunShadow::RequestedMode()!=SunShadow::Mode::Mapped
        || !std::isfinite(strength) || strength<0 || strength>1) return false;
    if (!Gpu->Fill_Sun_Smoke(Sun->ViewProjection,casters,count)) return false;
    Sun->SmokeFilled = Gpu->Sun_Smoke_Texture()!=nullptr;
    Sun->SmokeStrength = strength;
    return true;
}

void PosixDevice9::Set_Sun_Caster_Effect(unsigned effect, const float parameters[4])
{
    // Cosmetic model state and its colour capture are separate. This pass implements
    // only the cloak's shadow coverage, independently of ordinary model admission.
    SunCasterEffect = SunActive && effect==DRAW_EFFECT_CLOAK_SHADOW ? effect : DRAW_EFFECT_NONE;
    // w is twice the share of texels kept (W3DVolumetricShadow.cpp), so 2 is the whole shadow.
    SunCasterOpacity = parameters && std::isfinite(parameters[3]) ? std::max(0.0f,std::min(2.0f,parameters[3])) : 1.0f;
    // xy is the map's corner texel (effect_cloak_shadow), which keeps the noise on the world as the box steps.
    for (int i = 0; i < 2; ++i)
        SunCasterCorner[i] = parameters && std::isfinite(parameters[i]) ? parameters[i] : 0.0f;
}

void PosixDevice9::Get_Sun_Caster_Effect(unsigned &effect, float parameters[4]) const
{
    effect = SunActive ? SunCasterEffect : DRAW_EFFECT_NONE;
    std::fill(parameters, parameters + 4, 0.0f);
    if (effect != DRAW_EFFECT_NONE) {
        parameters[0] = SunCasterCorner[0];
        parameters[1] = SunCasterCorner[1];
        parameters[3] = SunCasterOpacity;
    }
}

bool PosixDevice9::Read_Sun_Shadow(std::vector<float> &depth)
{
    depth.clear();
    return SunReady && Sun && Gpu->Read_Depth(Sun->Target.Depth, Sun->Target.Width, Sun->Target.Height, depth);
}

std::string PosixDevice9::Sun_Shadow_Report()
{
    std::vector<float> depth;
    if (!Read_Sun_Shadow(depth)) return "SDL sun capture unavailable" +
        (SunReceiverFailure.empty() ? std::string() : "; legacy fallback: " + SunReceiverFailure);
    unsigned covered=0;
    float nearest=1.0f, farthest=0.0f;
    for (float d : depth) if (d < 1.0f) {
        ++covered; nearest=std::min(nearest,d); farthest=std::max(farthest,d);
    }
    // Optional inspection of the latest report's map. Never read back or write files
    // in ordinary rendering; this path is reached only by the explicit report.
    if (const char *path = std::getenv("ZH_SUN_SHADOW_DEPTH_DUMP")) {
        if (FILE *file = std::fopen(path,"wb")) {
            std::fprintf(file,"P5\n# Row-vector world-to-shadow-clip matrix:");
            for (float value : Sun->ViewProjection) std::fprintf(file," %.9g",value);
            std::fprintf(file,"\n%u %u\n65535\n",Sun->Target.Width,Sun->Target.Height);
            std::vector<unsigned char> pixels(depth.size()*2);
            for (size_t i=0; i<depth.size(); ++i) {
                const float d = std::isfinite(depth[i]) ? std::max(0.0f,std::min(1.0f,depth[i])) : 1.0f;
                const unsigned value = unsigned(d*65535.0f+0.5f);
                pixels[2*i] = static_cast<unsigned char>(value>>8);
                pixels[2*i+1] = static_cast<unsigned char>(value&255);
            }
            const bool written = std::fwrite(pixels.data(),1,pixels.size(),file) == pixels.size();
            const int closed = std::fclose(file);
            if (!written || closed) std::fprintf(stderr,"SunShadow: depth dump write failed\n");
        } else std::fprintf(stderr,"SunShadow: depth dump open failed\n");
    }
    char line[360];
    std::snprintf(line,sizeof(line),"SDL sun %ux%u, %u draws, %u/%zu texels occupied, depth %.6f..%.6f, receiving=%u, cumulative receivers solid=%llu ground=%llu",
        Sun->Target.Width,Sun->Target.Height,Sun->Draws,covered,depth.size(),nearest,farthest,
        unsigned(Sun->Receiving && SunReceiverFailure.empty()),(unsigned long long)SunSolidReceivers,(unsigned long long)SunGroundReceivers);
    return std::string(line)+", smoke casters="+std::to_string(Sun->SmokeFilled ? Gpu->Sun_Smoke_Count() : 0)
        +", cumulative camera-space="+std::to_string(SunCameraReceivers)
        +" alpha="+std::to_string(SunAlphaReceivers)+" cloak casters="+std::to_string(SunCloakCasters);
}

bool PosixDevice9::Set_Sun_Shadow_Parameters(float bias, float strength, float widest, float narrowest,
    float texelsPerGap, float unitsPerDepth, float skyFill)
{
    if (!Sun || SunSceneExclusions || !SunReceiverFailure.empty()) return false;
    Sun->Receiving = false;
    if (!SunReady || SunActive || SunShadow::RequestedMode() != SunShadow::Mode::Mapped) return false;
    const float numbers[] = {bias,strength,widest,narrowest,texelsPerGap,unitsPerDepth,skyFill};
    for (float value : numbers) if (!std::isfinite(value)) return false;
    if (bias<0 || strength<0 || strength>1 || narrowest<0 || widest<narrowest || texelsPerGap<0
        || unitsPerDepth<=0 || skyFill<0 || skyFill>1 || !Viewport.Width || !Viewport.Height) return false;
    std::string error;
    if (!Resolve_Target(Sun->Scene,error) || !Sun->Scene.Colour || !Sun->Scene.Depth) return false;
    float sceneClip[16], inverse[16];
    multiply(&Transforms[D3DTS_VIEW]._11,&Transforms[D3DTS_PROJECTION]._11,sceneClip);
    if (!render_inverse(sceneClip,inverse)) return false;
    std::memcpy(Sun->WorldFromClip,inverse,sizeof(inverse));
    multiply(inverse,Sun->ViewProjection,Sun->FromClip);
    const float depthRange = Viewport.MaxZ - Viewport.MinZ;
    if (depthRange <= 1e-8f) return false;
    for (unsigned col=0; col<4; ++col) {
        const float z = Sun->FromClip[8+col] / depthRange;
        Sun->FromClip[12+col] -= Viewport.MinZ*z;
        Sun->FromClip[8+col] = z;
    }
    RenderUInt32 sampler[SAMPLER_STATE_COUNT] = {};
    sampler[D3DSAMP_ADDRESSU] = sampler[D3DSAMP_ADDRESSV] = sampler[D3DSAMP_ADDRESSW] = D3DTADDRESS_CLAMP;
    sampler[D3DSAMP_MINFILTER] = sampler[D3DSAMP_MAGFILTER] = D3DTEXF_POINT;
    sampler[D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
    sampler[D3DSAMP_MAXANISOTROPY] = 1;
    Sun->Sampler = Samplers->Sampler(sampler);
    if (!Sun->Sampler) return false;
    Sun->SceneGeneration = SunSceneGeneration;
    Sun->SceneView = Transforms[D3DTS_VIEW];
    Sun->SceneProjection = Transforms[D3DTS_PROJECTION];
    Sun->SceneViewport = Viewport;
    const float parameters[] = {1.0f/Sun->Target.Width,bias,strength,widest};
    const float softness[] = {narrowest,texelsPerGap,unitsPerDepth,skyFill};
    std::memcpy(Sun->Parameters,parameters,sizeof(parameters));
    std::memcpy(Sun->Softness,softness,sizeof(softness));
    Sun->Receiving = true;
    return true;
}

void PosixDevice9::Fail_Sun_Receiver(const char *reason)
{
    if (!SunReceiverFailure.empty()) return;
    SunReceiverFailure = reason;
    const bool drawn = SunSolidReceivers + SunGroundReceivers != SunReceiversAtSceneStart;
    // Already-submitted mapped draws cannot be undone here. Do not add stencil
    // darkening over them; retain this scene's ownership and use legacy next scene.
    if (Sun && !drawn) Sun->Receiving = false;
    fprintf(stderr,"SunShadow: receiver failure (%s); ordinary draw retry, legacy shadows %s\n",
        reason,drawn ? "from next scene" : "in this scene");
    // Failed program/pipeline keys remain cached, so the latch lasts for the device.
}

bool PosixDevice9::Sun_Camera_Space() const
{
    static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    return Transforms[D3DTS_PROJECTION]._34!=0
        && std::memcmp(&Transforms[D3DTS_VIEW],identity,sizeof(identity))==0;
}

bool PosixDevice9::Sun_Receives_Target(const SdlTarget &target) const
{
    return Sun && SunReady && Sun->Receiving && !SunActive && !SunSceneExclusions
        && SunShadow::RequestedMode() == SunShadow::Mode::Mapped
        && target.Colour == Sun->Scene.Colour && target.Depth == Sun->Scene.Depth
        && target.Width == Sun->Scene.Width && target.Height == Sun->Scene.Height
        && std::memcmp(&Viewport,&Sun->SceneViewport,sizeof(Viewport)) == 0
        && (Sun_Camera_Space() || std::memcmp(&Transforms[D3DTS_VIEW],&Sun->SceneView,sizeof(D3DMATRIX)) == 0)
        && std::memcmp(&Transforms[D3DTS_PROJECTION],&Sun->SceneProjection,sizeof(D3DMATRIX)) == 0;
}

bool PosixDevice9::Sun_Receives_View()
{
    if (!Gpu || !Sun || !SunReady || !SunReceiverFailure.empty()) return false;
    SdlTarget target;
    std::string error;
    return Resolve_Target(target,error) && Sun_Receives_Target(target);
}

bool PosixDevice9::Enter_Sun_Scene(bool eligible)
{
    const bool owns = eligible && SunSceneDepth == 0;
    ++SunSceneDepth;
    if (owns) {
        Clear_Hardware_Sun();
        Clear_Sun_Shadow();
        SunReceiversAtSceneStart = SunSolidReceivers + SunGroundReceivers;
        ++SunSceneGeneration;
        TerrainLighting.Committed = false;
    } else ++SunSceneExclusions;
    return owns;
}

void PosixDevice9::Leave_Sun_Scene(bool eligible)
{
    if (!SunSceneDepth) return;
    if (!eligible && SunSceneExclusions) --SunSceneExclusions;
    --SunSceneDepth;
    if (eligible) {
        Clear_Hardware_Sun();
        TerrainLighting.Committed = false;
        Clear_Sun_Shadow(); // recorded draws already own their constants/bindings
    }
}

bool PosixDevice9::Sun_Owns_Scene_Shadows()
{
    SdlTarget target;
    std::string error;
    if (!SunSceneDepth) // direct-device callers retain the same late-failure rule
        return Gpu && Sun && SunReady && Resolve_Target(target,error) && Sun_Receives_Target(target);
    return Sun && SunReady && Sun->Receiving && !SunActive && !SunSceneExclusions
        && Sun->SceneGeneration == SunSceneGeneration
        && SunShadow::RequestedMode() == SunShadow::Mode::Mapped
        && Resolve_Target(target,error)
        && target.Colour == Sun->Scene.Colour && target.Depth == Sun->Scene.Depth
        && target.Width == Sun->Scene.Width && target.Height == Sun->Scene.Height
        && std::memcmp(&Viewport,&Sun->SceneViewport,sizeof(Viewport)) == 0;
}

void PosixDevice9::Exclude_Sun_Receivers(bool exclude)
{
    if (exclude) ++SunExclusions;
    else if (SunExclusions) --SunExclusions;
}

bool PosixDevice9::Sun_Receiving(int vertexProgram, int pixelProgram, const SdlTarget &target) const
{
    const bool water = pixelProgram==ENGINE_SHADER_WATER_TRAPEZOID || pixelProgram==ENGINE_SHADER_WATER_RIVER
        || EngineShader_Reads_Scene_Depth(static_cast<EngineShaderProgram>(pixelProgram));
    if (EmissiveDraw || SunExclusions || (ShoreActive && !water) || !SunReceiverFailure.empty() || !Sun_Receives_Target(target) || (FVF & D3DFVF_XYZRHW)
        || !RenderStates[D3DRS_ZENABLE] || RenderStates[D3DRS_FILLMODE] != D3DFILL_SOLID
        || (RenderStates[D3DRS_COLORWRITEENABLE] & 7u) != 7u) return false;
    const bool ground = EngineShader_Paints_Ground(static_cast<EngineShaderProgram>(pixelProgram));
    if (pixelProgram != ENGINE_SHADER_NONE && !ground && !water) return false;
    if (vertexProgram != ENGINE_SHADER_NONE && vertexProgram != ENGINE_SHADER_TREES
        && vertexProgram != ENGINE_SHADER_GRASS) return false;
    // Match Windows: ordinary alpha surfaces/particles receive even without depth writes.
    // Additive light and multiplicative overlays retain their authored contribution.
    if (RenderStates[D3DRS_ALPHABLENDENABLE]) {
        const unsigned source=RenderStates[D3DRS_SRCBLEND], destination=RenderStates[D3DRS_DESTBLEND];
        if (source==D3DBLEND_ONE || destination==D3DBLEND_ONE || source==D3DBLEND_DESTCOLOR
            || destination==D3DBLEND_DESTCOLOR || destination==D3DBLEND_SRCCOLOR
            || destination==D3DBLEND_INVSRCCOLOR) return false;
    }
    return true;
}

bool PosixDevice9::Commit_Terrain_Lighting()
{
    if (!Gpu || SunActive || SunSceneExclusions) return false;
    SdlTarget target={};std::string error;
    if (!Resolve_Target(target,error)) return false;
    auto &policy=TerrainLighting;
    const bool same=policy.Committed && policy.Scene==SunSceneGeneration && policy.Frame==Gpu->Scene_Frame() && policy.Generation==Gpu->Scene_Generation()
        && policy.Colour==target.Colour && policy.Depth==target.Depth && policy.Width==target.Width && policy.Height==target.Height
        && !std::memcmp(&policy.View,&Transforms[D3DTS_VIEW],sizeof(policy.View))
        && !std::memcmp(&policy.Projection,&Transforms[D3DTS_PROJECTION],sizeof(policy.Projection))
        && !std::memcmp(&policy.Viewport,&Viewport,sizeof(Viewport));
    if (same) return policy.Pixel;
    policy={};policy.Committed=true;policy.Scene=SunSceneGeneration;policy.Frame=Gpu->Scene_Frame();policy.Generation=Gpu->Scene_Generation();
    policy.Colour=target.Colour;policy.Depth=target.Depth;policy.Width=target.Width;policy.Height=target.Height;
    policy.View=Transforms[D3DTS_VIEW];policy.Projection=Transforms[D3DTS_PROJECTION];policy.Viewport=Viewport;
    policy.Pixel=SunReceiverFailure.empty() && Sun_Receives_Target(target);
    if (policy.Pixel) {
        std::memcpy(policy.WorldFromClip,Sun->WorldFromClip,sizeof(policy.WorldFromClip));
        policy.ShadowViewport[0]=1.0f/Viewport.Width;policy.ShadowViewport[1]=1.0f/Viewport.Height;
        policy.ShadowViewport[2]=Viewport.X+.5f;policy.ShadowViewport[3]=Viewport.Y+.5f;
    }
    return policy.Pixel;
}

bool PosixDevice9::Terrain_Lighting_Receives(int pixelProgram,const SdlTarget &target) const
{
    const auto &policy=TerrainLighting;
    if (!Gpu || !policy.Committed || !policy.Pixel || policy.Scene!=SunSceneGeneration || policy.Frame!=Gpu->Scene_Frame() || policy.Generation!=Gpu->Scene_Generation()
        || SunActive || SunSceneExclusions || SunExclusions || EmissiveDraw
        || !EngineShader_Paints_Ground(static_cast<EngineShaderProgram>(pixelProgram))
        || !RenderStates[D3DRS_ZENABLE] || RenderStates[D3DRS_FILLMODE]!=D3DFILL_SOLID
        || (RenderStates[D3DRS_COLORWRITEENABLE]&7u)!=7u) return false;
    if (RenderStates[D3DRS_ALPHABLENDENABLE]
        && (RenderStates[D3DRS_SRCBLEND]!=D3DBLEND_SRCALPHA || RenderStates[D3DRS_DESTBLEND]!=D3DBLEND_INVSRCALPHA)) return false;
    return policy.Colour==target.Colour && policy.Depth==target.Depth && policy.Width==target.Width && policy.Height==target.Height
        && !std::memcmp(&policy.View,&Transforms[D3DTS_VIEW],sizeof(policy.View))
        && !std::memcmp(&policy.Projection,&Transforms[D3DTS_PROJECTION],sizeof(policy.Projection))
        && !std::memcmp(&policy.Viewport,&Viewport,sizeof(Viewport));
}
void PosixDevice9::Build_Terrain_Light_View(SdlEnginePixelConstants &constants) const
{
    std::memcpy(constants.WorldFromClip,TerrainLighting.WorldFromClip,sizeof(constants.WorldFromClip));
    std::memcpy(constants.ShadowViewport,TerrainLighting.ShadowViewport,sizeof(constants.ShadowViewport));
}

void PosixDevice9::Build_Sun_Constants(SdlEnginePixelConstants &constants) const
{
    std::memcpy(constants.ShadowFromClip,Sun->FromClip,sizeof(Sun->FromClip));
    std::memcpy(constants.ShadowParameters,Sun->Parameters,sizeof(Sun->Parameters));
    std::memcpy(constants.ShadowSoftness,Sun->Softness,sizeof(Sun->Softness));
    constants.ShadowViewport[0] = 1.0f/Viewport.Width;
    constants.ShadowViewport[1] = 1.0f/Viewport.Height;
    constants.ShadowViewport[2] = Viewport.X+0.5f;
    constants.ShadowViewport[3] = Viewport.Y+0.5f;
    constants.VolumeParameters[0] = Sun->SmokeFilled ? Sun->SmokeStrength : 0;
    constants.VolumeParameters[1] = Sun->SmokeFilled ? SunSmoke::SelfGain : 0;
    constants.VolumeParameters[2] = Sun_Camera_Space() ? 1 : 0;
    constants.VolumeParameters[3] = SunSmoke::SelfCurve;
    std::memcpy(constants.WorldFromClip,Sun->WorldFromClip,sizeof(Sun->WorldFromClip));
}
bool PosixDevice9::Read_Sun_Post_View(SDL_GPUTexture *&texture, float sunFromWorld[16], float &bias, float &strength)
{
    texture = nullptr; bias = strength = 0;
    // Match receiver admission, including the exact active scene/target. Shafts use
    // the same effective map whether the hardware query succeeded or fell back.
    if (!sunFromWorld || !Sun_Receives_View()) return false;
    texture = Sun->Target.Depth;
    std::memcpy(sunFromWorld, Sun->ViewProjection, sizeof(Sun->ViewProjection));
    bias = Sun->Parameters[1]; strength = Sun->Parameters[2];
    return texture != nullptr;
}

SDL_GPUTexture *PosixDevice9::Sun_Texture() const { return Sun ? Sun->Target.Depth : nullptr; }
SDL_GPUSampler *PosixDevice9::Sun_Sampler() const { return Sun ? Sun->Sampler : nullptr; }

namespace SunShadow {
bool FillSmoke(IDirect3DDevice9 *d,const float *c,unsigned n,float s) { return d && static_cast<PosixDevice9*>(d)->Fill_Sun_Smoke(c,n,s); }
bool CasterEffects(IDirect3DDevice9 *d) { return d && static_cast<PosixDevice9*>(d)->Get_Gpu(); }
void SetCasterEffect(IDirect3DDevice9 *d,unsigned e,const float p[4]) { if(d) static_cast<PosixDevice9*>(d)->Set_Sun_Caster_Effect(e,p); }
CasterEffect GetCasterEffect(IDirect3DDevice9 *d) {
    CasterEffect effect;
    if (d) static_cast<PosixDevice9*>(d)->Get_Sun_Caster_Effect(effect.Effect, effect.Parameters);
    return effect;
}
void SetSmokeGlow(IDirect3DDevice9 *d,bool g) { if(d) static_cast<PosixDevice9*>(d)->Set_Smoke_Glow(g); }
bool Begin(IDirect3DDevice9 *device, unsigned size)
{
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
    return device && static_cast<PosixDevice9 *>(device)->Begin_Sun_Shadow(size);
#else
    return false; // Preserve the existing macOS scene shadows.
#endif
}
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
bool RedundantCasterGeometry(IDirect3DDevice9 *device, const InstancedCasterRun *primary, unsigned primaryCount,
    const InstancedCasterRun *secondary, unsigned secondaryCount, unsigned *reason)
{
    return device && static_cast<PosixDevice9 *>(device)->Prove_Redundant_Sun_Geometry(primary, primaryCount, secondary, secondaryCount, reason);
}
bool DrawInstancedCasters(IDirect3DDevice9 *device, const InstancedCasterRun *runs, unsigned runCount,
    const float *const *worlds, unsigned instanceCount)
{
    return device && static_cast<PosixDevice9 *>(device)->Draw_Instanced_Sun_Casters(runs, runCount, worlds, instanceCount);
}
#endif
bool End(IDirect3DDevice9 *d) { return d && static_cast<PosixDevice9*>(d)->End_Sun_Shadow(); }
void Clear(IDirect3DDevice9 *d) {
    // A nested view's renderShadowMap starts with Clear, even when Begin will be
    // refused. Leave the owning scene's map intact; reset/destruction clear directly.
    if (d && !static_cast<PosixDevice9*>(d)->Sun_Scene_Excluded())
        static_cast<PosixDevice9*>(d)->Clear_Sun_Shadow();
}
bool Parameters(IDirect3DDevice9 *d,float b,float s,float w,float n,float t,float u,float f) {
    return d && static_cast<PosixDevice9*>(d)->Set_Sun_Shadow_Parameters(b,s,w,n,t,u,f);
}
bool ReceivesView(IDirect3DDevice9 *d) { return d && static_cast<PosixDevice9*>(d)->Sun_Receives_View(); }
bool OwnsSceneShadows(IDirect3DDevice9 *d) { return d && static_cast<PosixDevice9*>(d)->Sun_Owns_Scene_Shadows(); }
bool EnterScene(IDirect3DDevice9 *d,bool eligible) { return d && static_cast<PosixDevice9*>(d)->Enter_Sun_Scene(eligible); }
void LeaveScene(IDirect3DDevice9 *d,bool eligible) { if (d) static_cast<PosixDevice9*>(d)->Leave_Sun_Scene(eligible); }
void ExcludeReceivers(IDirect3DDevice9 *d,bool exclude) { if (d) static_cast<PosixDevice9*>(d)->Exclude_Sun_Receivers(exclude); }
bool ReceiversExcluded(IDirect3DDevice9 *d) { return d && static_cast<PosixDevice9*>(d)->Sun_Receivers_Excluded(); }
std::string Report(IDirect3DDevice9 *d) { return d ? static_cast<PosixDevice9*>(d)->Sun_Shadow_Report() : "no device"; }
}
