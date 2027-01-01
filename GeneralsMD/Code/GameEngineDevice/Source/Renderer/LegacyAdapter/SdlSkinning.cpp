// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PosixDevice9.h"
#include "SdlGpuFrame.h"
#include "sdl3storage.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace Skinning {
namespace {
// Three uint4s preserve the exact packed color and UV bits. Output is a raw
// 11-word vertex, including the two UV sets expected by the existing FVF.
// Match Matrix3D::mulVector3Array's operation order, including translation
// only on positions. The second dispatch dimension is the instance number.
constexpr char shader[] = R"(
StructuredBuffer<uint4> BindPose : register(t0, space0);
StructuredBuffer<float4> Bones : register(t1, space0);
RWStructuredBuffer<uint> Vertices : register(u0, space1);
cbuffer Parameters : register(b0, space2) {
    uint vertexCount;
    uint firstBone;
    uint boneCount;
    uint firstVertex;
};
[numthreads(128,1,1)]
void main(uint3 thread : SV_DispatchThreadID) {
    uint i = thread.x;
    if (i >= vertexCount) return;
    uint4 a = BindPose[3*i], b = BindPose[3*i+1], c = BindPose[3*i+2];
    uint bone = 3 * (firstBone + thread.y * boneCount + c.w);
    uint dst = 11 * (firstVertex + thread.y * vertexCount + i);
    float3 p = asfloat(a.xyz), n = asfloat(uint3(a.w,b.xy));
    [unroll] for (uint j=0; j<3; ++j) {
        float4 row = Bones[bone+j];
        precise float position = row.x*p.x + row.y*p.y + row.z*p.z + row.w;
        precise float normal = row.x*n.x + row.y*n.y + row.z*n.z;
        Vertices[dst+j] = asuint(position);
        Vertices[dst+3+j] = asuint(normal);
    }
    Vertices[dst+6] = b.z;
    Vertices[dst+7] = b.w;
    Vertices[dst+8] = c.x;
    Vertices[dst+9] = c.y;
    Vertices[dst+10] = c.z;
}
)";

constexpr unsigned MiB = 1024 * 1024;
constexpr unsigned SourceBudget = 64 * MiB;
constexpr unsigned OutputBudget = 64 * MiB;
constexpr unsigned PoseBudget = 4 * MiB;

struct Packed {
    float position[3], normal[3];
    uint32_t diffuse;
    float uv[4];
    uint32_t link;
};
static_assert(sizeof(Packed) == 48 && sizeof(Bone) == 48, "compute shader storage layout");

struct Buffer {
    SDL_GPUBuffer *handle = nullptr;
    unsigned bytes = 0;
};
struct Model {
    Buffer storage;
    unsigned vertices = 0, maxBone = 0, lastUse = 0;
    bool ready = false;
};
struct Run {
    Model *model;
    unsigned begin, instances;
    uint32_t params[4];
};

void pack(const Source &s, unsigned char *dst)
{
    const auto *p = static_cast<const unsigned char *>(s.positions);
    const auto *n = static_cast<const unsigned char *>(s.normals);
    const auto *u = static_cast<const unsigned char *>(s.uv0);
    const auto *v = static_cast<const unsigned char *>(s.uv1);
    for (unsigned i = 0; i < s.vertices; ++i) {
        Packed vertex{};
        std::memcpy(vertex.position,p + 12*i,12);
        std::memcpy(vertex.normal,n + 12*i,12);
        if (s.diffuse) vertex.diffuse = s.diffuse[i];
        if (u) std::memcpy(vertex.uv,u + 8*i,8);
        if (v) std::memcpy(vertex.uv+2,v + 8*i,8);
        vertex.link = s.links[i];
        std::memcpy(dst + sizeof(Packed)*i,&vertex,sizeof(vertex));
    }
}
}

// All native resources belong to one adapter. The immutable bind pose is
// uploaded once per draw model, including each LOD. Only the matrices change
// each frame. The graphics queue borrows output buffers until presentation.
class GpuCache {
    SDL_GPUDevice *device;
    SDL_GPUComputePipeline *pipeline = nullptr;
    SDL_GPUTransferBuffer *upload = nullptr;
    unsigned uploadBytes = 0;
    Buffer palette;
    std::unordered_map<uint64_t,Model> sources;
    std::vector<Buffer> outputs;
    std::vector<Run> runs;
    std::vector<unsigned> missing;
    unsigned sourceBytes = 0, outputBytes = 0, nextOutput = 0, frame = 1;
    bool failed = false;

