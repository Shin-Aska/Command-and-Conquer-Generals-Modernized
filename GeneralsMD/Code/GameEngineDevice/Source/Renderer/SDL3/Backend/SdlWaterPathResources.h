#pragma once
#include "SdlGpuFrame.h"
#include "Platform/WaterPathTracing.h"
#include "Platform/WaterPathTracingMotion.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <ostream>

struct ZHR_SDLRayScene;

struct SdlGpuFrame::PathResources {
    WaterPathTracing::Scene Scene;
    uint64_t Fingerprint = 0;
    uint64_t Revision = 0, MaterialFingerprint = 0;
    uint64_t PackedGeometryEpoch = 0, HardwareGeometryEpoch = 0, HardwarePathGeometryEpoch = 0;
    size_t SourceStaticTriangleCount = 0;
    const WaterPathTracing::PrimaryMaterialPacket *MaterialSource = nullptr;
    std::vector<WaterPathTracing::Float4> MaterialPixels;
    bool MaterialPixelsUploaded = false;
    std::vector<WaterPathTracing::Float4> MaterialAttributes, UploadedRows[4];
    WaterPathTracing::PrimaryMaterialValidation MaterialValidation;
    uint64_t StaticNativePackSkips = 0, StaticAttributeSkips = 0;
    bool UploadSnapshotValid[4]{};
    bool UploadsNeedRefresh = false;
    uint64_t TextureUploadRows = 0, TextureUploadSkips = 0, TextureReallocations = 0;
    const void *Source = nullptr;
    WaterPathTracing::Uniforms LastView{};
    SDL_GPUTexture *Nodes = nullptr, *Triangles = nullptr, *History[2]{};
    SDL_GPUTexture *Materials = nullptr, *Texels = nullptr;
    SDL_GPUTransferBuffer *Uploads[4]{};
    unsigned UploadBytes[4]{}, DataHeights[4]{};
    SDL_GPUSampler *Point = nullptr, *Linear = nullptr;
    SDL_GPUShader *Vertex = nullptr, *Pixel = nullptr;
    SDL_GPUGraphicsPipeline *Pipeline = nullptr;
    unsigned Size = 0, Samples = 0, Current = 0, Builds = 0, Refits = 0, SinceBuild = 0, LinearPacks = 0;
    WaterPathTracing::MotionRecovery Motion;
    bool Ready = false, UsingHardware = false, UsingHardwarePath = false;
    ZHR_SDLRayScene *HardwareScene = nullptr, *HardwarePathScene = nullptr;
    SDL_GPUTexture *HardwareHits = nullptr, *HardwareTransport = nullptr;
    SDL_GPUShader *HardwarePixel = nullptr, *HardwarePathPixel = nullptr;
    SDL_GPUGraphicsPipeline *HardwarePipeline = nullptr, *HardwarePathPipeline = nullptr;
    SDL_GPUFence *HardwareFence = nullptr;
    unsigned HardwareSize = 0, HardwareBuilds = 0, HardwarePathBuilds = 0;
    unsigned HardwareCreates = 0, HardwarePathCreates = 0, HardwareUpdates = 0, HardwarePathUpdates = 0;
    unsigned HardwareSkips = 0, HardwarePathSkips = 0;
    std::vector<float> NativePositions;
    std::vector<uint32_t> NativeIndices;
    struct NativeMesh {
        std::vector<float> Positions;
        std::vector<uint32_t> Indices;
        bool Pack(const std::vector<WaterPathTracing::Triangle> &triangles, size_t first, size_t count) {
            bool changed = Positions.size() != count * 9;
            if (!changed) {
                size_t i = 0;
                for (size_t t = first; t < first + count && !changed; ++t)
                    for (WaterPathTracing::Vec3 v : {triangles[t].a, triangles[t].b, triangles[t].c}) {
                        changed |= Positions[i] != v.x || Positions[i+1] != v.y || Positions[i+2] != v.z;
                        i += 3;
                    }
            }
            if (!changed) return false;
            Positions.resize(count * 9);
            size_t i = 0;
            for (size_t t = first; t < first + count; ++t)
                for (WaterPathTracing::Vec3 v : {triangles[t].a, triangles[t].b, triangles[t].c}) {
                    Positions[i++] = v.x; Positions[i++] = v.y; Positions[i++] = v.z;
                }
            if (Indices.size() != count * 3) {
                Indices.resize(count * 3);
                for (size_t j = 0; j < Indices.size(); ++j) Indices[j] = uint32_t(j);
            }
            return true;
        }
    } StaticMesh, DynamicMesh;
    unsigned StaticBuilds = 0, DynamicBuilds = 0, StaticReuses = 0, DynamicReuses = 0;
    struct Performance {
        uint64_t Calls = 0, NoWork = 0, FenceWaits = 0, NativeCreates = 0, NativeUpdates = 0, GeometrySkips = 0;
        double FenceMs = 0, ScenePackMs = 0, NativePackMs = 0, NativeCreateMs = 0, NativeUpdateMs = 0;
        uint64_t RetainedPacks = 0, AlbedoPacks = 0, FullPacks = 0;
        double RetainedPackMs = 0, AlbedoPackMs = 0, FullPackMs = 0;
        void Report(const char *mode) const {
            std::fprintf(stderr, "[water-hardware-profile] mode=%s calls=%llu no_work=%llu fence_waits=%llu fence_wait_cpu_ms=%.4f scene_pack_cpu_ms=%.4f native_pack_cpu_ms=%.4f native_creates=%llu native_create_cpu_ms=%.4f native_updates=%llu native_update_cpu_ms=%.4f unchanged_geometry_skips=%llu\n",
                mode, (unsigned long long)Calls, (unsigned long long)NoWork, (unsigned long long)FenceWaits,
                FenceMs, ScenePackMs, NativePackMs, (unsigned long long)NativeCreates, NativeCreateMs,
                (unsigned long long)NativeUpdates, NativeUpdateMs, (unsigned long long)GeometrySkips);
            std::fprintf(stderr,"[water-hardware-pack-profile] retained=%llu retained_cpu_ms=%.4f albedo=%llu albedo_cpu_ms=%.4f full=%llu full_cpu_ms=%.4f\n",
                (unsigned long long)RetainedPacks,RetainedPackMs,(unsigned long long)AlbedoPacks,AlbedoPackMs,
                (unsigned long long)FullPacks,FullPackMs);
        }
    } Profile;
    std::string HardwareFailure, HardwarePathFailure;
    uint64_t HardwareFailureGeneration = 0, HardwarePathFailureGeneration = 0;
    bool HardwareCapabilityFailure = false, HardwarePathCapabilityFailure = false, HardwareDeviceLost = false;
    std::vector<unsigned char> HardwareSpirv, HardwarePathSpirv;
    bool HardwareLogged = false;
    double BuildMs = 0;
    std::string Failure;

    // A frame containing only degenerate triangles skips the capture without
    // making the next frame retry a failed device or shader.
    enum class SceneResult { Ready, Empty, Failed };
    SceneResult PrepareHardwareScene(SDL_GPUDevice *device, bool hardwarePath, uint64_t revision,
        bool profile, std::string &error);
    bool RecordHardware(SDL_GPUCommandBuffer *commands, bool hardwarePath,
        const WaterPathTracing::Uniforms &constants, const WaterPathTracing::View &view, unsigned captureSize) const;
    bool RetireHardware(SDL_GPUDevice *device) const;
    void DestroyHardwareScenes();
    bool RetryHardware(SDL_GPUDevice *device, bool hardwarePath);
    void AppendHardwareStats(std::ostream &report) const;
};
