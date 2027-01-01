// Direct terrain projection, included once by PosixDevice9Draw.cpp.
// Resident exact terrain samples and ordinary frame-staged instances replace
// per-decal vertex/index construction. No compute pass or per-batch submission.
#include "W3DDevice/GameClient/ProjectedShadowGpu.h"
#include "SdlGpuStorage.h"
#include "sdl3shadercompile.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <typeinfo>
#include <unordered_map>

namespace SdlGpuDirectTerrain {

using ProjectedShadowGpu::Descriptor;
using ProjectedShadowGpu::Patch;
using ProjectedShadowGpu::PatchCells;

static_assert(offsetof(Descriptor, Offsets) + 3 * sizeof(unsigned) == 28,
    "native normalized BGRA input must alias the descriptor's packed color");

struct PipelineEntry {
    SdlPipelineKey Key;
    SDL_GPUGraphicsPipeline *Native;
};

struct State {
    SdlGpuFrame *Frame = nullptr;
    SDL_GPUDevice *Device = nullptr;
    uint64_t Generation = 0;
    std::unique_ptr<SdlGpuStorage> Storage;
    SdlGpuStorage::Buffer Heights, Flips;
    std::unordered_map<std::string, SdlProgram> Programs;
    std::vector<PipelineEntry> Pipelines;
    const void *Terrain = nullptr, *Map = nullptr;
    unsigned Revision = 0, Width = 0, Height = 0;
};

static State state;
static const PosixDevice9 *ActiveOwner = nullptr;
static std::vector<Patch> Active;

static bool InstallationFailed(const std::string &reason)
{
    // A partial write must not leave an old terrain key usable. The frontend
    // caches this failed request; a later map/revision/generation may retry.
    state.Terrain = state.Map = nullptr;
    std::fprintf(stderr, "Projected terrain shadows: %s; using CPU projection\n", reason.c_str());
    return false;
}

static bool Release(SdlGpuFrame *owner)
{
    if (owner != state.Frame) return true;
    if (owner->Has_Pending_Work() && !owner->Flush()) return false;
    std::string error;
    if (state.Storage && !state.Storage->Close(error)) return false;
    for (const PipelineEntry &entry : state.Pipelines)
        if (entry.Native) SDL_ReleaseGPUGraphicsPipeline(state.Device, entry.Native);
    for (const auto &entry : state.Programs)
        if (entry.second.Shader) SDL_ReleaseGPUShader(state.Device, entry.second.Shader);
    state = State();
    Active.clear();
    return true;
}

static bool Prepare(SdlGpuFrame *frame)
{
    if (!frame) return false;
    if (state.Frame == frame && state.Generation == frame->Device_Generation()) return true;
    if (state.Frame && !Release(state.Frame)) return false;

    SDL_GPUDevice *device = frame->Device();
    const char *driver = SDL_GetGPUDeviceDriver(device);
    if (!driver || std::strcmp(driver, "vulkan")
        || !(SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_SPIRV)) return false;

    std::unique_ptr<SdlGpuStorage> storage(new SdlGpuStorage(device,
        [frame] { return !frame->Has_Pending_Work() || frame->Flush(); },
        [frame](SDL_GPUBuffer *buffer) { frame->Release_After_Batch(nullptr, buffer); }));
    if (!frame->Register_Owner_Release_Hook(Release)) return false;
    state.Frame = frame;
    state.Device = device;
    state.Generation = frame->Device_Generation();
    state.Storage = std::move(storage);
    return true;
}

static bool Ready(SdlGpuFrame *frame, const void *terrain, const void *map,
    unsigned revision, unsigned width, unsigned height)
{
    return Prepare(frame) && state.Terrain == terrain && state.Map == map
        && state.Revision == revision && state.Width == width && state.Height == height;
}

static bool Install(SdlGpuFrame *frame, const void *terrain, const void *map,
    unsigned revision, unsigned width, unsigned height,
    const float *heights, const unsigned *flips)
{
    unsigned heightBytes = 0, flipBytes = 0;
    if (!heights || !flips
        || !ProjectedShadowGpu::TerrainByteSizes(width, height, heightBytes, flipBytes)
        || !Prepare(frame)) return false;

    // Submit every queued reader before replacing map storage. Ordinary batches
    // only read these immutable handles and never flush or update terrain.
    if (frame->Has_Pending_Work() && !frame->Flush()) return InstallationFailed("terrain replacement flush failed");
    state.Terrain = state.Map = nullptr;
    std::string error;
    const auto usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    const auto resize = [&](SdlGpuStorage::Buffer &buffer, unsigned bytes) {
        // A foundation edit can change samples on a fixed grid.
        // All previous readers were submitted above. Write both fields in
        // queue order and publish the new revision only after both succeed.
        if (buffer.Size == bytes && state.Storage->Native(buffer)) return true;
        return buffer.Owner ? state.Storage->Replace(buffer, bytes, usage, error)
            : state.Storage->Create(bytes, usage, buffer, error);
    };
    if (!resize(state.Heights, heightBytes) || !resize(state.Flips, flipBytes)) return InstallationFailed(error);
    const SdlStorageUpdate h = {0, heightBytes, heights}, f = {0, flipBytes, flips};
    if (!state.Storage->Write(state.Heights, &h, 1, error)
        || !state.Storage->Write(state.Flips, &f, 1, error)) return InstallationFailed(error);

    state.Terrain = terrain;
    state.Map = map;
    state.Revision = revision;
    state.Width = width;
    state.Height = height;
    return true;
}

static const char Wrapper[] = R"HLSL(
StructuredBuffer<float> DirectHeights : register(t0,space0);
StructuredBuffer<uint> DirectFlips : register(t1,space0);
struct DirectPatch {
 [[vk::location(0)]] uint4 Grid : TEXCOORD0;
 [[vk::location(1)]] uint4 Offsets : TEXCOORD1;
 [[vk::location(2)]] float4 ObjectLift : TEXCOORD2;
 [[vk::location(3)]] float4 U : TEXCOORD3;
 [[vk::location(4)]] float4 V : TEXCOORD4;
 [[vk::location(5)]] float4 LayerScale : TEXCOORD5;
 [[vk::location(6)]] uint4 Range : TEXCOORD6;
 [[vk::location(7)]] float4 NativeDiffuse : COLOR0;
};
Output main(DirectPatch d,uint id : SV_VertexID) {
 // Every inactive triangle has identical out-of-clip positions. Return BEFORE any
 // resource access, so tails can never read an adjacent descriptor or terrain row.
 if(id/6>=d.Range.y) {Output empty=(Output)0;empty.Position=float4(2,2,2,1);return empty;}
 uint cell=d.Range.x+id/6,w=d.Grid.z,step=d.Offsets.x;
 uint column=cell%(w-1),row=cell/(w-1),corner=id%6;
 bool flip=DirectFlips[((d.Grid.y+row*step)>>1)*d.Range.w+((d.Grid.x+column*step)>>1)]!=0;
 // Original TerrainSubdivide::quad winding and exact triangle order.
 uint dx,dy;
 if(flip) { dx=(corner==0||corner==3||corner==4)?1:0;dy=(corner==1||corner==4||corner==5)?1:0; }
 else { dx=(corner==1||corner==4||corner==5)?1:0;dy=(corner==1||corner==2||corner==5)?1:0; }
 int x2=int(d.Grid.x+(column+dx)*step),y2=int(d.Grid.y+(row+dy)*step),border=int(d.LayerScale.z);
 precise float x=float(x2-2*border)*(0.5f*d.LayerScale.y);
 precise float y=float(y2-2*border)*(0.5f*d.LayerScale.y);
 precise float z=DirectHeights[uint(y2)*d.Range.z+uint(x2)];
 z=d.LayerScale.x!=0.0f?max(z,d.LayerScale.x):z+d.ObjectLift.w;
 precise float columnU=d.U.x*(x-d.ObjectLift.x),columnV=d.V.x*(x-d.ObjectLift.x);
 precise float rowU=d.U.y*(y-d.ObjectLift.y),rowV=d.V.y*(y-d.ObjectLift.y);
 precise float u=columnU+rowU;u=u+d.U.z*(z-d.ObjectLift.z);u=u+d.U.w;
 precise float v=columnV+rowV;v=v+d.V.z*(z-d.ObjectLift.z);v=v+d.V.w;
 Input input=(Input)0;input.Position=float3(x,y,z);input.TexCoord0=float2(u,v);
 // The same UBYTE4_NORM fetch as legacy vertices, followed by the standard BGRA swap.
 input.Diffuse=d.NativeDiffuse;
 return DirectBase(input);
}
)HLSL";

