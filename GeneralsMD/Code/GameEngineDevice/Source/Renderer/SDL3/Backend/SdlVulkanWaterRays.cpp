// Ray-query scene lifetime and recording for the SDL Vulkan backend.
#include "SdlWaterPathResources.h"
#include "SDL_gpu_vulkan_rayquery.h"
#include "Platform/WaterHardwareReflectionShader.h"
#include "Platform/WaterHardwarePathTracingShader.h"
#include "sdl3shadercompile.h"
#include <cstring>

bool SdlGpuFrame::PathResources::RetireHardware(SDL_GPUDevice *device) const
{
    return (!HardwareScene && !HardwarePathScene && !HardwareFence)
        || ZHR_SDLRayWaitForRetirement(device) != ZHR_SDLRAY_RETIRE_REFUSED;
}

void SdlGpuFrame::PathResources::DestroyHardwareScenes()
{
    if (HardwareScene) ZHR_SDLRayDestroySceneAfterRetirement(HardwareScene);
    if (HardwarePathScene) ZHR_SDLRayDestroySceneAfterRetirement(HardwarePathScene);
}

bool SdlGpuFrame::PathResources::RetryHardware(SDL_GPUDevice *device, bool hardwarePath)
{
    ZHR_SDLRayScene *&retired = hardwarePath ? HardwarePathScene : HardwareScene;
    if (retired || HardwareFence) {
        const auto retirement = ZHR_SDLRayWaitForRetirement(device);
        if (retirement == ZHR_SDLRAY_RETIRE_REFUSED) return false;
        if (HardwareFence) { SDL_ReleaseGPUFence(device, HardwareFence); HardwareFence = nullptr; }
        ZHR_SDLRayDestroySceneAfterRetirement(retired); retired = nullptr;
        (hardwarePath ? HardwarePathGeometryEpoch : HardwareGeometryEpoch) = 0;
        if (retirement == ZHR_SDLRAY_RETIRE_DEVICE_LOST) {
            HardwareDeviceLost = true;
            return false;
        }
    }
    return true;
}