    bool allocate(Buffer &b, unsigned size, SDL_GPUBufferUsageFlags usage)
    {
        SDL_GPUBufferCreateInfo info{};
        info.size = size;
        info.usage = usage;
        auto *handle = SDL_CreateGPUBuffer(device,&info);
        if (!handle) return false;
        if (b.handle) SDL_ReleaseGPUBuffer(device,b.handle);
        b = {handle,size};
        return true;
    }

    bool ensurePipeline()
    {
        if (pipeline) return true;
        if (failed) return false;
        std::vector<unsigned char> code;
        std::string error;
        SDL3_StorageLayout layout;
        if (SDL3_Compile_HLSL_To_SPIRV(shader,SDL3_ShaderStage::Compute,code,error))
            pipeline = SDL3_Create_Storage_Compute_Pipeline(device,code,layout,error);
        if (!pipeline) {
            failed = true;
            std::fprintf(stderr,"[skinning] compute unavailable, using CPU: %s\n",error.c_str());
        }
        return pipeline != nullptr;
    }

    Model *modelFor(const Job &job)
    {
        const Source &s = job.source;
        if (!s.vertices || !s.links || !s.positions || !s.normals || !job.pose || !job.bones ||
            !job.output || !s.id || s.vertices > SourceBudget/sizeof(Packed)) return nullptr;
        auto &model = sources[s.id];
        if (!model.storage.handle) {
            const unsigned bytes = s.vertices*sizeof(Packed);
            if (bytes > SourceBudget-sourceBytes) return nullptr;
            model.maxBone = *std::max_element(s.links,s.links+s.vertices);
            if (model.maxBone >= job.bones || !allocate(model.storage,bytes,SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ))
                return nullptr;
            sourceBytes += bytes;
            model.vertices = s.vertices;
        }
        model.lastUse = frame;
        return model.vertices == s.vertices && model.maxBone < job.bones ? &model : nullptr;
    }

    // Append distinct buffers within a frame. A later pass can still use
    // any earlier result even if SDL has flushed its own recording batch.
    Buffer *outputFor(unsigned bytes)
    {
        const unsigned size = (bytes + 65535u) & ~65535u;
        size_t best = outputs.size();
        for (size_t i=nextOutput; i<outputs.size(); ++i)
            if (outputs[i].bytes >= size && outputs[i].bytes <= size*2 &&
                (best == outputs.size() || outputs[i].bytes < outputs[best].bytes))
                best = i;
        if (best == outputs.size()) {
            while (size > OutputBudget-outputBytes && outputs.size() > nextOutput) {
                auto &last = outputs.back();
                SDL_ReleaseGPUBuffer(device,last.handle);
                outputBytes -= last.bytes;
                outputs.pop_back();
            }
            if (size > OutputBudget-outputBytes) return nullptr;
            best = outputs.size();
            outputs.emplace_back();
            if (!allocate(outputs.back(),size,SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE)) {
                outputs.pop_back();
                return nullptr;
            }
            outputBytes += size;
        }
        std::swap(outputs[nextOutput],outputs[best]);
        return &outputs[nextOutput++];
    }

    bool reserveUpload(unsigned bytes)
    {
        if (uploadBytes >= bytes) return true;
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = (bytes + 65535u) & ~65535u;
        auto *handle = SDL_CreateGPUTransferBuffer(device,&info);
        if (!handle) return false;
        if (upload) SDL_ReleaseGPUTransferBuffer(device,upload);
        upload = handle;
        uploadBytes = info.size;
        return true;
    }

public:
    explicit GpuCache(SDL_GPUDevice *d) : device(d) {}
    ~GpuCache()
    {
        for (auto &p : sources) if (p.second.storage.handle) SDL_ReleaseGPUBuffer(device,p.second.storage.handle);
        for (auto &out : outputs) SDL_ReleaseGPUBuffer(device,out.handle);
        if (palette.handle) SDL_ReleaseGPUBuffer(device,palette.handle);
        if (upload) SDL_ReleaseGPUTransferBuffer(device,upload);
        if (pipeline) SDL_ReleaseGPUComputePipeline(device,pipeline);
    }