static const SdlProgram *Program(const VertexPipelineDescription &description)
{
    if (description.LightingEnabled
        || description.FVF != (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1)
        || description.SmokeGlow || description.SoftParticle || description.FireLook) return nullptr;
    const std::string key = VertexShader_Key(description);
    const auto found = state.Programs.find(key);
    if (found != state.Programs.end()) return found->second.Shader ? &found->second : nullptr;
    if (state.Programs.size() >= 64) return nullptr;

    // Insert/cache capacity before creating a native handle. Allocation failure
    // cannot orphan a shader, and a refused key does not block other variants.
    SdlProgram &program = state.Programs.emplace(key, SdlProgram{}).first->second;
    program.Key = "projected-terrain:" + key;
    std::string source, error;
    std::vector<unsigned char> spirv;
    const bool generated = VertexShader_Generate(description, VERTEX_SHADER_TARGET_SDL3_GPU, source);
    const std::string entry = "Output main(Input input)";
    const auto at = source.find(entry);
    if (!generated || at == std::string::npos) return nullptr;
    source.replace(at, entry.size(), "Output DirectBase(Input input)");
    source += Wrapper;
    if (SDL3_Compile_HLSL_To_SPIRV(source, true, spirv, error)) {
        // SDL3_Shader_Slots counts every set-zero binding, including the two
        // storage buffers. This program has no texture/sampler binding.
        unsigned storageExtent = 0;
        SDL3_Shader_Slots(spirv, true, storageExtent, program.UniformBuffers);
        if (storageExtent == 2 && program.UniformBuffers <= 1) {
            SDL_GPUShaderCreateInfo info = {};
            info.code = spirv.data();
            info.code_size = spirv.size();
            info.entrypoint = "main";
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
            info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
            info.num_uniform_buffers = program.UniformBuffers;
            info.num_storage_buffers = 2;
            program.Shader = SDL_CreateGPUShader(state.Device, &info);
            if (!program.Shader) error = SDL_GetError();
        } else error = "unexpected generated vertex resource layout";
    }
    if (!program.Shader) {
        std::fprintf(stderr, "Projected terrain shadows: vertex program refused: %s\n", error.c_str());
        return nullptr;
    }
    return &program;
}