SdlGpuFrame::PathResources::SceneResult SdlGpuFrame::PathResources::PrepareHardwareScene(
    SDL_GPUDevice *device, bool hardwarePath, uint64_t revision, bool profile, std::string &error)
{
    using namespace WaterPathTracing;
    ZHR_SDLRayScene *&nativeScene = hardwarePath ? HardwarePathScene : HardwareScene;
    uint64_t &nativeEpoch = hardwarePath ? HardwarePathGeometryEpoch : HardwareGeometryEpoch;
    std::vector<unsigned char> &nativeSpirv = hardwarePath ? HardwarePathSpirv : HardwareSpirv;
    unsigned &nativeBuilds = hardwarePath ? HardwarePathBuilds : HardwareBuilds;
    unsigned &nativeCreates = hardwarePath ? HardwarePathCreates : HardwareCreates;
    unsigned &nativeUpdates = hardwarePath ? HardwarePathUpdates : HardwareUpdates;
    unsigned &nativeSkips = hardwarePath ? HardwarePathSkips : HardwareSkips;
    if (nativeScene && nativeEpoch == PackedGeometryEpoch) return SceneResult::Ready;

    if (Scene.triangles.empty()) {
        // No capture is published for degenerate-only geometry. Retain the native
        // pipeline/AS allocation for a later valid packet without a device-wide idle.
        nativeEpoch = 0;
        Ready = false; Samples = 0;
        return SceneResult::Empty;
    }
    const Uint64 packingStart = profile ? SDL_GetTicksNS() : 0;
    auto &positions = NativePositions;
    auto &indices = NativeIndices;
    bool staticChanged = false, dynamicChanged = false;
    ZHR_SDLRayMeshView staticMesh{}, dynamicMesh{};
    if (hardwarePath) {
        // PackLinear drops degenerates while preserving source order. The TLAS
        // dynamic base is this packed count, never the original source count.
        const size_t staticCount = Scene.LinearStaticTriangleCount();
        if (nativeScene && nativeEpoch && Scene.LinearStaticGeometryReused()
            && StaticMesh.Indices.size()==staticCount*3) ++StaticNativePackSkips;
        else staticChanged = StaticMesh.Pack(Scene.triangles, 0, staticCount);
        dynamicChanged = DynamicMesh.Pack(Scene.triangles, staticCount, Scene.triangles.size() - staticCount);
        const auto meshView = [](const PathResources::NativeMesh &mesh) {
            return ZHR_SDLRayMeshView{mesh.Positions.data(), Uint32(mesh.Indices.size()),
                mesh.Indices.data(), Uint32(mesh.Indices.size())};
        };
        staticMesh = meshView(StaticMesh); dynamicMesh = meshView(DynamicMesh);
    } else {
        positions.clear(); positions.reserve(Scene.triangles.size() * 9);
        const size_t indexCount = Scene.triangles.size() * 3;
        if (indices.size() != indexCount) {
            indices.resize(indexCount);
            for (size_t i = 0; i < indexCount; ++i) indices[i] = uint32_t(i);
        }
        for (const Triangle &triangle : Scene.triangles) for (Vec3 vertex : {triangle.a, triangle.b, triangle.c})
            positions.insert(positions.end(), {vertex.x, vertex.y, vertex.z});
    }
    if (profile) Profile.NativePackMs += double(SDL_GetTicksNS() - packingStart) * 1e-6;
    bool changed = true;
    if (!nativeScene) {
        if (nativeSpirv.empty() &&
            !SDL3_Compile_Ray_Query_GLSL(hardwarePath ? HardwarePathQuerySource() : HardwareQuerySource(), nativeSpirv, error))
            return SceneResult::Failed;
        const Uint64 start = profile ? SDL_GetTicksNS() : 0;
        nativeScene = hardwarePath
            ? ZHR_SDLRayCreateWaterPathSplitScene(device, &staticMesh, &dynamicMesh,
                nativeSpirv.data(), nativeSpirv.size())
            : ZHR_SDLRayCreateWaterScene(device, positions.data(), uint32_t(indices.size()),
                indices.data(), uint32_t(indices.size()), nativeSpirv.data(), nativeSpirv.size());
        if (profile) { ++Profile.NativeCreates; Profile.NativeCreateMs += double(SDL_GetTicksNS() - start) * 1e-6; }
        if (!nativeScene) { error = SDL_GetError(); return SceneResult::Failed; }
        ++nativeCreates;
        staticChanged = !StaticMesh.Indices.empty();
        dynamicChanged = !DynamicMesh.Indices.empty();
    } else {
        const Uint64 start = profile ? SDL_GetTicksNS() : 0;
        const bool updated = hardwarePath
            ? ZHR_SDLRayUpdateWaterPathSplitScene(nativeScene,
                staticChanged ? &staticMesh : nullptr, dynamicChanged ? &dynamicMesh : nullptr,
                &staticChanged, &dynamicChanged)
            : ZHR_SDLRayUpdateScene(nativeScene, positions.data(), uint32_t(indices.size()),
                indices.data(), uint32_t(indices.size()), &changed);
        if (profile) { ++Profile.NativeUpdates; Profile.NativeUpdateMs += double(SDL_GetTicksNS() - start) * 1e-6; }
        if (!updated) { error = SDL_GetError(); return SceneResult::Failed; } // Native scene is retired only by safe teardown.
        ++nativeUpdates;
        if (hardwarePath) changed = staticChanged || dynamicChanged;
        if (!changed) { ++nativeSkips; if (profile) ++Profile.GeometrySkips; }
    }
    if (hardwarePath) {
        if (staticChanged && !StaticMesh.Indices.empty()) ++StaticBuilds;
        else if (!staticChanged && !StaticMesh.Indices.empty()) ++StaticReuses;
        if (dynamicChanged && !DynamicMesh.Indices.empty()) ++DynamicBuilds;
        else if (!dynamicChanged && !DynamicMesh.Indices.empty()) ++DynamicReuses;
    }
    nativeEpoch = PackedGeometryEpoch;
    if (changed) ++nativeBuilds;
    HardwareLogged = false;
    std::fprintf(stderr, "%s: revision=%llu packed-triangles=%zu AS-builds=%u native-pipeline-creates=%u updates=%u unchanged-skips=%u %s\n",
        hardwarePath ? "HardwareWaterPathTracing" : "HardwareWaterReflections",
        (unsigned long long)revision, Scene.triangles.size(), nativeBuilds, nativeCreates, nativeUpdates, nativeSkips,
        hardwarePath ? "primary+sun+continuation queries" : "one-bounce, no shadow rays");
    return SceneResult::Ready;
}

