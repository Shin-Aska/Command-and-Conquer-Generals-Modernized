// Independent sun-depth allocation and diagnostic readback. No scene attachments are sampled.
#include "SdlGpuFrame.h"
#include "SdlSunShadowDebug.h"
#include "sdl3shadercompile.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>

bool SdlGpuFrame::Sun_Shadow_Target(unsigned int size, SdlTarget &target, std::string &error)
{
	target = {};
	const SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
	const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
	if (size == 0 || size > 8192 || !SDL_GPUTextureSupportsFormat(GpuDevice, format, SDL_GPU_TEXTURETYPE_2D, usage)) {
		error = "unsupported sampleable sun depth target or size";
		return false;
	}
	if (!SunShadowTexture || SunShadowSize != size) {
		SDL_GPUTextureCreateInfo info = {};
		info.type = SDL_GPU_TEXTURETYPE_2D;
		info.format = format;
		info.usage = usage;
		info.width = info.height = size;
		info.layer_count_or_depth = info.num_levels = 1;
		info.sample_count = SDL_GPU_SAMPLECOUNT_1;
		SDL_GPUTexture *replacement = nullptr;
		if (Sdl_Sun_Shadow_Fault("target")) SDL_SetError("injected sun depth allocation failure");
		else replacement = SDL_CreateGPUTexture(GpuDevice, &info);
		if (!replacement) { error = SDL_GetError(); return false; }
		if (SunShadowTexture) Release_After_Batch(SunShadowTexture, NULL);
		SunShadowTexture = replacement;
		SunShadowSize = size;
	}
	target = { NULL, SunShadowTexture, size, size, (uint32_t)format };
	error.clear();
	return true;
}

void SdlGpuFrame::Release_Sun_Shadow()
{
    if (SunMergePipeline) SDL_ReleaseGPUGraphicsPipeline(GpuDevice, SunMergePipeline);
    SunMergePipeline = nullptr;
    if (SunShadowTexture) SDL_ReleaseGPUTexture(GpuDevice, SunShadowTexture);
    SunShadowTexture = NULL;
    SunShadowSize = 0;
}

// Geometry may disappear on a camera cut or a map change. The merge program
// depends only on the depth format and uses the depth resolve's fullscreen
// triangle and point sampler. It can be compiled before any casters exist.
bool SdlGpuFrame::Prepare_Sun_Merge(unsigned format, SdlRecordedDraw &draw, std::string &error)
{
    if (!SunMergePipeline || SunMergeFormat != format) {
        if (!Create_Scene_Depth_Pipeline()) { error = SDL_GetError(); return false; }
        const char *pixel = R"hlsl(
Texture2D<float> RayDepth : register(t0, space2);
SamplerState PointSampler : register(s0, space2);
cbuffer Parameters : register(b0, space3) { float4 Cache; float4 Extent; };
float main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Depth {
    float depth=RayDepth.SampleLevel(PointSampler,(position.xy*Extent.zw+Cache.xy+.5*(1-Extent.zw))/Extent.xy,0);
    // Miss is a sentinel, not a point on the old far plane to be reprojected.
    if(depth>=1) return 1;
    depth=depth*Cache.z+Cache.w;
    return depth>=0 && depth<=1 ? depth : 1;
})hlsl";
        std::vector<unsigned char> spirv;
        if (!SDL3_Compile_HLSL_To_SPIRV(pixel, false, spirv, error)) return false;
        SDL_GPUShader *shader = SDL3_Create_Shader(GpuDevice, spirv, false, error);
        if (!shader) return false;
        SDL_GPUGraphicsPipelineCreateInfo pipeline = {};
        pipeline.vertex_shader = SceneDepthVertex;
        pipeline.fragment_shader = shader;
        pipeline.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipeline.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipeline.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipeline.depth_stencil_state.enable_depth_test = true;
        pipeline.depth_stencil_state.enable_depth_write = true;
        pipeline.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        pipeline.target_info.has_depth_stencil_target = true;
        pipeline.target_info.depth_stencil_format = SDL_GPUTextureFormat(format);
        auto *replacement = SDL_CreateGPUGraphicsPipeline(GpuDevice, &pipeline);
        SDL_ReleaseGPUShader(GpuDevice, shader);
        if (!replacement) { error = SDL_GetError(); return false; }
        if (SunMergePipeline) {
            if (!Flush()) {
                SDL_ReleaseGPUGraphicsPipeline(GpuDevice, replacement);
                error = SDL_GetError();
                return false;
            }
            SDL_ReleaseGPUGraphicsPipeline(GpuDevice, SunMergePipeline);
        }
        SunMergePipeline = replacement;
        SunMergeFormat = format;
    }
    draw.Pipeline = SunMergePipeline;
    draw.Samplers[0] = SceneDepthSampler;
    return true;
}

// The depth-to-R32 pass the scene snapshots use avoids backend-specific raw depth download restrictions.
bool SdlGpuFrame::Read_Depth(SDL_GPUTexture *texture, unsigned width, unsigned height,
    std::vector<float> &depth)
{
    depth.clear();
    if (!texture || !width || !height || !Flush() || !Create_Scene_Depth_Pipeline()) return false;
    SDL_GPUTextureCreateInfo info = {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = info.num_levels = 1;
    SDL_GPUTexture *resolved = SDL_CreateGPUTexture(GpuDevice, &info);
    if (!resolved) return false;

    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
    bool submitted = false;
    if (commands) {
        if (Resolve_Scene_Depth(commands, texture, resolved, width, height)) {
            // Previously queued readers were flushed above; this ordered submission owns
            // the resolve, and the existing download waits for it before mapping bytes.
            submitted = SerializeSubmits ? Submit(commands) : Submit_Flush(commands);
        } else SDL_CancelGPUCommandBuffer(commands);
    }
    std::vector<uint8_t> bytes;
    const bool read = submitted && Read_Back(resolved, width, height, bytes);
    const size_t expected = size_t(width) * height * sizeof(float);
    const bool ok = read && bytes.size() == expected;
    if (ok) {
        depth.resize(size_t(width) * height);
        std::memcpy(depth.data(), bytes.data(), expected);
    }
    Release_After_Batch(resolved, NULL);
    return ok;
}