static SDL_GPUGraphicsPipeline *PipelineFor(const SdlPipelineKey &key)
{
    for (const PipelineEntry &entry : state.Pipelines)
        if (!std::memcmp(&entry.Key, &key, sizeof(key))) return entry.Native;
    if (state.Pipelines.size() >= 256) return nullptr;

    SDL_GPUVertexBufferDescription buffers[1] = {};
    buffers[0].pitch = sizeof(Patch);
    buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    SDL_GPUVertexAttribute attributes[8] = {};
    for (unsigned i = 0; i < 7; ++i)
        attributes[i] = {i, 0, (i == 0 || i == 1 || i == 6)
            ? SDL_GPU_VERTEXELEMENTFORMAT_UINT4 : SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, i * 16};
    attributes[7] = {7, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 28};
    SDL_GPUColorTargetDescription target;
    SDL_zero(target);
    target.format = (SDL_GPUTextureFormat)key.ColourFormat;
    target.blend_state.enable_blend = key.BlendEnable != 0;
    target.blend_state.src_color_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.SourceColour : SDL_GPU_BLENDFACTOR_ONE);
    target.blend_state.dst_color_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.DestinationColour : SDL_GPU_BLENDFACTOR_ZERO);
    target.blend_state.color_blend_op = (SDL_GPUBlendOp)(key.BlendEnable ? key.ColourOperation : SDL_GPU_BLENDOP_ADD);
    target.blend_state.src_alpha_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.SourceAlpha : SDL_GPU_BLENDFACTOR_ONE);
    target.blend_state.dst_alpha_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.DestinationAlpha : SDL_GPU_BLENDFACTOR_ZERO);
    target.blend_state.alpha_blend_op = (SDL_GPUBlendOp)(key.BlendEnable ? key.AlphaOperation : SDL_GPU_BLENDOP_ADD);
    target.blend_state.color_write_mask = (SDL_GPUColorComponentFlags)key.WriteMask;
    target.blend_state.enable_color_write_mask = true;

    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_zero(info);
    info.vertex_shader = key.VertexShader;
    info.fragment_shader = key.PixelShader;
    info.vertex_input_state.vertex_buffer_descriptions = buffers;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = 8;
    info.primitive_type = (SDL_GPUPrimitiveType)key.Primitive;
    info.rasterizer_state.fill_mode = (SDL_GPUFillMode)key.Fill;
    info.rasterizer_state.cull_mode = (SDL_GPUCullMode)key.Cull;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
    info.rasterizer_state.enable_depth_bias = key.DepthBias != 0.0f || key.SlopeBias != 0.0f;
    info.rasterizer_state.depth_bias_constant_factor = key.DepthBias;
    info.rasterizer_state.depth_bias_slope_factor = key.SlopeBias;
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.depth_stencil_state.enable_depth_test = key.DepthTest != 0;
    info.depth_stencil_state.enable_depth_write = key.DepthWrite != 0;
    info.depth_stencil_state.compare_op = key.DepthTest ? (SDL_GPUCompareOp)key.DepthCompare : SDL_GPU_COMPAREOP_ALWAYS;
    info.depth_stencil_state.enable_stencil_test = key.StencilEnable != 0;
    if (key.StencilEnable) {
        info.depth_stencil_state.front_stencil_state.fail_op = (SDL_GPUStencilOp)key.FrontFail;
        info.depth_stencil_state.front_stencil_state.depth_fail_op = (SDL_GPUStencilOp)key.FrontDepthFail;
        info.depth_stencil_state.front_stencil_state.pass_op = (SDL_GPUStencilOp)key.FrontPass;
        info.depth_stencil_state.front_stencil_state.compare_op = (SDL_GPUCompareOp)key.FrontCompare;
        info.depth_stencil_state.back_stencil_state.fail_op = (SDL_GPUStencilOp)key.BackFail;
        info.depth_stencil_state.back_stencil_state.depth_fail_op = (SDL_GPUStencilOp)key.BackDepthFail;
        info.depth_stencil_state.back_stencil_state.pass_op = (SDL_GPUStencilOp)key.BackPass;
        info.depth_stencil_state.back_stencil_state.compare_op = (SDL_GPUCompareOp)key.BackCompare;
        info.depth_stencil_state.compare_mask = key.StencilRead;
        info.depth_stencil_state.write_mask = key.StencilWrite;
    }
    info.target_info.color_target_descriptions = key.ColourFormat ? &target : NULL;
    info.target_info.num_color_targets = key.ColourFormat ? 1 : 0;
    info.target_info.has_depth_stencil_target = key.DepthFormat != 0;
    info.target_info.depth_stencil_format = (SDL_GPUTextureFormat)key.DepthFormat;

    state.Pipelines.reserve(state.Pipelines.size() + 1);
    SDL_GPUGraphicsPipeline *native = SDL_CreateGPUGraphicsPipeline(state.Device, &info);
    state.Pipelines.push_back({key, native});
    if (!native)
        std::fprintf(stderr, "Projected terrain shadows: pipeline refused: %s\n", SDL_GetError());
    return native;
}