bool SdlGpuFrame::PathResources::RecordHardware(SDL_GPUCommandBuffer *commands, bool hardwarePath,
    const WaterPathTracing::Uniforms &constants, const WaterPathTracing::View &view, unsigned captureSize) const
{
    if (hardwarePath) {
        ZHR_SDLRayWaterPathParams params = {};
        static_assert(sizeof(params) == 112, "water path-query push constant ABI");
        std::memcpy(params.OriginWater, &constants.originWater, 4 * sizeof(float));
        std::memcpy(params.RayTopLeft, &constants.rayTopLeft, 4 * sizeof(float));
        std::memcpy(params.RayDx, &constants.rayDx, 4 * sizeof(float));
        std::memcpy(params.RayDy, &constants.rayDy, 4 * sizeof(float));
        std::memcpy(params.SunDirection, &constants.sunDirection, 4 * sizeof(float));
        params.SunDirection[3] = view.sunRadiance.x > 0 || view.sunRadiance.y > 0 || view.sunRadiance.z > 0;
        params.maxDistance = view.maxDistance; params.shadowDistance = view.shadowDistance;
        params.secondaryDistance = view.secondaryDistance; params.epsilon = constants.output.z;
        params.sampleIndex = Samples;
        if (!ZHR_SDLRayRecordWaterPath(HardwarePathScene, commands, Triangles,
            HardwareHits, HardwareTransport, captureSize, captureSize, &params)) return false;
    } else {
        ZHR_SDLRayWaterParams params = {};
        static_assert(sizeof(params) == 80, "water ray-query push constant ABI");
        std::memcpy(params.OriginWater, &constants.originWater, 4 * sizeof(float));
        std::memcpy(params.RayTopLeft, &constants.rayTopLeft, 4 * sizeof(float));
        std::memcpy(params.RayDx, &constants.rayDx, 4 * sizeof(float));
        std::memcpy(params.RayDy, &constants.rayDy, 4 * sizeof(float));
        params.maxDistance = view.maxDistance;
        if (!ZHR_SDLRayRecordWater(HardwareScene, commands, HardwareHits, captureSize, captureSize, &params))
            return false;
    }
    return true;
}

void SdlGpuFrame::PathResources::AppendHardwareStats(std::ostream &report) const
{
    ZHR_SDLRayScene *nativeScene = UsingHardwarePath ? HardwarePathScene : HardwareScene;
    if (UsingHardware && nativeScene) {
        ZHR_SDLRayWaterStorageStats storage{};
        if (ZHR_SDLRayGetWaterStorageStats(nativeScene, &storage)) {
            report << ", geometry allocations=" << storage.dynamicAllocations
                << ", geometry count reuses=" << storage.dynamicCountReuses
                << ", geometry reserve fallbacks=" << storage.reserveFallbacks
                << ", geometry active triangles=" << storage.activePrimitives
                << ", geometry triangle capacity=" << storage.primitiveCapacity
                << ", geometry allocation bytes=" << storage.allocationBytes;
            if (UsingHardwarePath)
                report << ", dynamic AS builds=" << storage.dynamicFullBuilds
                    << ", dynamic AS refits=" << storage.dynamicRefits
                    << ", dynamic periodic builds=" << storage.dynamicPeriodicBuilds
                    << ", dynamic pressure builds=" << storage.dynamicPressureBuilds
                    << ", dynamic refit ineligible=" << storage.refitIneligibleFallbacks
                    << ", dynamic refit allocation fallbacks=" << storage.refitAllocationFallbacks
                    << ", dynamic refit enabled=" << storage.dynamicRefitEnabled
                    << ", dynamic refit age=" << storage.dynamicRefitAge;
        }
    }
}