    void presented()
    {
        ++frame;
        nextOutput = 0;
        if (frame % 60 && sourceBytes < SourceBudget*3/4) return;
        for (auto it=sources.begin(); it!=sources.end();) {
            const auto &m = it->second;
            if (!m.storage.handle || frame-m.lastUse > (sourceBytes > SourceBudget*3/4 ? 2u : 120u)) {
                if (m.storage.handle) SDL_ReleaseGPUBuffer(device,m.storage.handle);
                sourceBytes -= m.storage.bytes;
                it = sources.erase(it);
            } else ++it;
        }
    }

    // The CPU fallback uses the same output lifetime as compute. Copy each
    // deformed slice once, without retaining a second host-side vertex array.
    void uploadCpu(const CpuUpload *jobs, unsigned count)
    {
        unsigned bytes = 0;
        for (unsigned i = 0; i < count; ++i) {
            const auto &job = jobs[i];
            if (!job.data || !job.output || !job.vertices ||
                job.vertices > (OutputBudget - bytes) / Stride) return;
            bytes += job.vertices * Stride;
        }
        auto *out = outputFor(bytes);
        if (!out || !reserveUpload(bytes)) return;
        auto *dst = static_cast<unsigned char *>(SDL_MapGPUTransferBuffer(device,upload,true));
        if (!dst) return;
        for (unsigned i = 0; i < count; ++i) {
            const unsigned size = jobs[i].vertices * Stride;
            std::memcpy(dst,jobs[i].data,size);
            dst += size;
        }
        SDL_UnmapGPUTransferBuffer(device,upload);
        auto *cmd = SDL_AcquireGPUCommandBuffer(device);
        if (!cmd) return;
        auto *copy = SDL_BeginGPUCopyPass(cmd);
        if (!copy) { SDL_CancelGPUCommandBuffer(cmd); return; }
        SDL_GPUTransferBufferLocation src{upload,0};
        SDL_GPUBufferRegion region{out->handle,0,bytes};
        SDL_UploadToGPUBuffer(copy,&src,&region,true);
        SDL_EndGPUCopyPass(copy);
        if (!SDL_SubmitGPUCommandBuffer(cmd)) return;
        unsigned offset = 0;
        for (unsigned i = 0; i < count; ++i) {
            *jobs[i].output = {out->handle,offset};
            offset += jobs[i].vertices * Stride;
        }
    }