static bool Patches(SdlGpuFrame *frame, const Descriptor *descriptors,
    unsigned count, unsigned vertices, unsigned indices)
{
    unsigned patchCount = 0;
    if (!Prepare(frame) || !state.Terrain
        || !ProjectedShadowGpu::ValidateBatch(descriptors, count, vertices, indices,
            state.Width, state.Height, patchCount)) return false;

    Active.clear();
    Active.reserve(patchCount);
    for (unsigned n = 0; n < count; ++n) {
        const Descriptor &d = descriptors[n];
        const unsigned cells = (d.Grid[2] - 1) * (d.Grid[3] - 1);
        for (unsigned first = 0; first < cells; first += PatchCells) {
            const Patch patch = {d, {first, std::min(unsigned(PatchCells), cells - first),
                2 * state.Width - 1, state.Width - 1}};
            Active.push_back(patch);
        }
    }
    return true;
}

static bool Stage(SdlGpuFrame *frame, SdlRecordedDraw &draw)
{
    SDL_GPUBuffer *heights = state.Storage->Native(state.Heights);
    SDL_GPUBuffer *flips = state.Storage->Native(state.Flips);
    if (!heights || !flips) return false;
    const unsigned bytes = unsigned(Active.size()) * sizeof(Patch);
    uint32_t offset = 0;
    uint8_t *destination = frame->Stage(bytes, offset);
    if (!destination) return false;
    std::memcpy(destination, Active.data(), bytes);
    draw.VertexBuffer = nullptr;
    draw.VertexOffset = offset;
    draw.IndexBuffer = nullptr;
    draw.IndexOffset = draw.IndexSize = 0;
    draw.InstanceCount = unsigned(Active.size());
    draw.InstanceStride = 0;
    draw.Count = PatchCells * 6;
    draw.First = 0;
    draw.BaseVertex = 0;
    draw.VertexStorageCount = 2;
    draw.VertexStorageBuffers[0] = heights;
    draw.VertexStorageBuffers[1] = flips;
    return true;
}

} // namespace SdlGpuDirectTerrain

bool Sdl_Prewarm_Projected_Terrain(SdlGpuFrame &frame, const VertexPipelineDescription &vertex, SdlPipelineKey key)
{
    if (!SdlGpuDirectTerrain::Prepare(&frame)) return false;
    const auto *program = SdlGpuDirectTerrain::Program(vertex);
    if (!program) return false;
    key.VertexShader = program->Shader;
    return SdlGpuDirectTerrain::PipelineFor(key) != nullptr;
}