    void compute(const Job *jobs, unsigned count)
    {
        if (!ensurePipeline()) return;
        runs.clear();
        missing.clear();
        unsigned vertices = 0, bones = 0, newBytes = 0;
        for (unsigned i=0; i<count; ++i) {
            const auto &job = jobs[i];
            if (job.source.vertices > OutputBudget/Stride - vertices ||
                job.bones > PoseBudget/sizeof(Bone) - bones) continue;
            auto *model = modelFor(job);
            if (!model) continue;
            if (!model->ready && std::none_of(missing.begin(),missing.end(),
                    [&](unsigned k){return jobs[k].source.id == job.source.id;})) {
                missing.push_back(i);
                newBytes += model->storage.bytes;
            }
            if (!runs.empty() && runs.back().model == model && runs.back().params[2] == job.bones &&
                runs.back().begin + runs.back().instances == i && runs.back().instances < 65535)
                ++runs.back().instances;
            else
                runs.push_back({model,i,1,{job.source.vertices,bones,job.bones,vertices}});
            vertices += job.source.vertices;
            bones += job.bones;
        }
        if (runs.empty()) return;
        const unsigned poseBytes = bones*sizeof(Bone);
        if (!reserveUpload(poseBytes+newBytes)) return;
        if (palette.bytes < poseBytes &&
            !allocate(palette,(poseBytes+65535u)&~65535u,SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ)) return;
        Buffer *out = outputFor(vertices*Stride);
        if (!out) return;
        auto *dst = static_cast<unsigned char *>(SDL_MapGPUTransferBuffer(device,upload,true));
        if (!dst) return;
        for (const auto &run : runs) {
            for (unsigned j=0; j<run.instances; ++j) {
                const Job &job = jobs[run.begin+j];
                std::memcpy(dst,job.pose,job.bones*sizeof(Bone));
                dst += job.bones*sizeof(Bone);
            }
        }
        for (unsigned i : missing) {
            pack(jobs[i].source,dst);
            dst += jobs[i].source.vertices*sizeof(Packed);
        }
        SDL_UnmapGPUTransferBuffer(device,upload);

        // A separate, ordered submission lets the normal draw recorder keep
        // batching. No device wait, readback or flush of the graphics queue.
        auto *cmd = SDL_AcquireGPUCommandBuffer(device);
        if (!cmd) return;
        auto *copy = SDL_BeginGPUCopyPass(cmd);
        if (!copy) { SDL_CancelGPUCommandBuffer(cmd); return; }
        SDL_GPUTransferBufferLocation src{upload,0};
        SDL_GPUBufferRegion region{palette.handle,0,poseBytes};
        SDL_UploadToGPUBuffer(copy,&src,&region,true);
        src.offset = poseBytes;
        for (unsigned i : missing) {
            const auto &input = sources.at(jobs[i].source.id).storage;
            region = {input.handle,0,input.bytes};
            SDL_UploadToGPUBuffer(copy,&src,&region,false);
            src.offset += input.bytes;
        }
        SDL_EndGPUCopyPass(copy);
        SDL_GPUStorageBufferReadWriteBinding writer{out->handle,true};
        auto *pass = SDL_BeginGPUComputePass(cmd,nullptr,0,&writer,1);
        if (!pass) { SDL_CancelGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass,pipeline);
        for (const auto &run : runs) {
            SDL_GPUBuffer *buffers[] = {run.model->storage.handle,palette.handle};
            SDL_BindGPUComputeStorageBuffers(pass,0,buffers,2);
            SDL_PushGPUComputeUniformData(cmd,0,run.params,sizeof(run.params));
            SDL_DispatchGPUCompute(pass,(run.params[0]+127)/128,run.instances,1);
        }
        SDL_EndGPUComputePass(pass);
        if (!SDL_SubmitGPUCommandBuffer(cmd)) return;
        // Until submission succeeds every job remains on the CPU path.
        for (const auto &run : runs) {
            run.model->ready = true;
            for (unsigned j=0; j<run.instances; ++j)
                *jobs[run.begin+j].output = {out->handle,Stride*(run.params[3]+j*run.params[0])};
        }
    }
};

const char *Shader() { return shader; }

Frame CurrentFrame(IDirect3DDevice9 *device, unsigned renderFrame)
{
    // The water mirror closes its own WW3D render without a Present. Its
    // world-space result remains usable through the main view and shadows.
    auto *d = dynamic_cast<PosixDevice9 *>(device);
    if (d && d->Get_Gpu()) {
        auto *gpu = d->Get_Gpu();
        return {gpu->Scene_Frame(),gpu->Device_Generation(),gpu->Scene_Generation()};
    }
    return {renderFrame,reinterpret_cast<uintptr_t>(device),0};
}

static GpuCache *getCache(IDirect3DDevice9 *device)
{
    auto *d = dynamic_cast<PosixDevice9 *>(device);
    if (!d || !d->Get_Gpu()) return nullptr;
    if (!d->Skins) d->Skins = std::make_shared<GpuCache>(d->Get_Gpu()->Device());
    return d->Skins.get();
}

void Compute(IDirect3DDevice9 *device, const Job *jobs, unsigned count)
{
    if (!jobs || !count) return;
    if (auto *cache = getCache(device)) cache->compute(jobs,count);
}

void Upload(IDirect3DDevice9 *device, const CpuUpload *jobs, unsigned count)
{
    if (!jobs || !count) return;
    if (auto *cache = getCache(device)) cache->uploadCpu(jobs,count);
}

void Bind(IDirect3DDevice9 *device, const Binding &binding)
{
    if (auto *d = dynamic_cast<PosixDevice9 *>(device)) d->SkinBinding = binding;
}

void Presented(GpuCache *cache) { cache->presented(); }
}
