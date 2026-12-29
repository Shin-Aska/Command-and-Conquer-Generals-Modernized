#include "Lib/GameError.h"
#include "Platform/OptionalAllocation.h"
/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// The device's frame on SDL3 GPU (decision 7, phase A3a).  See SdlGpuFrame.h.

#include "SdlGpuFrame.h"
#include "Platform/GraphicsAdapters.h"
#include <algorithm>
#include "SdlPipelineCache.h"
#include "SdlGpuFlushPolicy.h"
#include "SdlGpuDepthFormat.h"
#include "SdlPresentMode.h"
#include "sdl3shadercompile.h"
#include "Platform/WaterFftSpectrum.h"
#include "Platform/WaterVesselBuoyancy.h"
#include "Platform/WaterPerformanceSettings.h"
#include "Platform/RenderScale.h"
#include "Platform/WaterCoastalSurf.h"
#include "Platform/WaterCoastalIncident.h"
#include "Platform/WaterCoastalView.h"
#include <memory>
#include <array>
#include <map>
#include <exception>
#include <SDL3/SDL.h>
#include "SdlSunShadowDebug.h"
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
#include "SDL_gpu_vulkan_rayquery.h"
#include "sdl3shadercache.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The back buffer's format.  D3D9's X8R8G8B8 and A8R8G8B8 are these bytes in this order.
static const SDL_GPUTextureFormat BACK_BUFFER_FORMAT = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;

namespace {
struct FrameOwnerHooks {
	std::array<SdlGpuFrame::OwnerReleaseHook, 8> Hooks = {};
	unsigned Count = 0;
	bool TearingDown = false;
};
// Renderer-owner thread only. External module state never changes the frame's object layout.
std::map<SdlGpuFrame *, FrameOwnerHooks> NativeOwnerHooks;
}

// The gamma pass: one triangle over the whole target, and each channel looked up in its ramp.  Written
// for SDL3's register spaces (sdl3target.h: pixel textures and samplers in space2).  The ramp is read
// with a point sampler at its entry's centre, so the lookup is exact.
static const char GAMMA_VERTEX_HLSL[] =
	"struct Output\n"
	"{\n"
	"	float4 Position : SV_Position;\n"
	"	[[vk::location(0)]] float2 Uv : TEXCOORD0;\n"
	"};\n"
	"Output main(uint id : SV_VertexID)\n"
	"{\n"
	"	Output output;\n"
	"	float2 corner = float2(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0);\n"
	"	output.Position = float4(corner, 0.0, 1.0);\n"
	"	output.Uv = float2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5);\n"
	"	return output;\n"
	"}\n";

static const char GAMMA_PIXEL_HLSL[] =
	"Texture2D BackBuffer : register(t0, space2);\n"
	"SamplerState BackSampler : register(s0, space2);\n"
	"Texture2D Ramp : register(t1, space2);\n"
	"SamplerState RampSampler : register(s1, space2);\n"
	"float entry(float value, int channel)\n"
	"{\n"
	"	float index = round(saturate(value) * 255.0);\n"
	"	return Ramp.SampleLevel(RampSampler, float2((index + 0.5) / 256.0, 0.5), 0.0)[channel];\n"
	"}\n"
	"float4 main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0\n"
	"{\n"
	"	float4 colour = BackBuffer.SampleLevel(BackSampler, uv, 0.0);\n"
	"	return float4(entry(colour.r, 0), entry(colour.g, 1), entry(colour.b, 2), colour.a);\n"
	"}\n";

// A separate colour-only pass avoids both read/write attachment feedback and backend-specific
// depth/stencil copy restrictions. Point sampling preserves object edges and the original depth.
static const char SCENE_DEPTH_PIXEL_HLSL[] =
	"Texture2D<float> SceneDepth : register(t0, space2);\n"
	"SamplerState DepthSampler : register(s0, space2);\n"
	"float main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0\n"
	"{ return SceneDepth.SampleLevel(DepthSampler, uv, 0.0); }\n";

// Load the farthest covered scene depth. A single foreground pixel must not reject
// the entire water footprint. The composite repeats the exact, native depth test.
static const char WATER_DEPTH_HLSL[] = R"HLSL(
Texture2D<float> SceneDepth : register(t0, space2);
SamplerState PointClamp : register(s0, space2);
cbuffer Dimensions : register(b0, space3) { float2 Texel; float2 Scale; };
float main(float4 position : SV_Position) : SV_Depth
{
    float2 uv = round(position.xy * Scale) * Texel;
    float4 z;
    if (any(Scale > 2.0)) {
        float2 d = float2(Texel.x, -Texel.y);
        z = max(max(SceneDepth.GatherRed(PointClamp, uv - Texel), SceneDepth.GatherRed(PointClamp, uv + Texel)),
                max(SceneDepth.GatherRed(PointClamp, uv - d), SceneDepth.GatherRed(PointClamp, uv + d)));
    } else {
        z = SceneDepth.GatherRed(PointClamp, uv);
    }
    return min(1.0, max(max(z.x, z.y), max(z.z, z.w)) + 0.00002);
}
)HLSL";

// Filter premultiplied colour across shoreline texels, then restore straight alpha
// for the material's original blend state. Keep highlights above 1 in the HDR scene.
static const char WATER_COMPOSITE_HLSL[] = R"HLSL(
Texture2D<float4> Water : register(t0, space2);
SamplerState LinearClamp : register(s0, space2);
cbuffer Dimensions : register(b0, space3) { float2 Texel; float2 Scale; };
float4 main(float4 position : SV_Position) : SV_Target
{
    float4 c = Water.SampleLevel(LinearClamp, position.xy * Texel, 0);
    return float4(c.rgb / max(c.a, 0.0001), c.a);
}
)HLSL";

// A preceding sky, clear, or post pass can have changed either attachment. Start each
// contiguous run of geometry with those values in every sample, without reading a resolve target.
static const char MULTISAMPLE_LOAD_HLSL[] = R"HLSL(
Texture2D<float4> Colour : register(t0, space2);
SamplerState ColourSampler : register(s0, space2);
Texture2D<float> Depth : register(t1, space2);
SamplerState DepthSampler : register(s1, space2);
void main([[vk::location(0)]] float2 uv : TEXCOORD0, out float4 colour : SV_Target0, out float depth : SV_Depth)
{
	colour = Colour.SampleLevel(ColourSampler, uv, 0.0);
	depth = Depth.SampleLevel(DepthSampler, uv, 0.0);
}
)HLSL";

bool Sdl_Gamma_Is_Identity(const uint16_t (*ramp)[256])
{
	if (ramp == NULL) {
		return true;
	}
	for (int channel = 0; channel < 3; ++channel) {
		for (int index = 0; index < 256; ++index) {
			if (ramp[channel][index] != (uint16_t)(index * 257)) {
				return false;
			}
		}
	}
	return true;
}

// Main-thread resource generations stay distinct even if SDL recycles handles after device recreation.
static uint64_t next_scene_generation()
{
	static uint64_t generation = 0;
	return ++generation;
}

unsigned int SdlGpuFrame::Target_Format()
{
	return BACK_BUFFER_FORMAT;
}

unsigned int SdlGpuFrame::Depth_Usage() const
{
	return SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET
		| (DepthSampleable ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0);
}

SdlGpuFrame::SdlGpuFrame() :
	SerializeSubmits(false),
	FlushMs(0.0),
	FenceMs(0.0),
	Flushes(0),
	AcquireMs(0.0),
	NotVisible(0),
	NotVisibleTotal(0),
	NotShown(0),
	NotShownTotal(0),
	VisiblePresentSubmissions(0),
	ShownWidth(0),
	ShownHeight(0),
	FlushLimit(3),
	FlushesTotal(0),
	FlushInFlightMost(0),
	FlushWaits(0),
	BatchDrawLimit(2048),
	DrawLimitFlushes(0),
	OffscreenMs(0.0),
	OffscreenPresents(false),
	OffscreenHz(0),
	DisplayTexture(NULL),
	InFlightNext(0),
	NextTickNs(0),
	GpuDevice(NULL),
	Window(NULL),
	VSync(true),
	PresentationKnown(true),
	BackBuffer(NULL),
	DepthStencil(NULL),
	FrontCopy(NULL),
	DepthFormat(SDL_GPU_TEXTUREFORMAT_INVALID),
	BackWidth(0),
	BackHeight(0),
	BatchNumber(1),
	ClearVertex(NULL),
	ClearPixel(NULL),
	StreamBuffer(NULL),
	StreamBufferSize(0),
	Transfer(NULL),
	TransferSize(0),
	GammaVertex(NULL),
	GammaPixel(NULL),
	GammaPipeline(NULL),
	GammaPipelineFormat(SDL_GPU_TEXTUREFORMAT_INVALID),
	RampTexture(NULL),
	PointSampler(NULL),
	UploadedRampValid(false),
	RampUploadPending(false)
{
	SceneGeneration = next_scene_generation();
	DeviceGeneration = SceneGeneration;
	memset(LastConstants,0,sizeof(LastConstants));memset(LastConstantsSize,0,sizeof(LastConstantsSize));
	InFlight[0] = InFlight[1] = NULL;
	// Create selects the final bound once the real device is known, preserving explicit overrides.
	// ZH_GPU_BATCH_DRAWS=<n>: at most n draws in one batch (default 2048); 0 lets a batch grow until Present.
	if (const char * draws = getenv("ZH_GPU_BATCH_DRAWS")) {
		BatchDrawLimit = (unsigned int)strtoul(draws, NULL, 10);
	}
	memset(&CurrentTarget, 0, sizeof(CurrentTarget));
	TargetSet = false;
}

SdlGpuFrame * SdlGpuFrame::Create(SDL_Window *window, unsigned int width, unsigned int height, std::string & error, bool optionalRayQuery)
{
	bool driverFailed;
	return Create_With_Diagnostics(window, width, height, error, optionalRayQuery, driverFailed);
}

#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
static void SDLCALL CollectAdapter(void *context, SDL_PropertiesID list, const char *id)
{
	auto &devices = static_cast<GraphicsAdapters *>(context)->devices;
	devices.push_back({id, SDL_GetStringProperty(list, id, "")});
}
#endif

SdlGpuFrame * SdlGpuFrame::Create_With_Diagnostics(SDL_Window *window, unsigned int width, unsigned int height,
	std::string &error, bool optionalRayQuery, bool &driverFailed, GraphicsAdapters *adapters)
{
	driverFailed = true;
	SdlGpuFrame * frame = new SdlGpuFrame();
	// Debug validation only when asked: it is slow, and the game runs without it.
	const bool debug = getenv("ZH_GPU_DEBUG") != NULL;
#if defined(ZH_SDL_GPU_VULKAN)
	const char *configuredDriver = "vulkan";
	const char *ray = getenv("ZH_GPU_RAY_QUERY");
	const char *hardwareSun = getenv("ZH_HARDWARE_SUN_SHADOW");
	const char *hardwareWater = getenv("ZH_HARDWARE_WATER_REFLECTIONS");
	const char *hardwareWaterPath = getenv("ZH_HARDWARE_WATER_PATH_TRACING");
	const bool requiredRayQuery = (ray && strcmp(ray, "1") == 0)
		|| (hardwareSun && strcmp(hardwareSun, "1") == 0)
		|| (hardwareWater && strcmp(hardwareWater, "1") == 0)
		|| (hardwareWaterPath && strcmp(hardwareWaterPath, "1") == 0);
#elif defined(ZH_SDL_GPU_METAL)
	const char *configuredDriver = "metal";
	const bool requiredRayQuery = false;
	optionalRayQuery = false;
#else
#error Configure exactly one SDL GPU driver capability
#endif
	// SDL checks this hint before the device creation property.
	SDL_SetHintWithPriority(SDL_HINT_GPU_DRIVER, configuredDriver, SDL_HINT_OVERRIDE);
	auto createDevice = [debug, configuredDriver, adapters](bool requireRayQuery, bool allowRayQuery) {
		SDL_PropertiesID props = SDL_CreateProperties();
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
		const char *cacheDir = ShaderCache::Directory();
		if (*cacheDir) SDL_SetStringProperty(props, "gm.vulkan.pipeline_cache_dir", cacheDir);
		// The Vulkan backend reports eligible UUID/name pairs from the very
		// same instance that ranks devices. A retry gets a fresh list.
		const SDL_PropertiesID list = adapters ? SDL_CreateProperties() : 0;
		if (list) {
			SDL_SetNumberProperty(props, "gm.vulkan.adapters", list);
			SDL_SetStringProperty(props, "gm.vulkan.preferred", adapters->preferred.c_str());
		}
#endif
		SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug);
		SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, configuredDriver);
#if defined(ZH_SDL_GPU_VULKAN)
		SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
#else
		SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true);
#endif
		if (requireRayQuery) {
			SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_REQUIRE_HARDWARE_ACCELERATION_BOOLEAN, true);
			SDL_SetBooleanProperty(props, "zhr.vulkan.ray_query", true);
		} else if (allowRayQuery) {
			SDL_SetBooleanProperty(props, "zhr.vulkan.ray_query_optional", true);
		}
		SDL_GPUDevice *device = SDL_CreateGPUDeviceWithProperties(props);
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
		if (list) {
			if (device) {
				adapters->activeId = SDL_GetStringProperty(props, "gm.vulkan.active", "");
				adapters->devices.clear();
				SDL_EnumerateProperties(list, CollectAdapter, adapters);
				std::sort(adapters->devices.begin(), adapters->devices.end(),
					[](const GraphicsAdapters::Device &a, const GraphicsAdapters::Device &b) {
						return a.name == b.name ? a.id < b.id : a.name < b.name;
					});
			}
			SDL_DestroyProperties(list);
		}
#endif
		SDL_DestroyProperties(props);
		return device;
	};
	frame->GpuDevice = createDevice(requiredRayQuery, optionalRayQuery);
	if (!frame->GpuDevice && (requiredRayQuery || optionalRayQuery)) {
		SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "Ray-query opt-in unavailable: %s; retrying ordinary Vulkan rendering", SDL_GetError());
		// Retry with the same driver and shader format.
		frame->GpuDevice = createDevice(false, false);
	}
	if (frame->GpuDevice == NULL) {
		error = std::string("SDL GPU ") + configuredDriver + " device creation failed: " + SDL_GetError();
		delete frame;
		return NULL;
	}
	const char *actualDriver = SDL_GetGPUDeviceDriver(frame->GpuDevice);
	if (actualDriver == NULL || strcmp(actualDriver, configuredDriver) != 0) {
		error = std::string("SDL GPU requires configured driver ") + configuredDriver + "; SDL returned "
			+ (actualDriver ? actualDriver : "an unnamed GPU driver");
		delete frame;
		return NULL;
	}
	driverFailed = false;
	const SDL_PropertiesID deviceProperties = SDL_GetGPUDeviceProperties(frame->GpuDevice);
	if (adapters)
		adapters->activeName = SDL_GetStringProperty(deviceProperties, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown");
	fprintf(stderr, "SDL GPU driver: %s (%s), device: %s\n", actualDriver,
		window ? "window" : "offscreen",
		SDL_GetStringProperty(deviceProperties, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown"));
    // Use the selected backend/adapter's advertised type, not a vendor/name guess.
    // Unknown/shared/software devices and lower-memory hosts keep the original bound.
#if defined(__linux__)
    const bool linuxHost = true;
#else
    const bool linuxHost = false;
#endif
    const bool discrete = SDL_GetBooleanProperty(deviceProperties,
        "zhr.vulkan.device.discrete", false);
    frame->FlushLimit = SdlGpuFlushPolicy::Select(linuxHost, SDL_GetGPUDeviceDriver(frame->GpuDevice),
        discrete, SDL_GetSystemRAM(), getenv("ZH_GPU_FLUSH_LIMIT"));
	// The adapter supplies the real SDL window at the native boundary.
	frame->Window = window;
	if (frame->Window != NULL && !SDL_ClaimWindowForGPUDevice(frame->GpuDevice, frame->Window)) {
		error = std::string("SDL_ClaimWindowForGPUDevice: ") + SDL_GetError();
		frame->Window = NULL;
		delete frame;
		return NULL;
	}
	const SdlGpuDepthFormat depth = Sdl_Select_Depth_Format(
		[frame](SDL_GPUTextureFormat format, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage) {
			return SDL_GPUTextureSupportsFormat(frame->GpuDevice, format, type, usage);
		});
	frame->DepthFormat = depth.Format;
	frame->DepthSampleable = depth.Sampleable;
	if (frame->DepthFormat == SDL_GPU_TEXTUREFORMAT_INVALID) {
		error = "no supported depth/stencil render-target format";
		delete frame;
		return NULL;
	}
	if (!frame->Create_Targets(width, height)) {
		error = std::string("the back buffer: ") + SDL_GetError();
		delete frame;
		return NULL;
	}
	return frame;
}

bool SdlGpuFrame::Configure_Presentation(bool vsync)
{
	if (Window == NULL)
		return true;
	const bool immediate_supported = !vsync
		&& SDL_WindowSupportsGPUPresentMode(GpuDevice, Window, SDL_GPU_PRESENTMODE_IMMEDIATE);
	const SDL_GPUPresentMode mode = Sdl_Choose_Present_Mode(vsync, immediate_supported);
	const bool selected_vsync = mode == SDL_GPU_PRESENTMODE_VSYNC;
	if (PresentationKnown && VSync == selected_vsync)
		return true;
	PresentationKnown = false;
	SDL_GPUPresentMode applied = mode;
	if (!Sdl_Apply_Present_Mode(mode, [this](SDL_GPUPresentMode candidate) {
		return SDL_SetGPUSwapchainParameters(GpuDevice, Window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, candidate);
	}, applied))
		return false;
	VSync = applied == SDL_GPU_PRESENTMODE_VSYNC;
	PresentationKnown = true;
	if (applied != mode)
		fprintf(stderr, "SdlGpuFrame: immediate presentation unavailable; restored VSync\n");
	return true;
}

SdlGpuFrame::~SdlGpuFrame()
{
	if (GpuDevice == NULL) {
		return;
	}
	Release_Owner_Hooks_For_Teardown();
	for (int i = 0; i < 2; ++i) {
		if (InFlight[i] != NULL) {
			SDL_WaitForGPUFences(GpuDevice, true, &InFlight[i], 1);
			SDL_ReleaseGPUFence(GpuDevice, InFlight[i]);
		}
	}
	for (size_t i = 0; i < FlushFences.size(); ++i) {
		SDL_WaitForGPUFences(GpuDevice, true, &FlushFences[i], 1);
		SDL_ReleaseGPUFence(GpuDevice, FlushFences[i]);
	}
	FlushFences.clear();
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
	if (WaterGpuTimer) {
		// Successful timestamp reads already waited on the covering SDL fence.
		if (WaterGpuTimingFailed && ZHR_SDLRayWaitForRetirement(GpuDevice) == ZHR_SDLRAY_RETIRE_REFUSED)
			std::terminate();
		ZHR_SDLGpuTimerDestroy(WaterGpuTimer);
		WaterGpuTimer = nullptr;
	}
#endif
	Discard_Pending_Work_For_Teardown();
	Clear_Clean_Water();
	for(auto *sampler:CleanWaterSamplers) if(sampler) SDL_ReleaseGPUSampler(GpuDevice,sampler);
	Release_Coastal_Surf();
	Release_Ocean();
	Release_Sun_Smoke();
	Release_Targets();
	if (!Clear_Water_Path()) {
		fprintf(stderr, "SdlGpuFrame: water path could not prove final GPU retirement\n");
		std::terminate();
	}
	Release_Sun_Shadow();
	if (StreamBuffer != NULL) SDL_ReleaseGPUBuffer(GpuDevice, StreamBuffer);
	for (const ClearPipelineEntry &entry : ClearPipelines)
		SDL_ReleaseGPUGraphicsPipeline(GpuDevice, entry.Pipeline);
	if (ClearVertex != NULL) SDL_ReleaseGPUShader(GpuDevice, ClearVertex);
	if (ClearPixel != NULL) SDL_ReleaseGPUShader(GpuDevice, ClearPixel);
	if (Transfer != NULL) SDL_ReleaseGPUTransferBuffer(GpuDevice, Transfer);
	if (GammaPipeline != NULL) SDL_ReleaseGPUGraphicsPipeline(GpuDevice, GammaPipeline);
	if (GammaVertex != NULL) SDL_ReleaseGPUShader(GpuDevice, GammaVertex);
	if (GammaPixel != NULL) SDL_ReleaseGPUShader(GpuDevice, GammaPixel);
	if (RampTexture != NULL) SDL_ReleaseGPUTexture(GpuDevice, RampTexture);
	if (PointSampler != NULL) SDL_ReleaseGPUSampler(GpuDevice, PointSampler);
	for (auto *pipeline : WaterDepthPipelines)
		if (pipeline) SDL_ReleaseGPUGraphicsPipeline(GpuDevice, pipeline);
	if (WaterDepthPixel) SDL_ReleaseGPUShader(GpuDevice, WaterDepthPixel);
	if (WaterCompositePixel) SDL_ReleaseGPUShader(GpuDevice, WaterCompositePixel);
	if (WaterLinearSampler) SDL_ReleaseGPUSampler(GpuDevice, WaterLinearSampler);
	if (SceneDepthPipeline != NULL) SDL_ReleaseGPUGraphicsPipeline(GpuDevice, SceneDepthPipeline);
	if (SceneDepthVertex != NULL) SDL_ReleaseGPUShader(GpuDevice, SceneDepthVertex);
	if (SceneDepthPixel != NULL) SDL_ReleaseGPUShader(GpuDevice, SceneDepthPixel);
	if (SceneDepthSampler != NULL) SDL_ReleaseGPUSampler(GpuDevice, SceneDepthSampler);
	if (Window != NULL) SDL_ReleaseWindowFromGPUDevice(GpuDevice, Window);
	SDL_DestroyGPUDevice(GpuDevice);
}

bool SdlGpuFrame::Create_Targets(unsigned int width, unsigned int height)
{
	SDL_GPUTextureCreateInfo info;
	SDL_zero(info);
	info.type = SDL_GPU_TEXTURETYPE_2D;
	info.format = BACK_BUFFER_FORMAT;
	info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
	info.width = width;
	info.height = height;
	info.layer_count_or_depth = 1;
	info.num_levels = 1;
	info.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUTexture *back = SDL_CreateGPUTexture(GpuDevice, &info);
	SDL_GPUTexture *front = SDL_CreateGPUTexture(GpuDevice, &info);
	info.format = (SDL_GPUTextureFormat)DepthFormat;
	info.usage = Depth_Usage();
	SDL_GPUTexture *depth = SDL_CreateGPUTexture(GpuDevice, &info);
	if (!back || !front || !depth) {
		if (back) SDL_ReleaseGPUTexture(GpuDevice, back);
		if (front) SDL_ReleaseGPUTexture(GpuDevice, front);
		if (depth) SDL_ReleaseGPUTexture(GpuDevice, depth);
		return false;
	}
	// Keep the old attachments, scratch depths and snapshots until every replacement exists.
	Release_Targets();
	BackBuffer = back;
	FrontCopy = front;
	DepthStencil = depth;
	BackWidth = width;
	BackHeight = height;
	return true;
}

void SdlGpuFrame::Set_Scene_Scale(int percent)
{
	percent = RenderScale::Normalize(percent);
	if (percent == SceneScale) return;
	// A scale change is committed between scenes. Queued draws still own the previous
	// colour, MSAA, water and depth attachments until the batch has been submitted.
	if (!Commands.empty() && !Flush()) return;
	TargetSet = false;
	Release_Scene_Targets();
	SceneScale = percent;
	if (percent != RenderScale::Native) {
		SDL_GPUTextureCreateInfo info = {};
		info.type = SDL_GPU_TEXTURETYPE_2D;
		info.format = BACK_BUFFER_FORMAT;
		info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
		info.width = RenderScale::Dimension(BackWidth, percent);
		info.height = RenderScale::Dimension(BackHeight, percent);
		info.layer_count_or_depth = info.num_levels = 1;
		info.sample_count = SDL_GPU_SAMPLECOUNT_1;
		SDL_GPUTexture *colour = SDL_CreateGPUTexture(GpuDevice, &info);
		info.format = (SDL_GPUTextureFormat)DepthFormat;
		info.usage = Depth_Usage();
		SDL_GPUTexture *depth = colour ? SDL_CreateGPUTexture(GpuDevice, &info) : nullptr;
		if (depth) {
			ScaledScene = {colour, depth, info.width, info.height, DepthFormat};
		} else {
			// Keep the native target usable. Retry on resize or the next scale change.
			fprintf(stderr, "SdlGpuFrame: cannot create %ux%u scene, using native resolution: %s\n",
				info.width, info.height, SDL_GetError());
			if (colour) SDL_ReleaseGPUTexture(GpuDevice, colour);
		}
	}
	Set_Scene_Samples(RequestedSamples);
	SceneGeneration = next_scene_generation();
	if (std::getenv("ZH_WATER_PROFILE") || std::getenv("ZH_GPU_TIMING")) {
		const SdlTarget scene = Scene_Target();
		fprintf(stderr, "[render-scale] display=%ux%u scene=%ux%u percent=%d msaa=%u\n",
			BackWidth, BackHeight, scene.Width, scene.Height, SceneScale, SceneSamples);
	}
}

void SdlGpuFrame::Release_Scene_Targets()
{
	if (ScaledScene.Colour) SDL_ReleaseGPUTexture(GpuDevice, ScaledScene.Colour);
	if (ScaledScene.Depth) SDL_ReleaseGPUTexture(GpuDevice, ScaledScene.Depth);
	ScaledScene = {};
	SceneScale = RenderScale::Native;
	for (auto &size : WaterShadingTargets)
		for (auto &target : size) Release_Water_Shading_Target(target);
	Release_Multisample_Targets();
	for (size_t i = 0; i < WaterSnapshots.size(); ++i) {
		if (WaterSnapshots[i].Colour) SDL_ReleaseGPUTexture(GpuDevice, WaterSnapshots[i].Colour);
		if (WaterSnapshots[i].Depth) SDL_ReleaseGPUTexture(GpuDevice, WaterSnapshots[i].Depth);
	}
	WaterSnapshots.clear();
}

void SdlGpuFrame::Release_Targets()
{
	Release_Scene_Targets();
	for (size_t i = 0; i < ScratchDepths.size(); ++i) SDL_ReleaseGPUTexture(GpuDevice, ScratchDepths[i].Texture);
	ScratchDepths.clear();
	if (BackBuffer != NULL) SDL_ReleaseGPUTexture(GpuDevice, BackBuffer);
	if (DepthStencil != NULL) SDL_ReleaseGPUTexture(GpuDevice, DepthStencil);
	if (FrontCopy != NULL) SDL_ReleaseGPUTexture(GpuDevice, FrontCopy);
	if (DisplayTexture != NULL) SDL_ReleaseGPUTexture(GpuDevice, DisplayTexture);
	BackBuffer = NULL;
	DepthStencil = NULL;
	FrontCopy = NULL;
	DisplayTexture = NULL;		// made again at the new size by the next offscreen Present
}

void SdlGpuFrame::Release_Multisample_Targets()
{
	for (auto &target : MultisampleTargets) {
		if (target.Load) SDL_ReleaseGPUGraphicsPipeline(GpuDevice, target.Load);
		if (target.Colour) SDL_ReleaseGPUTexture(GpuDevice, target.Colour);
		target = {};
	}
	if (MultisampleDepth) SDL_ReleaseGPUTexture(GpuDevice, MultisampleDepth);
	if (MultisampleLoadPixel) SDL_ReleaseGPUShader(GpuDevice, MultisampleLoadPixel);
	MultisampleDepth = nullptr;
	MultisampleLoadPixel = nullptr;
	SceneSamples = 0;
}

static SDL_GPUSampleCount sample_count(unsigned samples)
{
	return samples == 8 ? SDL_GPU_SAMPLECOUNT_8 : samples == 4 ? SDL_GPU_SAMPLECOUNT_4 :
		samples == 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1;
}

void SdlGpuFrame::Set_Scene_Samples(unsigned requested)
{
	if (requested == RequestedSamples && (SceneSamples || requested < 2)) return;
	if (!Commands.empty() && !Flush()) return;
	Release_Multisample_Targets();
	RequestedSamples = requested;
	if (requested < 2 || !DepthSampleable || !Create_Scene_Depth_Pipeline()) return;

	std::string error;
	std::vector<unsigned char> spirv;
	if (!SDL3_Compile_HLSL_To_SPIRV(MULTISAMPLE_LOAD_HLSL, false, spirv, error)
		|| !(MultisampleLoadPixel = SDL3_Create_Shader(GpuDevice, spirv, false, error))) {
		fprintf(stderr, "SdlGpuFrame: MSAA load shader: %s\n", error.c_str());
		return;
	}
	SDL_GPUTextureCreateInfo info = {};
	info.type = SDL_GPU_TEXTURETYPE_2D;
	info.format = (SDL_GPUTextureFormat)DepthFormat;
	info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
	const SdlTarget scene = Scene_Target();
	info.width = scene.Width;
	info.height = scene.Height;
	info.layer_count_or_depth = info.num_levels = 1;
	for (unsigned samples : {8u, 4u, 2u}) {
		if (samples > requested) continue;
		info.sample_count = sample_count(samples);
		if (!SDL_GPUTextureSupportsSampleCount(GpuDevice, info.format, info.sample_count)
			|| !SDL_GPUTextureSupportsSampleCount(GpuDevice, BACK_BUFFER_FORMAT, info.sample_count)
			|| !SDL_GPUTextureSupportsSampleCount(GpuDevice, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, info.sample_count))
			continue;
		MultisampleDepth = SDL_CreateGPUTexture(GpuDevice, &info);
		if (MultisampleDepth) {
			SceneSamples = samples;
			return;
		}
	}
	Release_Multisample_Targets();
}

SdlGpuFrame::WaterShadingTarget &SdlGpuFrame::Water_Shading_Target(const SdlTarget &target, unsigned divisor)
{
	return WaterShadingTargets[divisor == 4][Target_Colour_Format(target) != BACK_BUFFER_FORMAT];
}

void SdlGpuFrame::Release_Water_Shading_Target(WaterShadingTarget &target)
{
	if (target.Surface.Colour) SDL_ReleaseGPUTexture(GpuDevice, target.Surface.Colour);
	if (target.Surface.Depth) SDL_ReleaseGPUTexture(GpuDevice, target.Surface.Depth);
	target = {};
}

bool SdlGpuFrame::Prepare_Water_Shading_Pipelines(unsigned format)
{
	if (!DepthSampleable || (format != BACK_BUFFER_FORMAT && format != SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT))
		return false;
	auto &loadDepth = WaterDepthPipelines[format != BACK_BUFFER_FORMAT];
	if (loadDepth) return true;
	if (!Create_Scene_Depth_Pipeline()) return false;
	auto pixel = [&](SDL_GPUShader *&shader, const char *source) {
		if (shader) return true;
		std::string error;
		std::vector<unsigned char> spirv;
		if (SDL3_Compile_HLSL_To_SPIRV(source, false, spirv, error)
			&& (shader = SDL3_Create_Shader(GpuDevice, spirv, false, error))) return true;
		fprintf(stderr, "SdlGpuFrame: water shading shader: %s\n", error.c_str());
		return false;
	};
	if (!pixel(WaterDepthPixel, WATER_DEPTH_HLSL) || !pixel(WaterCompositePixel, WATER_COMPOSITE_HLSL))
		return false;
	if (!WaterLinearSampler) {
		SDL_GPUSamplerCreateInfo sampler = {};
		sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
		sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
		sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		WaterLinearSampler = SDL_CreateGPUSampler(GpuDevice, &sampler);
		if (!WaterLinearSampler) return false;
	}

	SDL_GPUColorTargetDescription colour = {};
	colour.format = (SDL_GPUTextureFormat)format;
	colour.blend_state.enable_color_write_mask = true;
	colour.blend_state.color_write_mask = 0;
	SDL_GPUGraphicsPipelineCreateInfo info = {};
	info.vertex_shader = SceneDepthVertex;
	info.fragment_shader = WaterDepthPixel;
	info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	info.depth_stencil_state.enable_depth_test = info.depth_stencil_state.enable_depth_write = true;
	info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
	info.target_info.color_target_descriptions = &colour;
	info.target_info.num_color_targets = 1;
	info.target_info.has_depth_stencil_target = true;
	info.target_info.depth_stencil_format = (SDL_GPUTextureFormat)DepthFormat;
	loadDepth = SDL_CreateGPUGraphicsPipeline(GpuDevice, &info);
	return loadDepth != nullptr;
}

bool SdlGpuFrame::Create_Water_Shading_Target(WaterShadingTarget &target, unsigned format, unsigned divisor)
{
	// Texture storage can be retired when the camera leaves the water.
	// The depth pass remains available for the next view at either scale.
	target.LoadDepth = WaterDepthPipelines[format != BACK_BUFFER_FORMAT];
	SdlTarget &surface = target.Surface;
	const SdlTarget scene = Scene_Target();
	surface.Width = (scene.Width + divisor - 1) / divisor;
	surface.Height = (scene.Height + divisor - 1) / divisor;
	surface.ColourFormat = format;
	surface.DepthFormat = DepthFormat;
	SDL_GPUTextureCreateInfo texture = {};
	texture.type = SDL_GPU_TEXTURETYPE_2D;
	texture.width = surface.Width;
	texture.height = surface.Height;
	texture.layer_count_or_depth = texture.num_levels = 1;
	texture.format = (SDL_GPUTextureFormat)format;
	texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
	surface.Colour = SDL_CreateGPUTexture(GpuDevice, &texture);
	texture.format = (SDL_GPUTextureFormat)DepthFormat;
	texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
	surface.Depth = SDL_CreateGPUTexture(GpuDevice, &texture);
	return surface.Colour && surface.Depth;
}

bool SdlGpuFrame::Water_Shading_Keys(const SdlPipelineKey &key, SdlPipelineKey &shade, SdlPipelineKey &composite)
{
	if (!Prepare_Water_Shading_Pipelines(key.ColourFormat)) return false;
	shade = key;
	shade.BlendEnable = true;
	shade.SourceColour = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
	shade.SourceAlpha = SDL_GPU_BLENDFACTOR_ONE;
	shade.DestinationColour = shade.DestinationAlpha = SDL_GPU_BLENDFACTOR_ZERO;
	shade.ColourOperation = shade.AlphaOperation = SDL_GPU_BLENDOP_ADD;
	shade.WriteMask = 0xf;
	composite = key;
	composite.PixelShader = WaterCompositePixel;
	return true;
}

const SdlTarget *SdlGpuFrame::Prepare_Water_Shading(const SdlTarget &target, SdlPipelineCache &cache,
	const SdlPipelineKey &key, SdlRecordedDraw &draw, SDL_GPUTexture *sceneDepth, unsigned divisor)
{
	// Leave unrelated captures and unusual depth/stencil states on the native path.
	const SdlTarget scene = Scene_Target();
	if ((divisor != 2 && divisor != 4) || !sceneDepth || !target.Colour || target.Depth != scene.Depth
		|| target.Width != scene.Width || target.Height != scene.Height || key.StencilEnable || key.DepthWrite
		|| !key.DepthTest || (key.DepthCompare != SDL_GPU_COMPAREOP_LESS && key.DepthCompare != SDL_GPU_COMPAREOP_LESS_OR_EQUAL))
		return nullptr;
	const unsigned format = Target_Colour_Format(target);
	if (format != BACK_BUFFER_FORMAT && format != SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT) return nullptr;
	unsigned slot = 0;
	while (slot < draw.SamplerCount && draw.Textures[slot] != sceneDepth) ++slot;
	if (slot == draw.SamplerCount) return nullptr;

	auto &layer = Water_Shading_Target(target, divisor);
	if (layer.Failed) return nullptr;
	const bool firstUse = !layer.LoadDepth;
	SdlPipelineKey shade, composite;
	if (!Water_Shading_Keys(key, shade, composite) ||
		(firstUse && !Create_Water_Shading_Target(layer, format, divisor))) {
		fprintf(stderr, "SdlGpuFrame: using full water shading for format %u: %s\n", format, SDL_GetError());
		Release_Water_Shading_Target(layer);
		layer.Failed = true;
		return nullptr;
	}

	auto *material = cache.Pipeline(shade);
	auto *resolve = cache.Pipeline(composite);
	if (!material || !resolve) return nullptr;

	if (firstUse && std::getenv("ZH_WATER_PROFILE"))
		fprintf(stderr, "[water-profile-shading] scene=%ux%u water=%ux%u divisor=%u\n",
			target.Width, target.Height, layer.Surface.Width, layer.Surface.Height, divisor);
	layer.LastFrame = WaterFrame;
	draw.Pipeline = material;
	draw.WaterCompositePipeline = resolve;
	draw.WaterShadingDivisor = (uint8_t)divisor;
	draw.WaterDepthSlot = (uint8_t)slot;
	return &layer.Surface;
}

bool SdlGpuFrame::Prepare_Multisample_Target(unsigned slot)
{
	auto &target = MultisampleTargets[slot];
	if (target.Load || target.Failed) return target.Load != nullptr;
	SDL_GPUTextureCreateInfo texture = {};
	texture.type = SDL_GPU_TEXTURETYPE_2D;
	texture.format = slot ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT : BACK_BUFFER_FORMAT;
	texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
	const SdlTarget scene = Scene_Target();
	texture.width = scene.Width;
	texture.height = scene.Height;
	texture.layer_count_or_depth = texture.num_levels = 1;
	texture.sample_count = sample_count(SceneSamples);
	target.Colour = SDL_CreateGPUTexture(GpuDevice, &texture);
	SDL_GPUColorTargetDescription colour = {};
	colour.format = texture.format;
	SDL_GPUGraphicsPipelineCreateInfo info = {};
	info.vertex_shader = SceneDepthVertex;
	info.fragment_shader = MultisampleLoadPixel;
	info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	info.multisample_state.sample_count = texture.sample_count;
	info.depth_stencil_state.enable_depth_test = info.depth_stencil_state.enable_depth_write = true;
	info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
	info.target_info.color_target_descriptions = &colour;
	info.target_info.num_color_targets = 1;
	info.target_info.has_depth_stencil_target = true;
	info.target_info.depth_stencil_format = (SDL_GPUTextureFormat)DepthFormat;
	if (target.Colour) target.Load = SDL_CreateGPUGraphicsPipeline(GpuDevice, &info);
	if (!target.Load) {
		fprintf(stderr, "SdlGpuFrame: disabling MSAA for format %u: %s\n", unsigned(texture.format), SDL_GetError());
		if (target.Colour) SDL_ReleaseGPUTexture(GpuDevice, target.Colour);
		target.Colour = nullptr;
		target.Failed = true;
	}
	return target.Load != nullptr;
}

SdlPipelineKey SdlGpuFrame::Multisample_Key(const SdlPipelineKey &key, SDL_GPUShader *coveragePixel) const
{
	SdlPipelineKey variant = key;
	variant.SampleCount = sample_count(SceneSamples);
	if (coveragePixel) {
		variant.PixelShader = coveragePixel;
		variant.AlphaToCoverage = 1;
	}
	return variant;
}

SdlPipelineKey SdlGpuFrame::Depth_Replay_Key(const SdlPipelineKey &key)
{
	SdlPipelineKey variant = key;
	variant.WriteMask = 0;
	variant.BlendEnable = false;
	return variant;
}

void SdlGpuFrame::Prepare_Multisample_Draw(const SdlTarget &target, SdlPipelineCache &cache,
	const SdlPipelineKey &key, SdlRecordedDraw &draw, SDL_GPUShader *coveragePixel)
{
	// Stencil volumes need the original stencil plane. SDL cannot sample or resolve it.
	const SdlTarget scene = Scene_Target();
	if (!SceneSamples || !key.DepthTest || key.StencilEnable || !target.Colour || target.Depth != scene.Depth
		|| target.Width != scene.Width || target.Height != scene.Height) return;
	const unsigned format = Target_Colour_Format(target);
	if (format != BACK_BUFFER_FORMAT && format != SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT) return;
	if (!Prepare_Multisample_Target(format != BACK_BUFFER_FORMAT)) return;
	// Keep the ordinary clip for single-sample depth replay, including when
	// an optional coverage shader or the MSAA colour pipeline is unavailable.
	auto *geometry = cache.Pipeline(Multisample_Key(key, coveragePixel));
	if (!geometry && coveragePixel)
		geometry = cache.Pipeline(Multisample_Key(key, nullptr));
	if (!geometry) return;
	if (key.DepthWrite) {
		// SDL only resolves colour. Preserve alpha testing and depth bias when reproducing
		// depth for water, AO and later single-sample draws, without touching resolved colour.
		draw.DepthReplayPipeline = cache.Pipeline(Depth_Replay_Key(key));
		if (!draw.DepthReplayPipeline) return;
	}
	draw.MultisamplePipeline = geometry;
}

SDL_GPURenderPass *SdlGpuFrame::Begin_Multisample_Pass(SDL_GPUCommandBuffer *commands, const SdlTarget &target)
{
	const auto &ms = MultisampleTargets[Target_Colour_Format(target) != BACK_BUFFER_FORMAT];
	SDL_GPUColorTargetInfo colour = {};
	colour.texture = ms.Colour;
	colour.load_op = SDL_GPU_LOADOP_DONT_CARE;
	colour.store_op = SDL_GPU_STOREOP_STORE;
	SDL_GPUDepthStencilTargetInfo depth = {};
	depth.texture = MultisampleDepth;
	depth.load_op = depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
	depth.store_op = SDL_GPU_STOREOP_STORE;
	depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
	SDL_GPURenderPass *load = SDL_BeginGPURenderPass(commands, &colour, 1, &depth);
	if (!load) return nullptr;
	SDL_BindGPUGraphicsPipeline(load, ms.Load);
	const SDL_GPUTextureSamplerBinding inputs[] = {{target.Colour, SceneDepthSampler}, {target.Depth, SceneDepthSampler}};
	SDL_BindGPUFragmentSamplers(load, 0, inputs, 2);
	SDL_DrawGPUPrimitives(load, 3, 1, 0, 0);
	SDL_EndGPURenderPass(load);

	colour.load_op = depth.load_op = SDL_GPU_LOADOP_LOAD;
	colour.store_op = SDL_GPU_STOREOP_RESOLVE;
	colour.resolve_texture = target.Colour;
	depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
	return SDL_BeginGPURenderPass(commands, &colour, 1, &depth);
}

static bool Ocean_Compute_Requested(SDL_GPUDevice *device)
{
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
	static const bool enabled = [] {
		const char *option = std::getenv("ZH_WATER_COMPUTE_FFT");
		return !option || strcmp(option, "0") != 0;
	}();
	return enabled && strcmp(SDL_GetGPUDeviceDriver(device), "vulkan") == 0;
#else
	(void)device;
	return false;
#endif
}

static constexpr unsigned OceanComputeThreads = 128;

static std::string Ocean_Compute_Hlsl(WaterFftSpectrum::Configuration configuration, bool vertical)
{
	std::string source = "#define FFT_SIDE " + std::to_string(configuration.resolution)
		+ "\n#define FFT_PHASES " + std::to_string(configuration.phases)
		+ "\n#define FFT_THREADS " + std::to_string(OceanComputeThreads)
		+ (vertical ? "\n#define FFT_VERTICAL 1\n" : "\n#define FFT_VERTICAL 0\n");
	source += R"HLSL(
Texture2D<float4> Twiddle : register(t0, space0);
SamplerState TwiddleSampler : register(s0, space0);
Texture2D<float4> InputA : register(t1, space0);
SamplerState InputSamplerA : register(s1, space0);
#if FFT_VERTICAL
Texture2D<float4> InputB : register(t2, space0);
SamplerState InputSamplerB : register(s2, space0);
#else
cbuffer FftParameters : register(b0, space2) { float4 Parameters; };
#endif
RWTexture2D<float4> OutputA : register(u0, space1);
RWTexture2D<float4> OutputB : register(u1, space1);
groupshared float4 SharedA[2][FFT_SIDE];
groupshared float4 SharedB[2][FFT_SIDE];
)HLSL";
	source += WaterFftSpectrum::ButterflySource();
	if (!vertical)
		source += WaterFftSpectrum::SpectrumSource();
	return source + R"HLSL(
int2 fieldPixel(uint lineIndex, uint sampleIndex) {
#if FFT_VERTICAL
    return int2(lineIndex, sampleIndex);
#else
    return int2(sampleIndex, lineIndex);
#endif
}

[numthreads(FFT_THREADS, 1, 1)]
void main(uint3 group : SV_GroupID, uint thread : SV_GroupIndex) {
    [unroll] for (uint index = thread; index < FFT_SIDE; index += FFT_THREADS) {
        int2 pixel = fieldPixel(group.x, index);
        float2 uv = (float2(pixel) + 0.5) / FFT_SIDE;
        float4 input = InputA.SampleLevel(InputSamplerA, uv, 0);
        float4 a, b;
#if FFT_VERTICAL
        a = input;
        b = InputB.SampleLevel(InputSamplerB, uv, 0);
#else
        spectrum(input, pixel, Parameters.z, a, b);
#endif
        SharedA[0][index] = a;
        SharedB[0][index] = b;
    }
    GroupMemoryBarrierWithGroupSync();

    // One group owns a whole row or column. Two shared banks keep every stage's
    // inputs intact until all invocations have produced that stage's outputs.
    for (uint phase = 0; phase < FFT_PHASES; ++phase) {
        uint readBank = phase & 1, writeBank = readBank ^ 1;
        [unroll] for (uint index = thread; index < FFT_SIDE; index += FFT_THREADS) {
            float2 uv = float2((phase + 0.5) / FFT_PHASES, (index + 0.5) / FFT_SIDE);
            float4 entry = Twiddle.SampleLevel(TwiddleSampler, uv, 0);
            uint a = uint(entry.z), b = uint(entry.w);
            SharedA[writeBank][index] = butterfly(SharedA[readBank][a], SharedA[readBank][b], entry.xy);
            SharedB[writeBank][index] = butterfly(SharedB[readBank][a], SharedB[readBank][b], entry.xy);
        }
        GroupMemoryBarrierWithGroupSync();
    }

    [unroll] for (uint index = thread; index < FFT_SIDE; index += FFT_THREADS) {
        int2 pixel = fieldPixel(group.x, index);
        float scale = 1.0;
#if FFT_VERTICAL
        // Match the original inverse FFT normalization and centred-spectrum sign.
        scale = ((pixel.x + pixel.y) & 1 ? -1.0 : 1.0) * FFT_SIDE * FFT_SIDE;
#endif
        OutputA[pixel] = SharedA[FFT_PHASES & 1][index] * scale;
        OutputB[pixel] = SharedB[FFT_PHASES & 1][index] * scale;
    }
}
)HLSL";
}

// Replacing the shoreline clears the automatic heading before publishing the
// new one. Both steps can advance the revision even when the same wind wins.
// Compare the inputs to CleanInitialSpectrum at the next draw boundary. The
// resolution is already part of the owning OceanResources.
static auto cleanSpectrumInputs()
{
	const auto &p = WaterCleanSpectrum::Settings();
	const auto &v = WaterTuning::Configured();
	return std::array{p.windSpeed, p.fetch, p.swell, p.sea2Share, p.sea2Angle,
		p.sea2Wavelength, p.sea2Spread, p.spread, double(WaterCleanSpectrum::SpectrumSplit()),
		v[WaterTuning::HeightLong], v[WaterTuning::HeightMedium], v[WaterTuning::HeightFine],
		WaterTuning::WindAngle(v)};
}

// Private native float targets bypass the legacy BGRA texture mirror. The field is independent of
// window dimensions: resizing scene targets keeps both its seed and paused frame unchanged.
struct SdlGpuFrame::OceanResources
{
	WaterFftSpectrum::Configuration Configuration=WaterFftSpectrum::ForResolution(256);
	SDL_GPUTexture *Initial[3]={}, *Ping[2][6]={}, *Maps[6]={}, *Array=NULL, *Butterfly=NULL;
	SDL_GPUShader *Vertex = NULL, *Pixels[2][4] = {};
	SDL_GPUGraphicsPipeline *Pipelines[2][4] = {};
	SDL_GPUComputePipeline *Compute[2] = {};
	bool FailNextComputePass = false;
	SDL_GPUSampler *Point=NULL,*Linear=NULL;
	bool ArrayOutput = false, HeadedOutput = false;
	unsigned TuningRevision=0;
	decltype(cleanSpectrumInputs()) SpectrumInputs{};

	SDL_GPUTexture *Map(unsigned index) const { return ArrayOutput?Array:Maps[index]; }

	void Release_Compute(SDL_GPUDevice *device)
	{
		for (auto *&pipeline : Compute) {
			if (pipeline) SDL_ReleaseGPUComputePipeline(device, pipeline);
			pipeline = nullptr;
		}
	}

	bool Create_Compute(SDL_GPUDevice *device, std::string &error)
	{
		for (unsigned axis = 0; axis < 2; ++axis) {
			const bool vertical = axis == 1;
			std::vector<unsigned char> spirv;
			if (!SDL3_Compile_HLSL_To_SPIRV(Ocean_Compute_Hlsl(Configuration, vertical),
					SDL3_ShaderStage::Compute, spirv, error)) return false;
			SDL_GPUComputePipelineCreateInfo info = {};
			info.code = spirv.data();
			info.code_size = spirv.size();
			info.entrypoint = "main";
			info.format = SDL_GPU_SHADERFORMAT_SPIRV;
			info.num_samplers = vertical ? 3 : 2;
			info.num_readwrite_storage_textures = 2;
			info.num_uniform_buffers = vertical ? 0 : 1;
			info.threadcount_x = OceanComputeThreads;
			info.threadcount_y = info.threadcount_z = 1;
			Compute[axis] = SDL_CreateGPUComputePipeline(device, &info);
			if (!Compute[axis]) { error = SDL_GetError(); return false; }
		}
		return true;
	}

	bool Dispatch_Compute(SDL_GPUCommandBuffer *commands, float time, unsigned firstMap)
	{
		const unsigned side = Configuration.resolution;
		for (unsigned axis = 0; axis < 2; ++axis) {
			const bool vertical = axis == 1;
			for (unsigned map = firstMap; map < WaterFftSpectrum::Maps; map += 2) {
				if (FailNextComputePass && vertical && map != firstMap) {
					FailNextComputePass = false;
					return SDL_SetError("injected FFT compute pass failure");
				}
				SDL_GPUStorageTextureReadWriteBinding destination[2] = {};
				for (unsigned i = 0; i < 2; ++i) {
					destination[i].texture = vertical ? Map(map + i) : Ping[1][map + i];
					destination[i].layer = vertical && ArrayOutput ? map + i : 0;
				}
				const SDL_GPUTextureSamplerBinding sources[] = {
					{Butterfly, Point},
					{vertical ? Ping[1][map] : Initial[map / 2], Point},
					{Ping[1][map + 1], Point},
				};
				if (!vertical) {
					const float parameters[4] = {float(side), time, float(WaterFftSpectrum::Sizes[map / 2]), 0};
					SDL_PushGPUComputeUniformData(commands, 0, parameters, sizeof(parameters));
				}
				SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(commands, destination, 2, nullptr, 0);
				if (!pass) return false;
				SDL_BindGPUComputePipeline(pass, Compute[axis]);
				SDL_BindGPUComputeSamplers(pass, 0, sources, vertical ? 3 : 2);
				SDL_DispatchGPUCompute(pass, side, 1, 1);
				SDL_EndGPUComputePass(pass);
			}
		}
		return true;
	}

	bool Pass(SDL_GPUCommandBuffer *commands, unsigned int which, SDL_GPUTexture **destination,
		SDL_GPUTexture **source, unsigned int count, const float *parameters, bool arrayDestination = false,
		bool headedOnly = false)
	{
		SDL_GPUColorTargetInfo targets[6]={};
		const unsigned first = headedOnly ? 2 : 0;
		for (unsigned i = first; i < 6; ++i) {
			auto &target = targets[i - first];
			target.texture = destination[i];
			target.layer_or_depth_plane = arrayDestination ? i : 0;
			target.load_op = SDL_GPU_LOADOP_DONT_CARE;
			target.store_op = SDL_GPU_STOREOP_STORE;
			// No cycling: all prior reads were submitted first and must see their old field. SDL
			// orders the attachment/sampler transitions on this queue without a CPU wait/readback.
			for(unsigned j=0;j<count;++j) if(source[j]==destination[i]) return false;
		}
		SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, targets, 6 - first, NULL);
		if(!pass) return false;
		SDL_BindGPUGraphicsPipeline(pass, Pipelines[headedOnly ? 1 : 0][which]);
		SDL_GPUTextureSamplerBinding bindings[7]={};
		for(unsigned i=0;i<count;++i) {bindings[i].texture=source[i];bindings[i].sampler=Point;}
		SDL_BindGPUFragmentSamplers(pass,0,bindings,count);
		const unsigned side=which==3?Configuration.resolution>>unsigned(parameters[2]):Configuration.resolution;
		const SDL_GPUViewport viewport={0,0,float(side),float(side),0,1};
		SDL_SetGPUViewport(pass,&viewport);
		SDL_PushGPUFragmentUniformData(commands,0,parameters,8*sizeof(float));
		SDL_DrawGPUPrimitives(pass,3,1,0,0);
		SDL_EndGPURenderPass(pass);
		return true;
	}
};

// SDL's native Vulkan mip generator uses linear blits, whose format capabilities are not
// covered by SDL_GPUTextureSupportsFormat. An explicit four-texel average only needs the
// same float sampler/colour/copy capabilities as the FFT itself. Existing ping targets are
// scratch; never sample a texture attached for writing, even at a different mip level.
static std::string Ocean_Mip_Hlsl(bool textureArray, bool headedOnly = false)
{
	std::string source = WaterFftSpectrum::Resources(6, headedOnly ? 2 : 0);
	if(textureArray) for(size_t at=source.find("Texture2D<");at!=std::string::npos;at=source.find("Texture2D<",at+15))
		source.replace(at,10,"Texture2DArray<");
	source+="Result main(float4 position:SV_Position) { int2 p=int2(position.xy)*2; int level=(int)Parameters.z-1; Result result;\n";
	for (unsigned i = headedOnly ? 2 : 0; i < 6; ++i) {
		const std::string s=std::to_string(i);
		source+="result.v"+s+"=(T"+s+".Load(int3(p,level))+T"+s+".Load(int3(p+int2(1,0),level))+T"+s+
			".Load(int3(p+int2(0,1),level))+T"+s+".Load(int3(p+int2(1,1),level)))*0.25;\n";
	}
	if(textureArray) for(unsigned layer=0;layer<6;++layer) {
		const std::string field="T"+std::to_string(layer)+".Load(int3(",replacement="T"+std::to_string(layer)+".Load(int4(";
		for(size_t at=source.find(field);at!=std::string::npos;at=source.find(field,at+replacement.size())) {
			source.replace(at,field.size(),replacement);
			const size_t level=source.find(",level)",at);
			source.replace(level,7,","+std::to_string(layer)+",level)");
		}
	}
	return source+"return result; }\n";
}

void SdlGpuFrame::Release_Ocean()
{
	if(!Ocean) return;
	Ocean->Release_Compute(GpuDevice);
	for(auto *texture:Ocean->Initial) if(texture) SDL_ReleaseGPUTexture(GpuDevice,texture);
	for(auto &pair:Ocean->Ping) for(auto *texture:pair) if(texture) SDL_ReleaseGPUTexture(GpuDevice,texture);
	for(auto *texture:Ocean->Maps) if(texture) SDL_ReleaseGPUTexture(GpuDevice,texture);
	if(Ocean->Array) SDL_ReleaseGPUTexture(GpuDevice,Ocean->Array);
	if(Ocean->Butterfly) SDL_ReleaseGPUTexture(GpuDevice,Ocean->Butterfly);
	for (auto &variant : Ocean->Pipelines)
		for (auto *pipeline : variant)
			if (pipeline)
				SDL_ReleaseGPUGraphicsPipeline(GpuDevice, pipeline);
	for (auto &variant : Ocean->Pixels)
		for (auto *shader : variant)
			if (shader)
				SDL_ReleaseGPUShader(GpuDevice, shader);
	if(Ocean->Vertex) SDL_ReleaseGPUShader(GpuDevice,Ocean->Vertex);
	if(Ocean->Point) SDL_ReleaseGPUSampler(GpuDevice,Ocean->Point);
	if(Ocean->Linear) SDL_ReleaseGPUSampler(GpuDevice,Ocean->Linear);
	delete Ocean;
	Ocean = NULL;
	OceanReady = false;
	OceanReadyCascades = 0;
	++OceanGeneration;
}

bool SdlGpuFrame::Fail_Ocean(const char *reason)
{
	if(!OceanFailed) fprintf(stderr,"SdlGpuFrame: GPU ocean configuration unavailable: %s\n",reason);
	OceanFailed=true;Release_Ocean();return false;
}

bool SdlGpuFrame::Create_Ocean(WaterFftSpectrum::Configuration configuration)
{
	using namespace WaterFftSpectrum;
	const unsigned Resolution=configuration.resolution,Phases=configuration.phases;
	if(FailNextOceanRebuild) {FailNextOceanRebuild=false;return Fail_Ocean("injected allocation failure");}
	const SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
	if(!SDL_GPUTextureSupportsFormat(GpuDevice,SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,SDL_GPU_TEXTURETYPE_2D,usage))
		return Fail_Ocean("RGBA32F colour-target/sampler usage unsupported");
	Ocean=new OceanResources;Ocean->Configuration=configuration;
	SDL_GPUTextureCreateInfo texture={};texture.type=SDL_GPU_TEXTURETYPE_2D;
	texture.format=SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;texture.usage=usage;
	texture.width=texture.height=Resolution;texture.layer_count_or_depth=texture.num_levels=1;
	const bool computeRequested = Ocean_Compute_Requested(GpuDevice);
	const auto storageUsage = usage | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
	bool compute = computeRequested;
	auto createComputeTarget = [&] {
		if (compute) {
			SDL_GPUTextureCreateInfo storage = texture;
			storage.usage = storageUsage;
			if (SDL_GPUTextureSupportsFormat(GpuDevice, storage.format, storage.type, storage.usage)) {
				if (auto *target = SDL_CreateGPUTexture(GpuDevice, &storage)) return target;
			}
			compute = false;
		}
		return SDL_CreateGPUTexture(GpuDevice, &texture);
	};
	for(auto *&target:Ocean->Initial) target=SDL_CreateGPUTexture(GpuDevice,&texture);
	for(auto *&target:Ocean->Ping[0]) target=SDL_CreateGPUTexture(GpuDevice,&texture);
	for(auto *&target:Ocean->Ping[1]) target=createComputeTarget();
	texture.num_levels=Phases+1;
	// Array layers are independent render attachments in SDL/Vulkan. Keep the old
	// map allocation if this optional combined colour/sampler usage cannot be made.
	Ocean->ArrayOutput=WaterFftSampling::ArrayOutputEnabled()
		&& SDL_GPUTextureSupportsFormat(GpuDevice,texture.format,SDL_GPU_TEXTURETYPE_2D_ARRAY,usage);
	if(Ocean->ArrayOutput) {
		texture.type=SDL_GPU_TEXTURETYPE_2D_ARRAY;texture.layer_count_or_depth=6;
		if(!FailNextOceanArray) Ocean->Array=createComputeTarget();
		FailNextOceanArray=false;
		if(!Ocean->Array) Ocean->ArrayOutput=false;
	}
	if(!Ocean->ArrayOutput) {
		texture.type=SDL_GPU_TEXTURETYPE_2D;texture.layer_count_or_depth=1;
		for(auto *&target:Ocean->Maps) target=createComputeTarget();
		// One fragment binding leaves room for sun depth and smoke.
		texture.type=SDL_GPU_TEXTURETYPE_2D_ARRAY;texture.layer_count_or_depth=6;
		texture.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
		Ocean->Array=SDL_CreateGPUTexture(GpuDevice,&texture);
	}
	texture.type=SDL_GPU_TEXTURETYPE_2D;texture.layer_count_or_depth=1;texture.usage=usage;
	texture.num_levels=1;texture.width=Phases;Ocean->Butterfly=SDL_CreateGPUTexture(GpuDevice,&texture);
	for(auto *target:Ocean->Initial) if(!target) return Fail_Ocean(SDL_GetError());
	for(auto &pair:Ocean->Ping) for(auto *target:pair) if(!target) return Fail_Ocean(SDL_GetError());
	if(!Ocean->ArrayOutput) for(auto *target:Ocean->Maps) if(!target) return Fail_Ocean(SDL_GetError());
	if(!Ocean->Array || !Ocean->Butterfly) return Fail_Ocean(SDL_GetError());
	SDL_GPUSamplerCreateInfo sampler={};
	sampler.address_mode_u=sampler.address_mode_v=sampler.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
	sampler.min_filter=sampler.mag_filter=SDL_GPU_FILTER_NEAREST;sampler.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	Ocean->Point=SDL_CreateGPUSampler(GpuDevice,&sampler);
	sampler.min_filter=sampler.mag_filter=SDL_GPU_FILTER_LINEAR;
	sampler.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;sampler.max_lod=float(Phases);
	Ocean->Linear=SDL_CreateGPUSampler(GpuDevice,&sampler);
	if(!Ocean->Point || !Ocean->Linear) return Fail_Ocean(SDL_GetError());
	std::vector<unsigned char> spirv;std::string error;
	if(!SDL3_Compile_HLSL_To_SPIRV(VertexHlsl(),true,spirv,error) ||
		!(Ocean->Vertex=SDL3_Create_Shader(GpuDevice,spirv,true,error))) return Fail_Ocean(error.c_str());
	SDL_GPUColorTargetDescription targets[6]={};
	for(auto &target:targets) target.format=texture.format;
	for (unsigned variant = 0; variant < 2; ++variant) {
		const bool headedOnly = variant != 0;
		const std::string pixels[4] = {SpectrumHlsl(headedOnly), ButterflyHlsl(configuration, headedOnly),
			PostHlsl(headedOnly), Ocean_Mip_Hlsl(Ocean->ArrayOutput, headedOnly)};
		bool created = !(headedOnly && FailNextOceanHeaded);
		if (headedOnly) {
			FailNextOceanHeaded = false;
			if (!created)
				error = "injected headed producer failure";
		}
		for (unsigned i = 0; created && i < 4; ++i) {
			if (!SDL3_Compile_HLSL_To_SPIRV(pixels[i], false, spirv, error) ||
				!(Ocean->Pixels[variant][i] = SDL3_Create_Shader(GpuDevice, spirv, false, error))) {
				created = false;
				break;
			}
			SDL_GPUGraphicsPipelineCreateInfo pipeline = {};
			pipeline.vertex_shader = Ocean->Vertex;
			pipeline.fragment_shader = Ocean->Pixels[variant][i];
			pipeline.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
			pipeline.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
			pipeline.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
			pipeline.target_info.color_target_descriptions = targets;
			pipeline.target_info.num_color_targets = headedOnly ? 4 : 6;
			Ocean->Pipelines[variant][i] = SDL_CreateGPUGraphicsPipeline(GpuDevice, &pipeline);
			if (!Ocean->Pipelines[variant][i]) {
				error = SDL_GetError();
				created = false;
				break;
			}
		}
		if (!created) {
			if (!headedOnly)
				return Fail_Ocean(error.c_str());
			// The sparse producer is an optimization. Its optional failure must not
			// discard the existing full-quality producer on another backend.
			for (auto *&pipeline : Ocean->Pipelines[variant])
				if (pipeline) {
					SDL_ReleaseGPUGraphicsPipeline(GpuDevice, pipeline);
					pipeline = NULL;
				}
			for (auto *&shader : Ocean->Pixels[variant])
				if (shader) {
					SDL_ReleaseGPUShader(GpuDevice, shader);
					shader = NULL;
				}
			fprintf(stderr, "SdlGpuFrame: headed FFT producer unavailable; retaining all cascades: %s\n", error.c_str());
		} else if (headedOnly)
			Ocean->HeadedOutput = true;
	}
	if (computeRequested) {
		if (!compute)
			error = "FFT storage targets unavailable";
		else
			compute = Ocean->Create_Compute(GpuDevice, error);
		if (!compute) {
			Ocean->Release_Compute(GpuDevice);
			fprintf(stderr, "SdlGpuFrame: compute FFT unavailable; using raster FFT: %s\n", error.c_str());
		}
	}
	if(!Upload_Ocean_Spectrum())return Fail_Ocean(SDL_GetError());
	if (std::getenv("ZH_WATER_PROFILE"))
		fprintf(stderr, "[water-profile-fft-storage] resolution=%u mode=%s full_copies_per_update=%u headed_copies_per_update=%u producer=%s\n",
			Resolution, Ocean->ArrayOutput ? "array" : "legacy",
			6 * Phases + (Ocean->ArrayOutput ? 0 : 6 * (Phases + 1)),
			(Ocean->HeadedOutput ? 4 : 6) * (Phases + (Ocean->ArrayOutput ? 0 : Phases + 1)),
			compute ? "compute" : "raster");
	return true;
}

// Reuse pipelines and field storage; cycle the initial textures for in-flight readers.
bool SdlGpuFrame::Upload_Ocean_Spectrum(bool cycle)
{
    using namespace WaterFftSpectrum;
    const auto configuration=Ocean->Configuration;
    const unsigned Resolution=configuration.resolution,Phases=configuration.phases;
	const std::vector<float> initial=InitialSpectrum(configuration),butterfly=Butterfly(configuration);
	const Uint32 fieldBytes=Resolution*Resolution*4*sizeof(float),butterflyBytes=Phases*Resolution*4*sizeof(float);
	SDL_GPUTransferBufferCreateInfo transferInfo={};transferInfo.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transferInfo.size=fieldBytes*3+butterflyBytes;
	SDL_GPUTransferBuffer *transfer=SDL_CreateGPUTransferBuffer(GpuDevice,&transferInfo);
	if(!transfer) return false;
	void *mapped=SDL_MapGPUTransferBuffer(GpuDevice,transfer,false);
	if(!mapped) {SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return false;}
	memcpy(mapped,initial.data(),fieldBytes*3);memcpy((char*)mapped+fieldBytes*3,butterfly.data(),butterflyBytes);
	SDL_UnmapGPUTransferBuffer(GpuDevice,transfer);
	SDL_GPUCommandBuffer *commands=SDL_AcquireGPUCommandBuffer(GpuDevice);
	if(!commands) {SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return false;}
	SDL_GPUCopyPass *copy=SDL_BeginGPUCopyPass(commands);
	if(!copy) {SDL_CancelGPUCommandBuffer(commands);SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return false;}
	for(unsigned i=0;i<4;++i) {
		SDL_GPUTextureTransferInfo upload={};upload.transfer_buffer=transfer;upload.offset=i*fieldBytes;
		upload.pixels_per_row=i==3?Phases:Resolution;upload.rows_per_layer=Resolution;
		SDL_GPUTextureRegion region={};region.texture=i==3?Ocean->Butterfly:Ocean->Initial[i];
		region.w=upload.pixels_per_row;region.h=Resolution;region.d=1;
		SDL_UploadToGPUTexture(copy,&upload,&region,cycle);
	}
	SDL_EndGPUCopyPass(copy);
	const bool submitted=SerializeSubmits?Submit(commands):Submit_Flush(commands);
	SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);
	if(!submitted) return false;
	Ocean->TuningRevision=WaterTuning::SpectrumRevision();
	if (WaterCleanSpectrum::Enabled()) Ocean->SpectrumInputs = cleanSpectrumInputs();
	WaterVesselBuoyancy::RenderSwell().Prepare(Resolution,initial);
	return true;
}

void SdlGpuFrame::Prewarm_Ocean(unsigned resolution)
{
	// Leave an existing field alone. Prepare_Ocean owns resolution changes and
	// rollback, and will still choose the phase of the first actual water draw.
	if (Ocean || OceanFailed) return;
	if (!Create_Ocean(WaterFftSpectrum::ForResolution(resolution)))
		OceanFailed = false; // a failed speculative allocation must not disable the normal path
}

bool SdlGpuFrame::Prepare_Ocean(float time, unsigned resolution, unsigned cascades)
{
	using namespace WaterFftSpectrum;
	if (!std::isfinite(time) || (cascades != AllCascades &&cascades != HeadedCascades))
		return false;
	const auto requested=WaterFftSpectrum::ForResolution(resolution);
	if(OceanRequestedResolution!=requested.resolution) {OceanFailedResolution=0;OceanRequestedResolution=requested.resolution;}
	const bool boundary=OceanPrepareFrame!=WaterFrame;
	OceanPrepareFrame=WaterFrame;
	const bool rebuild=!Ocean || (boundary && Ocean->Configuration.resolution!=requested.resolution
		&& OceanFailedResolution!=requested.resolution);
	if(OceanFailed && !Ocean && OceanFailedResolution==requested.resolution) return false;
	if (WaterCleanSpectrum::Enabled() && boundary && !rebuild && Ocean->TuningRevision!=WaterTuning::SpectrumRevision()) {
		if (Ocean->SpectrumInputs == cleanSpectrumInputs()) {
			Ocean->TuningRevision = WaterTuning::SpectrumRevision();
		} else {
			if ((!Commands.empty() || !Uploads.empty()) && !Flush()) return false;
			if (!Upload_Ocean_Spectrum(true)) return false; // Keep the accepted resources and retry next frame.
			OceanReady=false; OceanReadyCascades=0; ++OceanGeneration;
		}
	}
	if (!rebuild && OceanReady &&time == OceanTime && (OceanReadyCascades &cascades) == cascades)
		return true;
	const bool completion = !rebuild && OceanReady &&time == OceanTime;
	// Submit CPU readers before replacing or updating resources. SDL retains submitted handles.
	if((!Commands.empty() || !Uploads.empty()) && !Flush()) return false;
	OceanResources *previous=rebuild?Ocean:NULL;
	const bool previousReady=OceanReady;const float previousTime=OceanTime;
	const unsigned previousCascades = OceanReadyCascades;
	if (rebuild) {
		Ocean = NULL;
		OceanReady = false;
		OceanReadyCascades = 0;
		OceanFailed = false;
	}
	auto failure=[&](const char *reason) {
		Fail_Ocean(reason);OceanFailedResolution=requested.resolution;
		if (previous) {
			Ocean = previous;
			OceanReady = previousReady;
			OceanTime = previousTime;
			OceanReadyCascades = previousCascades;
			OceanFailed = false;
			OceanFailedResolution = requested.resolution;
			return OceanReady && (OceanReadyCascades &cascades) == cascades;
		}
		return false;
	};
	if(rebuild && !Create_Ocean(requested)) {
		OceanFailedResolution=requested.resolution;
		if (previous) {
			Ocean = previous;
			OceanReady = previousReady;
			OceanTime = previousTime;
			OceanReadyCascades = previousCascades;
			OceanFailed = false;
			OceanFailedResolution = requested.resolution;
			return OceanReady && (OceanReadyCascades &cascades) == cascades;
		}
		return false;
	}
	if (cascades == HeadedCascades && !Ocean->HeadedOutput)
		cascades = AllCascades;
	const bool headedOnly = cascades == HeadedCascades;
	bool compute = Ocean->Compute[0] != nullptr;
	if (!Update_Ocean_Maps(time, headedOnly, compute)) {
		if (!compute) return failure(SDL_GetError());
		fprintf(stderr, "SdlGpuFrame: compute FFT update failed; using raster FFT: %s\n", SDL_GetError());
		Ocean->Release_Compute(GpuDevice);
		compute = false;
		if (!Update_Ocean_Maps(time, headedOnly, false)) return failure(SDL_GetError());
	}
	if(previous) {
		OceanResources *replacement=Ocean;Ocean=previous;Release_Ocean();Ocean=replacement;
	}
	if(rebuild) OceanFailedResolution=0;
	// Only an additive same-phase completion may preserve a prepared draw's
	// generation. Phase changes (even away and back) and replacements invalidate it.
	if (!completion)
		++OceanGeneration;
	OceanTime = time;
	OceanReady = true;
	OceanReadyCascades = cascades;
	++OceanUpdates;
	const unsigned mapCount = headedOnly ? 4 : 6;
	const unsigned Phases = Ocean->Configuration.phases;
	OceanPasses += compute ? mapCount + Phases : 2 + 3 * Phases;
	OceanCopies += mapCount * Phases + (Ocean->ArrayOutput ? 0 : mapCount * (Phases + 1));
	return true;
}

bool SdlGpuFrame::Update_Ocean_Maps(float time, bool headedOnly, bool compute)
{
	using namespace WaterFftSpectrum;
	const unsigned Resolution=Ocean->Configuration.resolution,Phases=Ocean->Configuration.phases;
	const unsigned firstMap = headedOnly ? 2 : 0;
	const Uint64 started=SDL_GetTicksNS();
	SDL_GPUCommandBuffer *commands=SDL_AcquireGPUCommandBuffer(GpuDevice);
	if(!commands) return false;
	SDL_PushGPUDebugGroup(commands,"Modern water FFT");
	Reset_Water_Timestamps(commands);
	const unsigned timestamp = Begin_Water_Timestamps(commands, SdlWaterGpuTiming::Fft);
	SDL_GPUTexture *maps[6];for(unsigned i=0;i<6;++i) maps[i]=Ocean->Map(i);
	float parameters[8]={float(Resolution),time,0,0,Sizes[0],Sizes[1],Sizes[2],0};
	bool ok = !compute || Ocean->Dispatch_Compute(commands, time, firstMap);
	if (!compute) {
		ok = Ocean->Pass(commands, 0, Ocean->Ping[0], Ocean->Initial, 3, parameters, false, headedOnly);
		unsigned ping=0;
		for (unsigned axis = 0; ok && axis < 2; ++axis) {
			for (unsigned phase = 0; ok && phase < Phases; ++phase) {
				SDL_GPUTexture *sources[7];
				for (unsigned i = 0; i < 6; ++i) sources[i] = Ocean->Ping[ping][i];
				sources[6] = Ocean->Butterfly;
				parameters[2] = float(phase);
				parameters[3] = float(axis);
				ok = Ocean->Pass(commands, 1, Ocean->Ping[1 - ping], sources, 7, parameters, false, headedOnly);
				ping = 1 - ping;
			}
		}
		if (ok)
			ok = Ocean->Pass(commands, 2, maps, Ocean->Ping[ping], 6, parameters, Ocean->ArrayOutput, headedOnly);
	}
	for(unsigned level=1;ok && level<=Phases;++level) {
		parameters[2]=float(level);
		ok = Ocean->Pass(commands, 3, Ocean->Ping[0], maps, 6, parameters, false, headedOnly);
		if(!ok) break;
		SDL_GPUCopyPass *copy=SDL_BeginGPUCopyPass(commands);
		if(!copy) {ok=false;break;}
		for (unsigned i = firstMap; i < 6; ++i) {
			SDL_GPUTextureLocation source={};source.texture=Ocean->Ping[0][i];
			SDL_GPUTextureLocation destination={};destination.texture=maps[i];destination.layer=Ocean->ArrayOutput?i:0;destination.mip_level=level;
			SDL_CopyGPUTextureToTexture(copy,&source,&destination,Resolution>>level,Resolution>>level,1,false);
		}
		SDL_EndGPUCopyPass(copy);
	}
	if(ok && !Ocean->ArrayOutput) {
		SDL_GPUCopyPass *copy=SDL_BeginGPUCopyPass(commands);
		if(!copy) ok=false;
		else {
			for (unsigned layer = firstMap; layer < 6; ++layer)
				for (unsigned level = 0; level <= Phases; ++level) {
					SDL_GPUTextureLocation source={};source.texture=Ocean->Maps[layer];source.mip_level=level;
				SDL_GPUTextureLocation destination={};destination.texture=Ocean->Array;
				destination.layer=layer;destination.mip_level=level;
				SDL_CopyGPUTextureToTexture(copy,&source,&destination,Resolution>>level,Resolution>>level,1,false);
			}
			SDL_EndGPUCopyPass(copy);
		}
	}
	SDL_PopGPUDebugGroup(commands);
	if(!ok) {
		const std::string reason = SDL_GetError();
		if (WaterTimerBatch == commands) {
			WaterTimerBatch = nullptr;
			if (!compute) ++WaterGpuTiming.Missing;
		}
		if (!SDL_CancelGPUCommandBuffer(commands)) return false;
		return SDL_SetError("could not record FFT passes: %s", reason.c_str());
	}
	End_Water_Timestamps(commands, timestamp);
	ok=SerializeSubmits?Submit(commands):Submit_Flush(commands);
	FlushMs+=double(SDL_GetTicksNS()-started)/1.0e6;++Flushes;++FlushesTotal;
	return ok;
}

WaterFftSpectrum::Configuration SdlGpuFrame::Ocean_Configuration() const
{
	return Ocean?Ocean->Configuration:WaterFftSpectrum::ForResolution(256);
}

bool SdlGpuFrame::Ocean_Array_Output() const
{
	return OceanReady && Ocean && Ocean->ArrayOutput;
}

bool SdlGpuFrame::Ocean_Uses_Compute_Fft() const
{
	return OceanReady && Ocean && Ocean->Compute[0];
}

void SdlGpuFrame::Fail_Next_Ocean_Compute_Pass_For_Test()
{
	if (Ocean) Ocean->FailNextComputePass = true;
}

SDL_GPUTexture *SdlGpuFrame::Ocean_Map(unsigned int index) const
{
	return OceanReady && Ocean && index<6?Ocean->Map(index):NULL;
}

SDL_GPUTexture *SdlGpuFrame::Ocean_Array() const
{
	return OceanReady && Ocean?Ocean->Array:NULL;
}

SDL_GPUSampler *SdlGpuFrame::Ocean_Sampler() const
{
	return OceanReady && Ocean?Ocean->Linear:NULL;
}

// Compact, camera-independent coastal history. Every native texture has fixed format
// and extent owned here; callers cannot substitute an unverified sampler attachment.
struct SdlGpuFrame::CoastalSurfResources
{
	SDL_GPUDevice *Device;
	SDL_GPUTexture *Domain[5]={}, *State[3]={}, *Input=NULL;
	SDL_GPUShader *Vertex=NULL, *Pixels[2]={};
	SDL_GPUGraphicsPipeline *Pipelines[2]={},*IncidentPipeline=NULL;
	SDL_GPUShader *IncidentPixel=NULL;
	SDL_GPUSampler *Point=NULL;
	WaterCoastalSurf::Clock Clock;
	std::vector<float> Payload;
	uint64_t Revision=0;
	unsigned Count=0,Active=0;
	double Spacing=0;
	bool Ready=false,IncidentArrayOutput=false;

	explicit CoastalSurfResources(SDL_GPUDevice *device):Device(device) {}
	~CoastalSurfResources() {
		if(IncidentPipeline) SDL_ReleaseGPUGraphicsPipeline(Device,IncidentPipeline);
		if(IncidentPixel) SDL_ReleaseGPUShader(Device,IncidentPixel);
		for(auto *pipeline:Pipelines) if(pipeline) SDL_ReleaseGPUGraphicsPipeline(Device,pipeline);
		for(auto *pixel:Pixels) if(pixel) SDL_ReleaseGPUShader(Device,pixel);
		if(Vertex) SDL_ReleaseGPUShader(Device,Vertex);
		if(Point) SDL_ReleaseGPUSampler(Device,Point);
		for(auto *texture:Domain) if(texture) SDL_ReleaseGPUTexture(Device,texture);
		for(auto *texture:State) if(texture) SDL_ReleaseGPUTexture(Device,texture);
		if(Input) SDL_ReleaseGPUTexture(Device,Input);
	}
	bool CreateIncident(bool textureArray) {
		if(IncidentPipeline && IncidentArrayOutput==textureArray) return true;
		std::string source,error;std::vector<unsigned char> spirv;
		if(!WaterCoastalIncident::PixelSource(source,textureArray)
			|| !SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error)) return false;
		unsigned samplers=0,uniforms=0;SDL3_Shader_Slots(spirv,false,samplers,uniforms);
		if(samplers!=WaterCoastalIncident::SamplerCount || uniforms!=1) return false;
		SDL_GPUShader *pixel=SDL3_Create_Shader(Device,spirv,false,error);if(!pixel) return false;
		SDL_GPUColorTargetDescription target={};target.format=SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
		SDL_GPUGraphicsPipelineCreateInfo info={};info.vertex_shader=Vertex;info.fragment_shader=pixel;
		info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;
		info.rasterizer_state.fill_mode=SDL_GPU_FILLMODE_FILL;
		info.target_info.color_target_descriptions=&target;info.target_info.num_color_targets=1;
		SDL_GPUGraphicsPipeline *pipeline=SDL_CreateGPUGraphicsPipeline(Device,&info);
		if(!pipeline){SDL_ReleaseGPUShader(Device,pixel);return false;}
		if(IncidentPipeline) SDL_ReleaseGPUGraphicsPipeline(Device,IncidentPipeline);
		if(IncidentPixel) SDL_ReleaseGPUShader(Device,IncidentPixel);
		IncidentPixel=pixel;IncidentPipeline=pipeline;IncidentArrayOutput=textureArray;return true;
	}
	bool IncidentPass(SDL_GPUCommandBuffer *commands,SDL_GPUTexture *const *ocean,
		SDL_GPUSampler *oceanSampler,float time) {
		if(!commands || !Input || !IncidentPipeline || !oceanSampler) return false;
		SDL_GPUTextureSamplerBinding bindings[WaterCoastalIncident::SamplerCount]={};
		for(unsigned i=0;i<4;++i) {
			if(!Domain[i] || !ocean[i] || Domain[i]==Input || ocean[i]==Input) return false;
			bindings[i].texture=Domain[i];bindings[i].sampler=Point;
			bindings[4+i].texture=ocean[i];bindings[4+i].sampler=oceanSampler;
		}
		SDL_GPUColorTargetInfo target={};target.texture=Input;
		target.load_op=SDL_GPU_LOADOP_DONT_CARE;target.store_op=SDL_GPU_STOREOP_STORE;
		SDL_GPURenderPass *pass=SDL_BeginGPURenderPass(commands,&target,1,NULL);if(!pass) return false;
		SDL_BindGPUGraphicsPipeline(pass,IncidentPipeline);
		SDL_BindGPUFragmentSamplers(pass,0,bindings,WaterCoastalIncident::SamplerCount);
		const SDL_GPUViewport viewport={0,0,float(WaterCoastalSurf::AtlasSide),float(WaterCoastalSurf::AtlasSide),0,1};
		SDL_SetGPUViewport(pass,&viewport);
		const WaterCoastalIncident::Parameters parameters{time,float(Count),0,0};
		SDL_PushGPUFragmentUniformData(commands,0,&parameters,sizeof(parameters));
		SDL_DrawGPUPrimitives(pass,3,1,0,0);SDL_EndGPURenderPass(pass);return true;
	}
	bool Pass(SDL_GPUCommandBuffer *commands,unsigned which,SDL_GPUTexture *destination,
		SDL_GPUTexture **sources,unsigned count,const float parameters[4]) {
		if(!commands || which>=2 || !destination || count!=(which?2u:5u)) return false;
		for(unsigned i=0;i<count;++i) if(!sources[i] || sources[i]==destination) return false;
		SDL_GPUColorTargetInfo target={};target.texture=destination;
		target.load_op=SDL_GPU_LOADOP_DONT_CARE;target.store_op=SDL_GPU_STOREOP_STORE;
		// No cycling: all older readers have already been submitted before this update.
		SDL_GPURenderPass *pass=SDL_BeginGPURenderPass(commands,&target,1,NULL);
		if(!pass) return false;
		SDL_BindGPUGraphicsPipeline(pass,Pipelines[which]);
		SDL_GPUTextureSamplerBinding bindings[5]={};
		for(unsigned i=0;i<count;++i){bindings[i].texture=sources[i];bindings[i].sampler=Point;}
		SDL_BindGPUFragmentSamplers(pass,0,bindings,count);
		const SDL_GPUViewport viewport={0,0,float(WaterCoastalSurf::AtlasSide),float(WaterCoastalSurf::AtlasSide),0,1};
		SDL_SetGPUViewport(pass,&viewport);
		SDL_PushGPUFragmentUniformData(commands,0,parameters,4*sizeof(float));
		SDL_DrawGPUPrimitives(pass,3,1,0,0);
		SDL_EndGPURenderPass(pass);return true;
	}
};

static std::string Coastal_Surf_Pixel_Source(bool diffusion)
{
	std::string source;
	const unsigned count=diffusion?2:5;
	for(unsigned i=0;i<count;++i) source+="Texture2D<float4> T"+std::to_string(i)+" : register(t"+std::to_string(i)+", space2);\n";
	source+="cbuffer SurfParameters : register(b0, space3) { float4 Parameters; };\n";
	source+=WaterCoastalSurf::Source();
	if(diffusion) source+=R"SURF(
float4 surfNeighbour(float id) {
    if(!isfinite(id)||id<1||id>Parameters.x||id!=floor(id)) return float4(-1,0,0,-1);
    uint at=(uint)id-1;return T0.Load(int3(at%256,at/256,0));
}
float4 main(float4 position:SV_Position):SV_Target0 {
    uint2 pixel=(uint2)position.xy;uint index=pixel.y*256+pixel.x;
    if(index>=(uint)Parameters.x) return float4(0,0,0,-1);
    float4 centre=T0.Load(int3(pixel,0)),ids=T1.Load(int3(pixel,0));
    uint mask=0;float4 a=0,b=0,c=0,d=0;
    if(ids.x!=0){mask|=1;a=surfNeighbour(ids.x);}
    if(ids.y!=0){mask|=2;b=surfNeighbour(ids.y);}
    if(ids.z!=0){mask|=4;c=surfNeighbour(ids.z);}
    if(ids.w!=0){mask|=8;d=surfNeighbour(ids.w);}
    return waterSurfDiffuse(centre,a,b,c,d,mask,Parameters.z,Parameters.y);
}
)SURF";
	else source+=R"SURF(
float4 main(float4 position:SV_Position):SV_Target0 {
    uint2 pixel=(uint2)position.xy;uint index=pixel.y*256+pixel.x;
    if(index>=(uint)Parameters.x || Parameters.w>1.5) return float4(0,0,0,-1);
    WaterSurfContext context;
    context.coast=T2.Load(int3(pixel,0));context.surface=T3.Load(int3(pixel,0));
    context.admission=T4.Load(int3(pixel,0));
    return waterSurfAdvance(context,T1.Load(int3(pixel,0)),T0.Load(int3(pixel,0)),
        Parameters.y,Parameters.w<.5);
}
)SURF";
	return source;
}

void SdlGpuFrame::Release_Coastal_Surf()
{
	Release_Coastal_Surf_View();
	if(!CoastalSurf) return;
	// Set_Target does not retain a resource. Do not leave an owned attachment as
	// the implicit destination of a later clear after revision replacement/clear.
	bool owned=CurrentTarget.Colour==CoastalSurf->Input;
	for(auto *texture:CoastalSurf->Domain) owned|=CurrentTarget.Colour==texture;
	for(auto *texture:CoastalSurf->State) owned|=CurrentTarget.Colour==texture;
	if(TargetSet && owned){TargetSet=false;CurrentTarget={};}
	delete CoastalSurf;CoastalSurf=NULL;
}

bool SdlGpuFrame::Clear_Coastal_Surf()
{
	// A recorded draw may still reference any exposed state or domain texture.
	if((!Commands.empty() || !Uploads.empty()) && !Flush()) return false;
	Release_Coastal_Surf();return true;
}

bool SdlGpuFrame::Install_Coastal_Surf(uint64_t revision,
	const std::vector<WaterCoastalSurf::Node> &nodes,double spacing)
{
	using namespace WaterCoastalSurf;
	if(!revision || !ValidGraph(nodes,spacing)) return false;
	if(nodes.empty()) return Clear_Coastal_Surf();
	const size_t plane=size_t(MaxNodes)*4;
	std::vector<float> payload(plane*5,0);
	for(size_t i=0;i<nodes.size();++i) {
		const Node &node=nodes[i];const Context &c=node.context;
		float *world=payload.data()+i*4,*coast=payload.data()+plane+i*4;
		float *surface=payload.data()+plane*2+i*4,*admission=payload.data()+plane*3+i*4;
		float *neighbours=payload.data()+plane*4+i*4;
		world[0]=node.world[0];world[1]=node.world[1];world[2]=node.world[2];
		coast[0]=c.depth;coast[1]=c.distance;coast[2]=c.outwardX;coast[3]=c.outwardY;
		surface[0]=c.exposure;surface[1]=c.offshore;surface[2]=c.analyticDamping;surface[3]=c.spectralDamping;
		admission[0]=c.wet;admission[1]=c.admitted;
		for(unsigned side=0;side<4;++side) neighbours[side]=float(node.neighbour[side]);
	}
	if(CoastalSurf && CoastalSurf->Revision==revision) {
		// Revision is an immutable domain identity. Repeated binds neither clear history
		// nor silently accept changed bytes under a stale revision.
		return CoastalSurf->Count==nodes.size() && CoastalSurf->Spacing==spacing
			&& CoastalSurf->Payload.size()==payload.size()
			&& memcmp(CoastalSurf->Payload.data(),payload.data(),payload.size()*sizeof(float))==0;
	}
	const SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
	if(!SDL_GPUTextureSupportsFormat(GpuDevice,SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,
		SDL_GPU_TEXTURETYPE_2D,usage)) return false; // retain the existing water fallback
	std::unique_ptr<CoastalSurfResources> next(new CoastalSurfResources(GpuDevice));
	next->Revision=revision;next->Count=unsigned(nodes.size());next->Spacing=spacing;next->Payload=std::move(payload);
	SDL_GPUTextureCreateInfo info={};info.type=SDL_GPU_TEXTURETYPE_2D;
	info.format=SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;info.usage=usage;
	info.width=info.height=AtlasSide;info.layer_count_or_depth=info.num_levels=1;
	for(auto *&texture:next->Domain) texture=SDL_CreateGPUTexture(GpuDevice,&info);
	for(auto *&texture:next->State) texture=SDL_CreateGPUTexture(GpuDevice,&info);
	next->Input=SDL_CreateGPUTexture(GpuDevice,&info);
	for(auto *texture:next->Domain) if(!texture) return false;
	for(auto *texture:next->State) if(!texture) return false;
	if(!next->Input) return false;
	SDL_GPUSamplerCreateInfo sampler={};
	sampler.address_mode_u=sampler.address_mode_v=sampler.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
	sampler.min_filter=sampler.mag_filter=SDL_GPU_FILTER_NEAREST;sampler.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	next->Point=SDL_CreateGPUSampler(GpuDevice,&sampler);if(!next->Point) return false;
	std::vector<unsigned char> spirv;std::string error;
	if(!SDL3_Compile_HLSL_To_SPIRV(WaterFftSpectrum::VertexHlsl(),true,spirv,error)
		|| !(next->Vertex=SDL3_Create_Shader(GpuDevice,spirv,true,error))) return false;
	for(unsigned which=0;which<2;++which) {
		if(!SDL3_Compile_HLSL_To_SPIRV(Coastal_Surf_Pixel_Source(which!=0),false,spirv,error)) return false;
		unsigned samplers=0,uniforms=0;SDL3_Shader_Slots(spirv,false,samplers,uniforms);
		if(samplers!=(which?2u:5u) || uniforms!=1) return false;
		next->Pixels[which]=SDL3_Create_Shader(GpuDevice,spirv,false,error);if(!next->Pixels[which]) return false;
		SDL_GPUColorTargetDescription target={};target.format=info.format;
		SDL_GPUGraphicsPipelineCreateInfo pipeline={};pipeline.vertex_shader=next->Vertex;
		pipeline.fragment_shader=next->Pixels[which];pipeline.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
		pipeline.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;pipeline.rasterizer_state.fill_mode=SDL_GPU_FILLMODE_FILL;
		pipeline.target_info.color_target_descriptions=&target;pipeline.target_info.num_color_targets=1;
		next->Pipelines[which]=SDL_CreateGPUGraphicsPipeline(GpuDevice,&pipeline);
		if(!next->Pipelines[which]) return false;
	}
	const Uint32 bytes=Uint32(plane*sizeof(float));
	SDL_GPUTransferBufferCreateInfo transferInfo={};transferInfo.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transferInfo.size=bytes*9; // five domain, three state, one incident texture: 9 MiB maximum
	SDL_GPUTransferBuffer *transfer=SDL_CreateGPUTransferBuffer(GpuDevice,&transferInfo);
	if(!transfer) return false;
	float *mapped=static_cast<float *>(SDL_MapGPUTransferBuffer(GpuDevice,transfer,false));
	if(!mapped){SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return false;}
	memcpy(mapped,next->Payload.data(),bytes*5);
	memset(mapped+plane*5,0,bytes*4);
	for(unsigned state=0;state<3;++state) for(unsigned i=0;i<MaxNodes;++i) mapped[plane*(5+state)+i*4+3]=-1;
	// Until the producer writes a real incident field, this valid still field cannot emit.
	for(unsigned i=0;i<MaxNodes;++i) mapped[plane*8+i*4+3]=1;
	SDL_UnmapGPUTransferBuffer(GpuDevice,transfer);
	// The old resources remain intact on every allocation/compile/upload-recording failure.
	if((!Commands.empty() || !Uploads.empty()) && !Flush()) {
		SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return false;
	}
	SDL_GPUCommandBuffer *commands=SDL_AcquireGPUCommandBuffer(GpuDevice);
	if(!commands){SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return false;}
	SDL_GPUCopyPass *copy=SDL_BeginGPUCopyPass(commands);
	if(!copy){SDL_CancelGPUCommandBuffer(commands);SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return false;}
	for(unsigned i=0;i<9;++i) {
		SDL_GPUTextureTransferInfo upload={};upload.transfer_buffer=transfer;upload.offset=i*bytes;
		upload.pixels_per_row=upload.rows_per_layer=AtlasSide;
		SDL_GPUTextureRegion region={};region.texture=i<5?next->Domain[i]:i<8?next->State[i-5]:next->Input;
		region.w=region.h=AtlasSide;region.d=1;SDL_UploadToGPUTexture(copy,&upload,&region,false);
	}
	SDL_EndGPUCopyPass(copy);
	const bool submitted=SerializeSubmits?Submit(commands):Submit_Flush(commands);
	SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);
	if(!submitted) return false;
	Release_Coastal_Surf();CoastalSurf=next.release();++CoastalSurfInstalls;
	return true;
}

SdlTarget SdlGpuFrame::Coastal_Surf_Field_Target(uint64_t revision) const
{
	SdlTarget target={};
	target.ColourFormat=SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
	if(CoastalSurf && CoastalSurf->Revision==revision) {
		target.Colour=CoastalSurf->Input;target.Width=target.Height=WaterCoastalSurf::AtlasSide;
	}
	return target;
}

bool SdlGpuFrame::Coastal_Surf_Field_Due(uint64_t revision,double time) const
{
	if(!CoastalSurf || CoastalSurf->Revision!=revision) return false;
	const auto action=CoastalSurf->Clock.Inspect(revision,time).action;
	return action==WaterCoastalSurf::Action::Sample || action==WaterCoastalSurf::Action::GapDecay;
}

bool SdlGpuFrame::Prepare_Coastal_Surf(uint64_t revision,double time,const SdlTarget &field)
{
	return Prepare_Coastal_Surf_Impl(revision,time,field,false);
}

bool SdlGpuFrame::Prepare_Coastal_Surf_From_Ocean(uint64_t revision,double time)
{
	return Prepare_Coastal_Surf_Impl(revision,time,Coastal_Surf_Field_Target(revision),true);
}

bool SdlGpuFrame::Prepare_Coastal_Surf_Impl(uint64_t revision,double time,const SdlTarget &field,bool fromOcean)
{
	using namespace WaterCoastalSurf;
	if(!CoastalSurf || !revision || CoastalSurf->Revision!=revision
		|| field.Colour!=CoastalSurf->Input || field.Depth || field.Width!=AtlasSide || field.Height!=AtlasSide) return false;
	const Plan plan=CoastalSurf->Clock.Inspect(revision,time);
	if(plan.action==Action::Invalid) return false;
	if(plan.action==Action::None) return CoastalSurf->Clock.Commit(revision,plan);
	const bool incident=fromOcean && (plan.action==Action::Sample || plan.action==Action::GapDecay);
	if(incident) {
		// This is the same float multiply used by the ordinary water draw. A stale,
		// missing, or differently phased ocean must not advance source history.
		const float phase=float(time)*WaterFftSampling::TimeScale;
		if (!std::isfinite(phase) || !OceanReady || !Ocean || OceanTime != phase
			|| (OceanReadyCascades & 3u) != 3u
			|| !Ocean->Linear || !CoastalSurf->CreateIncident(Ocean->ArrayOutput))
			return false;
		for(unsigned i=0;i<4;++i) if(!Ocean->Map(i)) return false;
	}
	// Includes caller writes into Input and any earlier draws sampling the current State.
	if((!Commands.empty() || !Uploads.empty()) && !Flush()) return false;
	SDL_GPUCommandBuffer *commands=SDL_AcquireGPUCommandBuffer(GpuDevice);if(!commands) return false;
	const unsigned reaction=(CoastalSurf->Active+1)%3,final=(CoastalSurf->Active+2)%3;
	SDL_GPUTexture *inputs[5]={CoastalSurf->State[CoastalSurf->Active],CoastalSurf->Input,
		CoastalSurf->Domain[1],CoastalSurf->Domain[2],CoastalSurf->Domain[3]};
	const float parameters[4]={float(CoastalSurf->Count),float(plan.elapsed),float(CoastalSurf->Spacing),
		plan.action==Action::Reset?2.0f:plan.action==Action::GapDecay?1.0f:0.0f};
	// The producer output is sampled only after ending its attachment pass. Keeping
	// all three passes in this command buffer makes failure/clock commitment atomic.
	SDL_GPUTexture *maps[4]={};if(incident) for(unsigned i=0;i<4;++i) maps[i]=Ocean->Map(i);
	bool ok=!incident || CoastalSurf->IncidentPass(commands,maps,Ocean->Linear,float(time));
	if(ok) ok=CoastalSurf->Pass(commands,0,CoastalSurf->State[reaction],inputs,5,parameters);
	unsigned next=reaction;
	if(ok && plan.action==Action::Sample) {
		SDL_GPUTexture *sources[2]={CoastalSurf->State[reaction],CoastalSurf->Domain[4]};
		ok=CoastalSurf->Pass(commands,1,CoastalSurf->State[final],sources,2,parameters);next=final;
	}
	if(!ok){SDL_CancelGPUCommandBuffer(commands);return false;}
	const Uint64 started=SDL_GetTicksNS();
	ok=SerializeSubmits?Submit(commands):Submit_Flush(commands);
	FlushMs+=double(SDL_GetTicksNS()-started)/1.0e6;++Flushes;++FlushesTotal;
	if(!ok) return false;
	// Commit only after every GPU write is accepted. Earlier state stays addressable on failure.
	if(!CoastalSurf->Clock.Commit(revision,plan)){CoastalSurf->Ready=false;return false;}
	CoastalSurf->Active=next;CoastalSurf->Ready=true;++CoastalSurfUpdates;return true;
}

SDL_GPUTexture *SdlGpuFrame::Coastal_Surf_State(uint64_t revision) const
{
	return CoastalSurf && CoastalSurf->Ready && CoastalSurf->Revision==revision
		?CoastalSurf->State[CoastalSurf->Active]:NULL;
}
SDL_GPUTexture *SdlGpuFrame::Coastal_Surf_Domain(unsigned index,uint64_t revision) const
{
	return CoastalSurf && CoastalSurf->Revision==revision && index<5?CoastalSurf->Domain[index]:NULL;
}
SDL_GPUSampler *SdlGpuFrame::Coastal_Surf_Sampler(uint64_t revision) const
{
	return CoastalSurf && CoastalSurf->Revision==revision?CoastalSurf->Point:NULL;
}
double SdlGpuFrame::Coastal_Surf_Time(uint64_t revision) const
{
	return CoastalSurf && CoastalSurf->Ready && CoastalSurf->Revision==revision?CoastalSurf->Clock.SampledTime():0;
}
unsigned SdlGpuFrame::Coastal_Surf_Nodes(uint64_t revision) const
{
	return CoastalSurf && CoastalSurf->Revision==revision?CoastalSurf->Count:0;
}

// One global view allocation set, independent of the fixed-world history atlas.
struct SdlGpuFrame::CoastalSurfViewResources
{
    SDL_GPUDevice *Device;
    SDL_GPUTexture *Ids=NULL,*Weights=NULL,*Output=NULL;
    SDL_GPUShader *Pixel=NULL;
    SDL_GPUGraphicsPipeline *Pipeline=NULL;
    SDL_GPUSampler *Linear=NULL;
    WaterCoastalView::Mapping Mapping={};
    std::vector<WaterCoastalSurf::Lookup> Lookups;
    uint64_t Revision=0,HistoryUpdate=0;
    double Level=0,Time=0;
    bool Pending=true,Ready=false;
    explicit CoastalSurfViewResources(SDL_GPUDevice *device):Device(device) {}
    ~CoastalSurfViewResources() {
        if(Pipeline)SDL_ReleaseGPUGraphicsPipeline(Device,Pipeline);
        if(Pixel)SDL_ReleaseGPUShader(Device,Pixel);
        if(Linear)SDL_ReleaseGPUSampler(Device,Linear);
        if(Ids)SDL_ReleaseGPUTexture(Device,Ids);
        if(Weights)SDL_ReleaseGPUTexture(Device,Weights);
        if(Output)SDL_ReleaseGPUTexture(Device,Output);
    }
};

static const char *Coastal_Surf_View_Pixel_Source()
{
    return R"VIEW(
Texture2D<float4> Ids:register(t0,space2);
Texture2D<float4> Weights:register(t1,space2);
Texture2D<float4> State:register(t2,space2);
Texture2D<float4> World:register(t3,space2);
cbuffer ViewParameters:register(b0,space3){float4 Parameters;};
float4 main(float4 position:SV_Position):SV_Target0 {
    uint2 pixel=(uint2)position.xy;
    float4 ids=Ids.Load(int3(pixel,0)),weights=Weights.Load(int3(pixel,0));
    if(!all(isfinite(ids))||!all(isfinite(weights))||any(weights<0)||any(weights>1)
        ||dot(weights,float4(1,1,1,1))>1.000001)return 0;
    float2 moments=0;
    [unroll]for(uint i=0;i<4;++i) {
        float id=ids[i],weight=weights[i];
        if(weight<=0)continue;
        if(id<1||id>Parameters.x||id!=floor(id))continue;
        uint at=(uint)id-1;int3 cell=int3(at%256,at/256,0);
        float4 world=World.Load(cell),state=State.Load(cell);
        if(!all(isfinite(world))||world.z!=Parameters.y||!all(isfinite(state))
            ||state.x<0||state.x>16||state.y<0||state.y>1024
            ||abs(state.z)>64||state.w< -1||state.w>1.2)continue;
        // Missing, invalid and wrong-level contributions remain zero. Never
        // normalize surviving weights or convert density into coverage here.
        moments+=weight*state.xy;
    }
    return float4(moments,0,0);
}
)VIEW";
}

void SdlGpuFrame::Release_Coastal_Surf_View()
{
    if(!CoastalSurfView)return;
    if(TargetSet && (CurrentTarget.Colour==CoastalSurfView->Ids
        ||CurrentTarget.Colour==CoastalSurfView->Weights||CurrentTarget.Colour==CoastalSurfView->Output)) {
        TargetSet=false;CurrentTarget={};
    }
    delete CoastalSurfView;CoastalSurfView=NULL;
}

bool SdlGpuFrame::Clear_Coastal_Surf_View()
{
    if((!Commands.empty()||!Uploads.empty())&&!Flush())return false;
    Release_Coastal_Surf_View();return true;
}

bool SdlGpuFrame::Set_Coastal_Surf_View(uint64_t revision,const WaterShoreHistory::Mapping &mapping,
    double level,const std::vector<WaterCoastalSurf::Lookup> &lookups)
{
    using namespace WaterCoastalSurf;
    auto fail=[&](){if(CoastalSurfView)CoastalSurfView->Ready=false;return false;};
    if(!CoastalSurf||!revision||CoastalSurf->Revision!=revision||!WaterCoastalView::ValidMapping(mapping)
        ||!WaterCoastalView::ValidLevel(level)
        ||lookups.size()!=size_t(mapping.widthPixels)*mapping.heightPixels)return fail();
    for(const Lookup &lookup:lookups) {
        if(!ValidLookup(lookup,CoastalSurf->Count))return fail();
        for(unsigned i=0;i<4;++i)if(lookup.node[i]) {
            // Validate against immutable serialized domain identity, not caller labels.
            if(CoastalSurf->Payload[(lookup.node[i]-1)*4+2]!=float(level))return fail();
        }
    }
    static_assert(sizeof(Lookup)==8*sizeof(uint32_t),"lookup has exactly eight scalar channels");
    if(CoastalSurfView && CoastalSurfView->Revision==revision && CoastalSurfView->Level==level
        && WaterCoastalView::SameMapping(CoastalSurfView->Mapping,mapping)
        && CoastalSurfView->Lookups.size()==lookups.size()
        && memcmp(CoastalSurfView->Lookups.data(),lookups.data(),lookups.size()*sizeof(Lookup))==0)return true;
    // Allocate the accepted CPU copy before changing any existing cache metadata.
    std::vector<Lookup> accepted=lookups;
    const bool replace=!CoastalSurfView
        ||CoastalSurfView->Mapping.widthPixels!=mapping.widthPixels
        ||CoastalSurfView->Mapping.heightPixels!=mapping.heightPixels;
    std::unique_ptr<CoastalSurfViewResources> next;
    CoastalSurfViewResources *view=CoastalSurfView;
    if(replace) {
        next.reset(new CoastalSurfViewResources(GpuDevice));view=next.get();
        SDL_GPUTextureCreateInfo ti={};ti.type=SDL_GPU_TEXTURETYPE_2D;
        ti.format=SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
        ti.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ti.width=mapping.widthPixels;ti.height=mapping.heightPixels;ti.layer_count_or_depth=ti.num_levels=1;
        view->Ids=SDL_CreateGPUTexture(GpuDevice,&ti);view->Weights=SDL_CreateGPUTexture(GpuDevice,&ti);
        view->Output=SDL_CreateGPUTexture(GpuDevice,&ti);
        if(!view->Ids||!view->Weights||!view->Output)return fail();
        SDL_GPUSamplerCreateInfo si={};si.min_filter=si.mag_filter=SDL_GPU_FILTER_LINEAR;
        si.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u=si.address_mode_v=si.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        view->Linear=SDL_CreateGPUSampler(GpuDevice,&si);if(!view->Linear)return fail();
        std::string error;std::vector<unsigned char> spirv;
        if(!SDL3_Compile_HLSL_To_SPIRV(Coastal_Surf_View_Pixel_Source(),false,spirv,error))return fail();
        unsigned samplers=0,uniforms=0;SDL3_Shader_Slots(spirv,false,samplers,uniforms);
        if(samplers!=4||uniforms!=1)return fail();
        view->Pixel=SDL3_Create_Shader(GpuDevice,spirv,false,error);if(!view->Pixel)return fail();
        SDL_GPUColorTargetDescription colour={};colour.format=ti.format;
        SDL_GPUGraphicsPipelineCreateInfo pi={};pi.vertex_shader=CoastalSurf->Vertex;pi.fragment_shader=view->Pixel;
        pi.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;pi.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;
        pi.rasterizer_state.fill_mode=SDL_GPU_FILLMODE_FILL;
        pi.target_info.color_target_descriptions=&colour;pi.target_info.num_color_targets=1;
        view->Pipeline=SDL_CreateGPUGraphicsPipeline(GpuDevice,&pi);if(!view->Pipeline)return fail();
        // Old CPU draws must retain the old view until submitted before its release.
        if((!Commands.empty()||!Uploads.empty())&&!Flush())return fail();
    }
    view->Revision=revision;view->Level=level;view->Mapping=mapping;
    view->Lookups.swap(accepted);view->Pending=true;view->Ready=false;
    if(replace){Release_Coastal_Surf_View();CoastalSurfView=next.release();}
    ++CoastalSurfViewSets;return true;
}

bool SdlGpuFrame::Prepare_Coastal_Surf_View(uint64_t revision)
{
    auto fail=[&](){if(CoastalSurfView)CoastalSurfView->Ready=false;return false;};
    if(!CoastalSurfView||!CoastalSurf||!CoastalSurf->Ready||CoastalSurfView->Revision!=revision
        ||CoastalSurf->Revision!=revision)return fail();
    CoastalSurfViewResources &view=*CoastalSurfView;
    if(view.Ready&&!view.Pending&&view.HistoryUpdate==CoastalSurfUpdates)return true;
    if((!Commands.empty()||!Uploads.empty())&&!Flush())return fail();
    SDL_GPUTexture *state=CoastalSurf->State[CoastalSurf->Active],*world=CoastalSurf->Domain[0];
    if(!state||!world||view.Output==state||view.Output==world||view.Output==view.Ids||view.Output==view.Weights)return fail();
    SDL_GPUTransferBuffer *transfer=NULL;
    const Uint32 bytes=Uint32(view.Lookups.size()*4*sizeof(float));
    if(view.Pending) {
        SDL_GPUTransferBufferCreateInfo ti={};ti.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;ti.size=bytes*2;
        transfer=SDL_CreateGPUTransferBuffer(GpuDevice,&ti);if(!transfer)return fail();
        float *mapped=static_cast<float *>(SDL_MapGPUTransferBuffer(GpuDevice,transfer,false));
        if(!mapped){SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return fail();}
        for(size_t n=0;n<view.Lookups.size();++n)for(unsigned c=0;c<4;++c) {
            mapped[n*4+c]=float(view.Lookups[n].node[c]);
            mapped[view.Lookups.size()*4+n*4+c]=view.Lookups[n].weight[c];
        }
        SDL_UnmapGPUTransferBuffer(GpuDevice,transfer);
    }
    SDL_GPUCommandBuffer *commands=SDL_AcquireGPUCommandBuffer(GpuDevice);
    auto cancel=[&](){if(commands)SDL_CancelGPUCommandBuffer(commands);if(transfer)SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);return fail();};
    if(!commands)return cancel();
    if(view.Pending) {
        SDL_GPUCopyPass *copy=SDL_BeginGPUCopyPass(commands);if(!copy)return cancel();
        for(unsigned i=0;i<2;++i) {
            SDL_GPUTextureTransferInfo upload={};upload.transfer_buffer=transfer;upload.offset=i*bytes;
            upload.pixels_per_row=view.Mapping.widthPixels;upload.rows_per_layer=view.Mapping.heightPixels;
            SDL_GPUTextureRegion region={};region.texture=i?view.Weights:view.Ids;
            region.w=view.Mapping.widthPixels;region.h=view.Mapping.heightPixels;region.d=1;
            SDL_UploadToGPUTexture(copy,&upload,&region,false);
        }
        SDL_EndGPUCopyPass(copy);
    }
    SDL_GPUColorTargetInfo target={};target.texture=view.Output;
    target.load_op=SDL_GPU_LOADOP_DONT_CARE;target.store_op=SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass *pass=SDL_BeginGPURenderPass(commands,&target,1,NULL);if(!pass)return cancel();
    SDL_BindGPUGraphicsPipeline(pass,view.Pipeline);
    SDL_GPUTextureSamplerBinding bindings[4]={{view.Ids,CoastalSurf->Point},{view.Weights,CoastalSurf->Point},
        {state,CoastalSurf->Point},{world,CoastalSurf->Point}};
    SDL_BindGPUFragmentSamplers(pass,0,bindings,4);
    const SDL_GPUViewport viewport={0,0,float(view.Mapping.widthPixels),float(view.Mapping.heightPixels),0,1};
    SDL_SetGPUViewport(pass,&viewport);
    const float parameters[4]={float(CoastalSurf->Count),float(view.Level),0,0};
    SDL_PushGPUFragmentUniformData(commands,0,parameters,sizeof(parameters));
    SDL_DrawGPUPrimitives(pass,3,1,0,0);SDL_EndGPURenderPass(pass);
    const Uint64 started=SDL_GetTicksNS();
    const bool submitted=SerializeSubmits?Submit(commands):Submit_Flush(commands);
    FlushMs+=double(SDL_GetTicksNS()-started)/1.0e6;++Flushes;++FlushesTotal;
    if(transfer)SDL_ReleaseGPUTransferBuffer(GpuDevice,transfer);
    if(!submitted)return fail();
    view.Pending=false;view.Ready=true;view.HistoryUpdate=CoastalSurfUpdates;
    view.Time=CoastalSurf->Clock.SampledTime();++CoastalSurfViewUpdates;return true;
}

SDL_GPUTexture *SdlGpuFrame::Coastal_Surf_View(uint64_t revision,double level) const
{
    return CoastalSurfView&&CoastalSurf&&CoastalSurf->Ready&&CoastalSurf->Revision==revision
        &&CoastalSurfView->Ready&&!CoastalSurfView->Pending&&CoastalSurfView->Revision==revision
        &&CoastalSurfView->Level==level&&CoastalSurfView->HistoryUpdate==CoastalSurfUpdates?CoastalSurfView->Output:NULL;
}
SDL_GPUSampler *SdlGpuFrame::Coastal_Surf_View_Sampler(uint64_t revision,double level) const
{
    return Coastal_Surf_View(revision,level)?CoastalSurfView->Linear:NULL;
}
double SdlGpuFrame::Coastal_Surf_View_Time(uint64_t revision,double level) const
{
    return Coastal_Surf_View(revision,level)?CoastalSurfView->Time:0;
}

void SdlGpuFrame::Invalidate_Water_Snapshots(SDL_GPUTexture *colour, SDL_GPUTexture *depth)
{
	for (size_t i = 0; i < WaterSnapshots.size(); ++i) {
		WaterSnapshot &snapshot = WaterSnapshots[i];
		if ((colour && snapshot.Source.Colour == colour) || (depth && snapshot.Source.Depth == depth)) {
			snapshot.ColourReady = snapshot.DepthReady = snapshot.Frozen = false;
		}
	}
}

void SdlGpuFrame::Refresh_Water_Snapshots()
{
	++WaterFrame;
	for (size_t i = 0; i < WaterSnapshots.size(); ++i) WaterSnapshots[i].ColourReady = WaterSnapshots[i].DepthReady = WaterSnapshots[i].Frozen = false;
}

SdlGpuFrame::WaterSnapshot *SdlGpuFrame::Water_Snapshot(const SdlTarget &source, bool colour, bool depth, bool capture)
{
	if (source.Width == 0 || source.Height == 0 || !source.Colour) return NULL;
	WaterSnapshot *snapshot = NULL;
	for (size_t i = 0; i < WaterSnapshots.size(); ++i) {
		WaterSnapshot &candidate = WaterSnapshots[i];
		if (candidate.Source.Colour == source.Colour && candidate.Source.Depth == source.Depth
			&& candidate.Source.Width == source.Width && candidate.Source.Height == source.Height) {
			snapshot = &candidate;
			break;
		}
	}
	if (!snapshot) {
		WaterSnapshot fresh = {};
		fresh.Source = source;
		if (WaterSnapshots.size() == 8) {
			// The cache is bounded even when effects continually allocate intermediate targets. Recorded
			// draws can keep using the retired textures until this batch has been submitted.
			size_t oldest = 0;
			for (size_t i = 1; i < WaterSnapshots.size(); ++i)
				if (WaterSnapshots[i].UsedFrame < WaterSnapshots[oldest].UsedFrame) oldest = i;
			if (WaterSnapshots[oldest].Colour) DeadTextures.push_back(WaterSnapshots[oldest].Colour);
			if (WaterSnapshots[oldest].Depth) DeadTextures.push_back(WaterSnapshots[oldest].Depth);
			WaterSnapshots[oldest] = fresh;
			snapshot = &WaterSnapshots[oldest];
		}
		else {
			WaterSnapshots.push_back(fresh);
			snapshot = &WaterSnapshots.back();
		}
	}
	// A demand declaration freezes both channels at one pre-water point. Missing channels
	// cannot be filled later from a source that may already contain water.
	if (!snapshot->Frozen || !capture) {
		SDL_GPUTextureCreateInfo info={};info.type=SDL_GPU_TEXTURETYPE_2D;
		info.format=BACK_BUFFER_FORMAT;info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
		info.width=source.Width;info.height=source.Height;info.layer_count_or_depth=info.num_levels=1;
		if(colour && !snapshot->Colour) snapshot->Colour=SDL_CreateGPUTexture(GpuDevice,&info);
		if(depth && !snapshot->Depth && source.Depth && DepthSampleable && Create_Scene_Depth_Pipeline()) {
			info.format=SDL_GPU_TEXTUREFORMAT_R32_FLOAT;snapshot->Depth=SDL_CreateGPUTexture(GpuDevice,&info);
		}
		if(capture) {
			const int32_t rectangle[4]={0,0,(int32_t)source.Width,(int32_t)source.Height};
			if(colour && snapshot->Colour) {
				Record_Blit(source.Colour,rectangle,snapshot->Colour,rectangle,false);
				Commands.back().IsWaterColourSnapshot=true;
				snapshot->ColourReady=true;++WaterColourCaptures;
			}
			if(depth && snapshot->Depth) {
				Command command={};command.IsDepthSnapshot=true;command.BlitSource=source.Depth;
				command.BlitDestination=snapshot->Depth;memcpy(command.Rect,rectangle,sizeof(rectangle));
				Commands.push_back(command);snapshot->DepthReady=true;++WaterDepthCaptures;
			}
			snapshot->CaptureSerial=++WaterCaptureSerial;snapshot->Frozen=true;
		}
	}
	snapshot->UsedFrame = WaterFrame;
	return snapshot;
}

void SdlGpuFrame::Prepare_Water_Snapshot(const SdlTarget &source, bool colour, bool depth)
{
	Water_Snapshot(source,colour,depth);
}

SDL_GPUTexture *SdlGpuFrame::Water_Background(const SdlTarget &source)
{
	WaterSnapshot *snapshot = Water_Snapshot(source,true,true);
	return snapshot && snapshot->ColourReady ? snapshot->Colour : NULL;
}

SDL_GPUTexture *SdlGpuFrame::Water_Depth(const SdlTarget &source)
{
	WaterSnapshot *snapshot = Water_Snapshot(source,true,true);
	return snapshot && snapshot->DepthReady ? snapshot->Depth : NULL;
}

SDL_GPUTexture *SdlGpuFrame::Scene_Depth(const SdlTarget &source)
{
	Prepare_Water_Snapshot(source,WaterPerformanceSettings::Applied().sceneColourRequired,true);
	return Water_Depth(source);
}

SDL_GPUTexture *SdlGpuFrame::Ready_Water_Depth(const SdlTarget &source, uint64_t &serial) const
{
	serial = 0;
	for (const WaterSnapshot &snapshot : WaterSnapshots) {
		if (snapshot.DepthReady && snapshot.Depth && snapshot.Source.Colour == source.Colour
			&& snapshot.Source.Depth == source.Depth && snapshot.Source.Width == source.Width
			&& snapshot.Source.Height == source.Height) {
			serial = snapshot.CaptureSerial;
			return snapshot.Depth;
		}
	}
	return NULL;
}

bool SdlGpuFrame::Create_Scene_Depth_Pipeline()
{
	if (SceneDepthPipeline && SceneDepthSampler) return true;
	std::string log;
	if (!SceneDepthVertex) {
		std::vector<unsigned char> spirv;
		if (!SDL3_Compile_HLSL_To_SPIRV(GAMMA_VERTEX_HLSL, true, spirv, log)
			|| !(SceneDepthVertex = SDL3_Create_Shader(GpuDevice, spirv, true, log))) {
			fprintf(stderr, "SdlGpuFrame: water depth vertex: %s\n", log.c_str());
			return false;
		}
	}
	if (!SceneDepthPixel) {
		std::vector<unsigned char> spirv;
		if (!SDL3_Compile_HLSL_To_SPIRV(SCENE_DEPTH_PIXEL_HLSL, false, spirv, log)
			|| !(SceneDepthPixel = SDL3_Create_Shader(GpuDevice, spirv, false, log))) {
			fprintf(stderr, "SdlGpuFrame: water depth pixel: %s\n", log.c_str());
			return false;
		}
	}
	if (!SceneDepthPipeline) {
		SDL_GPUColorTargetDescription target = {};
		target.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
		SDL_GPUGraphicsPipelineCreateInfo info = {};
		info.vertex_shader = SceneDepthVertex;
		info.fragment_shader = SceneDepthPixel;
		info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
		info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
		info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
		info.target_info.color_target_descriptions = &target;
		info.target_info.num_color_targets = 1;
		SceneDepthPipeline = SDL_CreateGPUGraphicsPipeline(GpuDevice, &info);
	}
	if (!SceneDepthSampler) {
		SDL_GPUSamplerCreateInfo sampler = {};
		sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
		sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
		sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		SceneDepthSampler = SDL_CreateGPUSampler(GpuDevice, &sampler);
	}
	if (!SceneDepthPipeline || !SceneDepthSampler)
		fprintf(stderr, "SdlGpuFrame: water depth resolve: %s\n", SDL_GetError());
	return SceneDepthPipeline && SceneDepthSampler;
}

bool SdlGpuFrame::Resolve_Scene_Depth(SDL_GPUCommandBuffer *commands, SDL_GPUTexture *source,
	SDL_GPUTexture *destination, unsigned int width, unsigned int height)
{
	SDL_GPUColorTargetInfo colour = {};
	colour.texture = destination;
	colour.load_op = SDL_GPU_LOADOP_DONT_CARE;
	colour.store_op = SDL_GPU_STOREOP_STORE;
	SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &colour, 1, NULL);
	if (!pass) return false;
	SDL_BindGPUGraphicsPipeline(pass, SceneDepthPipeline);
	const SDL_GPUTextureSamplerBinding binding = { source, SceneDepthSampler };
	SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
	const SDL_GPUViewport viewport = { 0, 0, (float)width, (float)height, 0, 1 };
	SDL_SetGPUViewport(pass, &viewport);
	SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
	SDL_EndGPURenderPass(pass);
	return true;
}

bool SdlGpuFrame::Capture_Scene_Depth(const SdlTarget &source, SDL_GPUTexture *destination)
{
	if (!DepthSampleable || !source.Depth || !source.Width || !source.Height || !destination ||
		destination == source.Depth || destination == source.Colour || !Create_Scene_Depth_Pipeline())
		return false;
	if (Has_Pending_Work() && !Flush()) return false;
	SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
	if (!commands) return false;
	if (!Resolve_Scene_Depth(commands, source.Depth, destination, source.Width, source.Height)) {
		SDL_CancelGPUCommandBuffer(commands);
		return false;
	}
	return SerializeSubmits ? Submit(commands) : Submit_Flush(commands);
}

bool SdlGpuFrame::Capture_Scene_Colour(const SdlTarget &source, SDL_GPUTexture *destination)
{
    if (!source.Colour || !source.Width || !source.Height || !destination ||
        destination == source.Colour || destination == source.Depth) return false;
    const char *tailOption = getenv("ZH_SCENE_COLOUR_TAIL");
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
    const bool tailEnabled = !tailOption || strcmp(tailOption, "0") != 0;
#else
    const bool tailEnabled = tailOption && strcmp(tailOption, "1") == 0;
#endif
    if (!SerializeSubmits && tailEnabled && Has_Pending_Work()) {
        // The copy is a tail of the pending scene, not a CPU readback. Record all
        // existing passes, then the exact copy, and submit once at the same bound.
        bool copied = false;
        const bool flushed = Flush(&source, destination, &copied);
        return flushed && copied;
    }
    if (Has_Pending_Work() && !Flush()) return false;
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
    if (!commands) return false;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) { SDL_CancelGPUCommandBuffer(commands); return false; }
    SDL_GPUTextureLocation from = {}, to = {};
    from.texture = source.Colour; to.texture = destination;
    SDL_CopyGPUTextureToTexture(copy, &from, &to, source.Width, source.Height, 1, false);
    SDL_EndGPUCopyPass(copy);
    return SerializeSubmits ? Submit(commands) : Submit_Flush(commands);
}

bool SdlGpuFrame::Resize(unsigned int width, unsigned int height, ResizeFailure *failure)
{
	if (failure) *failure = RESIZE_NONE;
	if (!width || !height) {
		if (failure) *failure = RESIZE_INVALID_SIZE;
		return false;
	}
	// Submit before replacing anything: queued targets and mirror uploads still name the old resources.
	if (!Flush()) {
		if (failure) *failure = RESIZE_FLUSH_FAILED;
		return false;
	}
	if (FailNextResize) {
		FailNextResize = false;
		if (failure) *failure = RESIZE_ALLOCATION_FAILED;
		return false;
	}
	if (!Create_Targets(width, height)) {
		if (failure) *failure = RESIZE_ALLOCATION_FAILED;
		return false;
	}
	TargetSet = false;
	Set_Scene_Samples(RequestedSamples);
	SceneGeneration = next_scene_generation();
	return true;
}

void SdlGpuFrame::Clear_Back_Buffer(bool colour, bool depth, bool stencil, uint32_t argb, float z, uint32_t stencil_value)
{
	const SdlTarget target = TargetSet ? CurrentTarget : Back_Buffer_Target();
	Invalidate_Water_Snapshots(colour ? target.Colour : NULL, depth ? target.Depth : NULL);
	if (!colour && !depth && !stencil) {
		return;
	}
	Command command;
	memset(&command, 0, sizeof(command));
	command.Colour = colour;
	command.Depth = depth;
	command.Stencil = stencil;
	command.Argb = argb;
	command.Z = z;
	command.StencilValue = stencil_value;
	command.Target = Target_Index();
	Commands.push_back(command);
}


bool SdlGpuFrame::Has_Pending_Work() const
{
	return !Commands.empty() || !Uploads.empty() || !Draws.empty() || !StreamBytes.empty() ||
		!UploadBytes.empty() || !ConstantBytes.empty() || !DeadTextures.empty() || !DeadBuffers.empty();
}

bool SdlGpuFrame::Register_Owner_Release_Hook(OwnerReleaseHook hook)
{
	if (!GpuDevice || !hook) return false;
	return OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
		FrameOwnerHooks &entry = NativeOwnerHooks[this];
		if (entry.TearingDown) return false;
		for (unsigned i = 0; i < entry.Count; ++i) if (entry.Hooks[i] == hook) return true;
		if (entry.Count == entry.Hooks.size()) return false;
		entry.Hooks[entry.Count++] = hook;
		return true;
	});
}

void SdlGpuFrame::Unregister_Owner_Release_Hook(OwnerReleaseHook hook)
{
	auto found = NativeOwnerHooks.find(this);
	if (found == NativeOwnerHooks.end()) return;
	FrameOwnerHooks &entry = found->second;
	for (unsigned i = 0; i < entry.Count; ++i) if (entry.Hooks[i] == hook) {
		for (unsigned next = i + 1; next < entry.Count; ++next) entry.Hooks[next - 1] = entry.Hooks[next];
		entry.Hooks[--entry.Count] = nullptr;
		break;
	}
	if (!entry.Count && !entry.TearingDown) NativeOwnerHooks.erase(found);
}

void SdlGpuFrame::Release_Owner_Hooks_For_Teardown()
{
	auto found = NativeOwnerHooks.find(this);
	if (found == NativeOwnerHooks.end() || found->second.TearingDown) return;
	FrameOwnerHooks &entry = found->second;
	entry.TearingDown = true;
	const auto hooks = entry.Hooks;
	const unsigned count = entry.Count;
	entry.Count = 0; // consume before callbacks can unregister or reenter
	if (Has_Pending_Work() && !Flush()) Discard_Pending_Work_For_Teardown();
	for (unsigned i = 0; i < count; ++i) {
		if (hooks[i](this)) continue;
		Discard_Pending_Work_For_Teardown();
		if (!hooks[i](this)) {
			// CPU discard alone does not retire submitted native readers. Callbacks must also prove
			// GPU idle or terminal device loss; an ordinary wait refusal cannot permit device reuse.
			fprintf(stderr, "SdlGpuFrame: native owner hook could not prove final GPU retirement\n");
			std::terminate();
		}
	}
	NativeOwnerHooks.erase(this);
}

void SdlGpuFrame::Discard_Pending_Work_For_Teardown()
{
	// Submitted commands already hold their SDL resources. Only unsubmitted CPU packets are dropped.
	// End_Batch also takes ownership of the deferred resource retirements away from this frame.
	End_Batch();
}

bool SdlGpuFrame::Finish_Warmup_Frame()
{
	if (!Flush()) return false;
	// The last submit covers this pass and any earlier texture uploads. Keep the
	// normal queue depth and asynchronous presentation policy during gameplay.
	if (FlushFences.empty()) return true; // serial diagnostics already waited
	return SDL_WaitForGPUFences(GpuDevice, true, &FlushFences.back(), 1);
}

bool SdlGpuFrame::Flush()
{
    return Flush(nullptr, nullptr, nullptr);
}

bool SdlGpuFrame::Flush(const SdlTarget *colourSource, SDL_GPUTexture *colourDestination, bool *colourCopied)
{
    if (colourCopied) *colourCopied = false;
    const Uint64 start = SDL_GetTicksNS();
    SDL_GPUCommandBuffer * commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
    if (commands == NULL) {
        ++FlushFailureSerial;
        return false;
    }
    const bool recorded = Record_Batch(commands);
    bool copied = false;
    if (recorded && colourSource && colourDestination) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        if (copy) {
            SDL_GPUTextureLocation from = {}, to = {};
            from.texture = colourSource->Colour;
            to.texture = colourDestination;
            SDL_CopyGPUTextureToTexture(copy, &from, &to, colourSource->Width, colourSource->Height, 1, false);
            SDL_EndGPUCopyPass(copy);
            copied = true;
        }
        // A refused copy still submits the preceding scene, exactly as before.
        // It rejects cache acceptance without changing the scene's flush status.
    }
    const bool submitted = SerializeSubmits ? Submit(commands) : Submit_Flush(commands);
    End_Batch();
    FlushMs += (double)(SDL_GetTicksNS() - start) / 1.0e6;
    ++Flushes;
    ++FlushesTotal;
    if (!submitted || !recorded) ++FlushFailureSerial;
    if (colourCopied) *colourCopied = copied && submitted && recorded;
    return submitted && recorded;
}

// A flush's submit, with a fence kept until the GPU is done: the ones done are let go, and past FlushLimit the
// oldest is waited for.  Present needs none of this, as the swapchain already bounds the frames in flight;
// flushes had no bound (a texture updated twice in one batch flushes, as does every restore after a reset).
bool SdlGpuFrame::Submit_Flush(SDL_GPUCommandBuffer * commands)
{
	SDL_GPUFence * fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
	if (fence == NULL) {
		return false;
	}
	size_t kept = 0;
	for (size_t i = 0; i < FlushFences.size(); ++i) {
		if (SDL_QueryGPUFence(GpuDevice, FlushFences[i])) {
			// Signalled, so this returns at once; SDL's Vulkan backend hands a finished command buffer's
			// upload buffers back only inside a wait, and without one they piled up until some later wait or shutdown.
			SDL_WaitForGPUFences(GpuDevice, true, &FlushFences[i], 1);
			SDL_ReleaseGPUFence(GpuDevice, FlushFences[i]);
		} else {
			FlushFences[kept++] = FlushFences[i];
		}
	}
	FlushFences.resize(kept);
	FlushFences.push_back(fence);
	if (FlushFences.size() > FlushInFlightMost) {
		FlushInFlightMost = (unsigned int)FlushFences.size();
		if (FlushInFlightMost >= 8 && (FlushInFlightMost & (FlushInFlightMost - 1)) == 0) {
			fprintf(stderr, "SdlGpuFrame: %u mid-frame flushes in flight at once (flush %u)\n", FlushInFlightMost, FlushesTotal + 1);
		}
	}
	if (FlushLimit > 0 && FlushFences.size() > FlushLimit) {
		SDL_WaitForGPUFences(GpuDevice, true, &FlushFences[0], 1);	// counted in Flush's own time (device flush)
		SDL_ReleaseGPUFence(GpuDevice, FlushFences[0]);
		FlushFences.erase(FlushFences.begin());
		++FlushWaits;
	}
	return true;
}

bool SdlGpuFrame::Submit(SDL_GPUCommandBuffer * commands)
{
	if (!SerializeSubmits) {
		return SDL_SubmitGPUCommandBuffer(commands);
	}
	SDL_GPUFence * fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
	if (fence == NULL) {
		Collect_Water_Timestamps(commands, false);
		return false;
	}
	const Uint64 start = SDL_GetTicksNS();
	const bool waited = SDL_WaitForGPUFences(GpuDevice, true, &fence, 1);
	FenceMs += (double)(SDL_GetTicksNS() - start) / 1.0e6;
	Collect_Water_Timestamps(commands, waited);
	SDL_ReleaseGPUFence(GpuDevice, fence);
	return waited;
}

void SdlGpuFrame::Enable_Water_Gpu_Timing()
{
	if (TriedWaterGpuTiming) return;
	TriedWaterGpuTiming = true;
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
	WaterGpuTimer = ZHR_SDLGpuTimerCreate(GpuDevice, SDL_arraysize(WaterTimerPasses));
#endif
	fprintf(stderr, "Modern water GPU timestamps: %s\n", WaterGpuTimer ? "enabled" : "unavailable on this device");
}

void SdlGpuFrame::Reset_Water_Timestamps(SDL_GPUCommandBuffer *commands)
{
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
	if (!Water_Gpu_Timing_Enabled() || !SerializeSubmits) return;
	WaterTimerBatch = commands;
	WaterTimerCount = 0;
	ZHR_SDLGpuTimerReset(WaterGpuTimer, commands);
#else
	(void)commands;
#endif
}

unsigned SdlGpuFrame::Begin_Water_Timestamps(SDL_GPUCommandBuffer *commands, SdlWaterGpuTiming::Pass pass)
{
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
	if (WaterTimerBatch == commands) {
		if (WaterTimerCount == SDL_arraysize(WaterTimerPasses)) {
			++WaterGpuTiming.Missing;
			return NoWaterTimestamp;
		}
		const unsigned scope = WaterTimerCount++;
		WaterTimerPasses[scope] = pass;
		ZHR_SDLGpuTimerStamp(WaterGpuTimer, commands, 2 * scope);
		return scope;
	}
#else
	(void)commands; (void)pass;
#endif
	return NoWaterTimestamp;
}

void SdlGpuFrame::End_Water_Timestamps(SDL_GPUCommandBuffer *commands, unsigned scope)
{
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
	if (scope != NoWaterTimestamp)
		ZHR_SDLGpuTimerStamp(WaterGpuTimer, commands, 2 * scope + 1);
#else
	(void)commands; (void)scope;
#endif
}

void SdlGpuFrame::Collect_Water_Timestamps(SDL_GPUCommandBuffer *commands, bool completed)
{
#if defined(ZH_SDL_GPU_VULKAN_SIDECAR)
	if (WaterTimerBatch != commands) return;
	WaterTimerBatch = nullptr;
	double milliseconds[SDL_arraysize(WaterTimerPasses)];
	if (WaterTimerCount && completed && ZHR_SDLGpuTimerRead(WaterGpuTimer, WaterTimerCount, milliseconds)) {
		for (unsigned i = 0; i < WaterTimerCount; ++i) {
			const auto pass = WaterTimerPasses[i];
			WaterGpuTiming.Milliseconds[pass] += milliseconds[i];
			++WaterGpuTiming.Scopes[pass];
		}
	} else {
		WaterGpuTiming.Missing += WaterTimerCount;
	}
	// A refused fence leaves the pool potentially in flight. Teardown retires it.
	if (!completed) WaterGpuTimingFailed = true;
#else
	(void)commands; (void)completed;
#endif
}

SdlWaterGpuTiming SdlGpuFrame::Take_Water_Gpu_Timing()
{
	auto timing = WaterGpuTiming;
	timing.Available = Water_Gpu_Timing_Enabled();
	WaterGpuTiming = {};
	WaterTimingMirrors.clear();
	return timing;
}

void SdlGpuFrame::Set_Offscreen_Presents(unsigned int hz)
{
	OffscreenPresents = true;
	// 1 to 1000 a second; anything else (ZH_OFFSCREEN_HZ=-1 reads as 4294967295) is unpaced, never a
	// period of zero.
	OffscreenHz = hz <= 1000 ? hz : 0;
}

// -offscreen's submit: a fence for this frame, a wait for the one two frames back, then the pacer.
bool SdlGpuFrame::Submit_Offscreen(SDL_GPUCommandBuffer * commands)
{
	if (SerializeSubmits) {
		return Submit(commands);		// ZH_GPU_TIMING_SYNC: every submit waits for its fence already
	}
	SDL_GPUFence * fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
	if (fence == NULL) {
		return false;
	}
	const Uint64 start = SDL_GetTicksNS();
	SDL_GPUFence *& oldest = InFlight[InFlightNext];
	if (oldest != NULL) {
		SDL_WaitForGPUFences(GpuDevice, true, &oldest, 1);
		SDL_ReleaseGPUFence(GpuDevice, oldest);
	}
	oldest = fence;
	InFlightNext = (InFlightNext + 1) % 2;
	if (OffscreenHz > 0) {
		// The next tick after the last one, as vsync puts a frame on the next refresh: a late frame waits
		// for the tick after, and the ticks keep their phase.
		const Uint64 period = 1000000000ull / OffscreenHz;
		const Uint64 now = SDL_GetTicksNS();
		if (NextTickNs == 0) {
			NextTickNs = now;
		}
		NextTickNs += period;
		if (NextTickNs < now) {
			NextTickNs += ((now - NextTickNs) / period + 1) * period;
		}
		SDL_DelayPrecise(NextTickNs - now);
	}
	OffscreenMs += (double)(SDL_GetTicksNS() - start) / 1.0e6;
	return true;
}

void SdlGpuFrame::Take_Timing(double & flush_ms, double & fence_ms, unsigned int & flushes, double & acquire_ms,
	double & offscreen_ms, unsigned int & not_visible, unsigned int & not_shown)
{
	flush_ms = FlushMs;
	fence_ms = FenceMs;
	flushes = Flushes;
	acquire_ms = AcquireMs;
	offscreen_ms = OffscreenMs;
	not_visible = NotVisible;
	NotVisible = 0;
	not_shown = NotShown;
	NotShown = 0;
	OffscreenMs = 0.0;
	FlushMs = 0.0;
	FenceMs = 0.0;
	Flushes = 0;
	AcquireMs = 0.0;
}

SDL_GPUGraphicsPipeline * SdlGpuFrame::Gamma_Pipeline(unsigned int format)
{
	if (GammaPipeline != NULL && GammaPipelineFormat == format) {
		return GammaPipeline;
	}
	std::string log;
	if (GammaVertex == NULL) {
		std::vector<unsigned char> spirv;
		if (!SDL3_Compile_HLSL_To_SPIRV(GAMMA_VERTEX_HLSL, true, spirv, log)
			|| (GammaVertex = SDL3_Create_Shader(GpuDevice, spirv, true, log)) == NULL) {
			fprintf(stderr, "SdlGpuFrame: the gamma pass's vertex program: %s\n", log.c_str());
			return NULL;
		}
	}
	if (GammaPixel == NULL) {
		std::vector<unsigned char> spirv;
		if (!SDL3_Compile_HLSL_To_SPIRV(GAMMA_PIXEL_HLSL, false, spirv, log)
			|| (GammaPixel = SDL3_Create_Shader(GpuDevice, spirv, false, log)) == NULL) {
			fprintf(stderr, "SdlGpuFrame: the gamma pass's pixel program: %s\n", log.c_str());
			return NULL;
		}
	}
	if (GammaPipeline != NULL) {
		SDL_ReleaseGPUGraphicsPipeline(GpuDevice, GammaPipeline);
		GammaPipeline = NULL;
	}
	SDL_GPUColorTargetDescription target;
	SDL_zero(target);
	target.format = (SDL_GPUTextureFormat)format;
	SDL_GPUGraphicsPipelineCreateInfo info;
	SDL_zero(info);
	info.vertex_shader = GammaVertex;
	info.fragment_shader = GammaPixel;
	info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	info.target_info.color_target_descriptions = &target;
	info.target_info.num_color_targets = 1;
	GammaPipeline = SDL_CreateGPUGraphicsPipeline(GpuDevice, &info);
	GammaPipelineFormat = format;
	if (GammaPipeline == NULL) {
		fprintf(stderr, "SdlGpuFrame: the gamma pass's pipeline: %s\n", SDL_GetError());
	}
	return GammaPipeline;
}

// The three ramps as a 256 x 1 R16G16B16A16 texture, uploaded only when they change.
bool SdlGpuFrame::Upload_Ramp(SDL_GPUCommandBuffer * commands, const uint16_t (*ramp)[256])
{
	if (RampTexture != NULL && PointSampler != NULL && UploadedRampValid
		&& memcmp(UploadedRamp, ramp, sizeof(UploadedRamp)) == 0) {
		return true;
	}
	UploadedRampValid = false;
	if (RampTexture == NULL || PointSampler == NULL) {
		SDL_GPUTextureCreateInfo info;
		SDL_zero(info);
		info.type = SDL_GPU_TEXTURETYPE_2D;
		info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM;
		info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
		info.width = 256;
		info.height = 1;
		info.layer_count_or_depth = 1;
		info.num_levels = 1;
		SDL_GPUTexture *texture = SDL_CreateGPUTexture(GpuDevice, &info);
		if (texture == NULL) return false;
		SDL_GPUSamplerCreateInfo sampler;
		SDL_zero(sampler);
		sampler.min_filter = SDL_GPU_FILTER_NEAREST;
		sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
		sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
		sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		SDL_GPUSampler *point = SDL_CreateGPUSampler(GpuDevice, &sampler);
		if (point == NULL) {
			SDL_ReleaseGPUTexture(GpuDevice, texture);
			return false;
		}
		// Publish the pair together. A failed sampler must not leave a texture
		// that makes a later retry skip sampler creation.
		if (RampTexture != NULL) SDL_ReleaseGPUTexture(GpuDevice, RampTexture);
		if (PointSampler != NULL) SDL_ReleaseGPUSampler(GpuDevice, PointSampler);
		RampTexture = texture;
		PointSampler = point;
	}
	uint16_t texels[256 * 4];
	for (int index = 0; index < 256; ++index) {
		texels[index * 4 + 0] = ramp[0][index];
		texels[index * 4 + 1] = ramp[1][index];
		texels[index * 4 + 2] = ramp[2][index];
		texels[index * 4 + 3] = 0xFFFF;
	}
	const Uint32 bytes = sizeof(texels);
	SDL_GPUTransferBufferCreateInfo transfer_info;
	SDL_zero(transfer_info);
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transfer_info.size = bytes;
	SDL_GPUTransferBuffer * transfer = SDL_CreateGPUTransferBuffer(GpuDevice, &transfer_info);
	if (transfer == NULL) {
		return false;
	}
	void * mapped = SDL_MapGPUTransferBuffer(GpuDevice, transfer, false);
	if (mapped == NULL) {
		SDL_ReleaseGPUTransferBuffer(GpuDevice, transfer);
		return false;
	}
	memcpy(mapped, &texels[0], bytes);
	SDL_UnmapGPUTransferBuffer(GpuDevice, transfer);
	SDL_GPUCopyPass * copy = SDL_BeginGPUCopyPass(commands);
	if (copy == NULL) {
		SDL_ReleaseGPUTransferBuffer(GpuDevice, transfer);
		return false;
	}
	SDL_GPUTextureTransferInfo source;
	SDL_zero(source);
	source.transfer_buffer = transfer;
	SDL_GPUTextureRegion region;
	SDL_zero(region);
	region.texture = RampTexture;
	region.w = 256;
	region.h = 1;
	region.d = 1;
	// Prior frames may still sample the old curve. Cycling keeps their backing
	// texture alive instead of overwriting it while those frames are in flight.
	SDL_UploadToGPUTexture(copy, &source, &region, true);
	SDL_EndGPUCopyPass(copy);
	SDL_ReleaseGPUTransferBuffer(GpuDevice, transfer);
	memcpy(UploadedRamp, ramp, sizeof(UploadedRamp));
	RampUploadPending = true;
	return true;
}

void SdlGpuFrame::Finish_Ramp_Upload(bool submitted)
{
	if (!submitted)
		UploadedRampValid = false;
	else if (RampUploadPending)
		UploadedRampValid = true;
	RampUploadPending = false;
}

bool SdlGpuFrame::Present_Into(SDL_GPUCommandBuffer * commands, SDL_GPUTexture * target, unsigned int width,
	unsigned int height, unsigned int format, const uint16_t (*ramp)[256])
{
	if (Sdl_Gamma_Is_Identity(ramp)) {
		SDL_GPUBlitInfo blit;
		SDL_zero(blit);
		blit.source.texture = BackBuffer;
		blit.source.w = BackWidth;
		blit.source.h = BackHeight;
		blit.destination.texture = target;
		blit.destination.w = width;
		blit.destination.h = height;
		blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
		blit.filter = SDL_GPU_FILTER_LINEAR;
		SDL_BlitGPUTexture(commands, &blit);
		return true;
	}
	SDL_GPUGraphicsPipeline * pipeline = Gamma_Pipeline(format);
	if (pipeline == NULL || !Upload_Ramp(commands, ramp)) {
		return false;
	}
	SDL_GPUColorTargetInfo colour;
	SDL_zero(colour);
	colour.texture = target;
	colour.load_op = SDL_GPU_LOADOP_DONT_CARE;
	colour.store_op = SDL_GPU_STOREOP_STORE;
	SDL_GPURenderPass * pass = SDL_BeginGPURenderPass(commands, &colour, 1, NULL);
	if (pass == NULL) {
		return false;
	}
	SDL_BindGPUGraphicsPipeline(pass, pipeline);
	SDL_GPUTextureSamplerBinding bindings[2];
	bindings[0].texture = BackBuffer;
	bindings[0].sampler = PointSampler;
	bindings[1].texture = RampTexture;
	bindings[1].sampler = PointSampler;
	SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
	SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
	SDL_EndGPURenderPass(pass);
	return true;
}

// The back buffer into the front copy, after the batch and before the picture goes out.
bool SdlGpuFrame::Copy_To_Front(SDL_GPUCommandBuffer * commands)
{
	SDL_GPUBlitInfo blit;
	SDL_zero(blit);
	blit.source.texture = BackBuffer;
	blit.source.w = BackWidth;
	blit.source.h = BackHeight;
	blit.destination.texture = FrontCopy;
	blit.destination.w = BackWidth;
	blit.destination.h = BackHeight;
	blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
	blit.filter = SDL_GPU_FILTER_NEAREST;
	SDL_BlitGPUTexture(commands, &blit);
	return true;
}

bool SdlGpuFrame::Present(const uint16_t (*ramp)[256])
{
	++SceneFrame;
	Refresh_Water_Snapshots();
	SDL_GPUCommandBuffer * commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
	if (commands == NULL) {
		Finish_Ramp_Upload(false);
		return false;
	}
	bool ok = Record_Batch(commands) && Copy_To_Front(commands);
	bool visibleSwapchain = false;
	if (Window != NULL) {
		SDL_GPUTexture * swapchain = NULL;
		Uint32 width = 0;
		Uint32 height = 0;
		// Asked before the acquire: SDL keeps these flags from the window's own events (on macOS, OCCLUDED from
		// NSWindow's occlusion state), and a window in any of them is not paced by the display.
		const bool visible = (SDL_GetWindowFlags(Window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED | SDL_WINDOW_MINIMIZED)) == 0;
		if (!visible) {
			++NotVisible;
			++NotVisibleTotal;
		}
		// No texture (a minimised window) is not a failure: there is nothing to show this frame.
		const Uint64 acquire_start = SDL_GetTicksNS();
		const bool acquired = SDL_WaitAndAcquireGPUSwapchainTexture(commands, Window, &swapchain, &width, &height);
		AcquireMs += (double)(SDL_GetTicksNS() - acquire_start) / 1.0e6;
		if (acquired && swapchain != NULL) {
			visibleSwapchain = visible;
			if (width != ShownWidth || height != ShownHeight) {
				// What the picture is scaled to on its way out: on a Retina Mac, the window's pixels.
				fprintf(stderr, "SdlGpuFrame: the %ux%u back buffer is shown on a %ux%u swapchain\n", BackWidth, BackHeight,
					(unsigned)width, (unsigned)height);
				ShownWidth = width;
				ShownHeight = height;
			}
			ok = Present_Into(commands, swapchain, width, height, SDL_GetGPUSwapchainTextureFormat(GpuDevice, Window), ramp)
				&& ok;
		} else {
			// Nothing reaches the display and nothing waits for vsync, so this frame's time is not the
			// display's pacing: the timing report says how many there were.
			++NotShown;
			++NotShownTotal;
		}
	} else if (OffscreenPresents) {
		if (DisplayTexture == NULL) {
			SDL_GPUTextureCreateInfo info;
			SDL_zero(info);
			info.type = SDL_GPU_TEXTURETYPE_2D;
			info.format = BACK_BUFFER_FORMAT;
			info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
			info.width = BackWidth;
			info.height = BackHeight;
			info.layer_count_or_depth = 1;
			info.num_levels = 1;
			info.sample_count = SDL_GPU_SAMPLECOUNT_1;
			DisplayTexture = SDL_CreateGPUTexture(GpuDevice, &info);
		}
		if (DisplayTexture != NULL) {
			ok = Present_Into(commands, DisplayTexture, BackWidth, BackHeight, BACK_BUFFER_FORMAT, ramp) && ok;
		}
		const bool submitted = Submit_Offscreen(commands);
		const bool presented = submitted && ok && DisplayTexture != NULL;
		Finish_Ramp_Upload(presented);
		End_Batch();
		return presented;
	}
	const bool submitted = Submit(commands);
	Finish_Ramp_Upload(submitted && ok);
	End_Batch();
	if (submitted && ok && visibleSwapchain) ++VisiblePresentSubmissions;
	return submitted && ok;
}

bool SdlGpuFrame::Present_To(SDL_GPUTexture * target, unsigned int width, unsigned int height,
	const uint16_t (*ramp)[256])
{
	++SceneFrame;
	Refresh_Water_Snapshots();
	SDL_GPUCommandBuffer * commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
	if (commands == NULL) {
		Finish_Ramp_Upload(false);
		return false;
	}
	bool ok = Record_Batch(commands) && Copy_To_Front(commands);
	ok = Present_Into(commands, target, width, height, BACK_BUFFER_FORMAT, ramp) && ok;
	const bool submitted = Submit(commands);
	Finish_Ramp_Upload(submitted && ok);
	End_Batch();
	return submitted && ok;
}

bool SdlGpuFrame::Upload_Back_Buffer(const std::vector<uint8_t> & bgra)
{
	const Uint32 bytes = BackWidth * BackHeight * 4;
	if (bgra.size() != bytes) {
		return false;
	}
	SDL_GPUTransferBufferCreateInfo transfer_info;
	SDL_zero(transfer_info);
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transfer_info.size = bytes;
	SDL_GPUTransferBuffer * transfer = SDL_CreateGPUTransferBuffer(GpuDevice, &transfer_info);
	if (transfer == NULL) {
		return false;
	}
	void * mapped = SDL_MapGPUTransferBuffer(GpuDevice, transfer, false);
	if (mapped == NULL) {
		SDL_ReleaseGPUTransferBuffer(GpuDevice, transfer);
		return false;
	}
	memcpy(mapped, &bgra[0], bytes);
	SDL_UnmapGPUTransferBuffer(GpuDevice, transfer);
	SDL_GPUCommandBuffer * commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
	SDL_GPUCopyPass * copy = SDL_BeginGPUCopyPass(commands);
	SDL_GPUTextureTransferInfo source;
	SDL_zero(source);
	source.transfer_buffer = transfer;
	source.pixels_per_row = BackWidth;
	source.rows_per_layer = BackHeight;
	SDL_GPUTextureRegion region;
	SDL_zero(region);
	region.texture = BackBuffer;
	region.w = BackWidth;
	region.h = BackHeight;
	region.d = 1;
	SDL_UploadToGPUTexture(copy, &source, &region, false);
	SDL_EndGPUCopyPass(copy);
	const bool ok = SDL_SubmitGPUCommandBuffer(commands);
	SDL_ReleaseGPUTransferBuffer(GpuDevice, transfer);
	return ok;
}

bool SdlGpuFrame::Read_Back(SDL_GPUTexture * texture, unsigned int width, unsigned int height, std::vector<uint8_t> & bgra)
{
	if (!Flush()) {
		return false;
	}
	const Uint32 bytes = width * height * 4;
	SDL_GPUTransferBufferCreateInfo transfer_info;
	SDL_zero(transfer_info);
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
	transfer_info.size = bytes;
	SDL_GPUTransferBuffer * transfer = SDL_CreateGPUTransferBuffer(GpuDevice, &transfer_info);
	if (transfer == NULL) {
		return false;
	}
	SDL_GPUCommandBuffer * commands = SDL_AcquireGPUCommandBuffer(GpuDevice);
	SDL_GPUCopyPass * copy = SDL_BeginGPUCopyPass(commands);
	SDL_GPUTextureRegion region;
	SDL_zero(region);
	region.texture = texture;
	region.w = width;
	region.h = height;
	region.d = 1;
	SDL_GPUTextureTransferInfo destination;
	SDL_zero(destination);
	destination.transfer_buffer = transfer;
	destination.pixels_per_row = width;
	destination.rows_per_layer = height;
	SDL_DownloadFromGPUTexture(copy, &region, &destination);
	SDL_EndGPUCopyPass(copy);
	SDL_GPUFence * fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
	bool ok = fence != NULL && SDL_WaitForGPUFences(GpuDevice, true, &fence, 1);
	if (fence != NULL) {
		SDL_ReleaseGPUFence(GpuDevice, fence);
	}
	if (ok) {
		const void * mapped = SDL_MapGPUTransferBuffer(GpuDevice, transfer, false);
		ok = mapped != NULL;
		if (ok) {
			bgra.assign((const uint8_t *)mapped, (const uint8_t *)mapped + bytes);
			SDL_UnmapGPUTransferBuffer(GpuDevice, transfer);
		}
	}
	SDL_ReleaseGPUTransferBuffer(GpuDevice, transfer);
	return ok;
}

// Diagnostics only: reuse the existing scalar depth resolve, without creating a water snapshot.


bool SdlGpuFrame::Read_Water_Depth(SDL_GPUTexture *texture, unsigned width, unsigned height, std::vector<float> &depth)
{
	std::vector<uint8_t> bytes;
	if (!texture || !Read_Back(texture, width, height, bytes)) return false;
	depth.resize(size_t(width) * height);
	memcpy(depth.data(), bytes.data(), bytes.size());
	return true;
}

bool SdlGpuFrame::Inject_Water_Snapshot(const SdlTarget &target, const std::vector<uint8_t> &bgra,
	const std::vector<float> &depth)
{
	const size_t pixels = size_t(target.Width) * target.Height;
	if (!pixels || bgra.size() != pixels * 4 || depth.size() != pixels || !Flush()) return false;
	WaterSnapshot *snapshot = Water_Snapshot(target, true, true, false);
	if (!snapshot || !snapshot->Colour || !snapshot->Depth) return false;
	uint32_t offset;
	memcpy(Upload_Space(uint32_t(pixels * 4), offset), bgra.data(), pixels * 4);
	Queue_Texture_Upload(snapshot->Colour, 0, target.Width, target.Height, offset);
	memcpy(Upload_Space(uint32_t(pixels * 4), offset), depth.data(), pixels * 4);
	Queue_Texture_Upload(snapshot->Depth, 0, target.Width, target.Height, offset);
	if (!Flush()) return false;
	snapshot->ColourReady = snapshot->DepthReady = snapshot->Frozen = true;
	snapshot->UsedFrame = WaterFrame;
	snapshot->CaptureSerial = ++WaterCaptureSerial;
	return true;
}


void SdlGpuFrame::Clear_Clean_Water()
{
    for(unsigned i=0;i<2;++i) {
        if(CleanWaterTextures[i])Release_After_Batch(CleanWaterTextures[i],nullptr);
        CleanWaterTextures[i]=nullptr;CleanWaterRevisions[i]=CleanWaterFailed[i]=0;
        CleanWaterWidth[i]=CleanWaterHeight[i]=0;
    }
}

bool SdlGpuFrame::Prepare_Clean_Water(const WaterCleanPrecompute::Image &depth,const WaterCleanPrecompute::Image &rotation)
{
    const WaterCleanPrecompute::Image *images[2]={&depth,&rotation};
    if(!depth.revision || !rotation.revision)return false;
    if(CleanWaterRevisions[0]==depth.revision && CleanWaterRevisions[1]==rotation.revision
        && CleanWaterTextures[0] && CleanWaterTextures[1])return true;
    if(CleanWaterFailed[0]==depth.revision && CleanWaterFailed[1]==rotation.revision)return false;
    // A replay jump can replace the water maps hundreds of times without a draw
    // to flush the batch. Retire old uploads before growing the staging buffer again.
    if(Batch_Is_Full() && !Flush())return false;
    SDL_GPUTexture *next[2]={nullptr,nullptr};
    auto fail=[&]() {
        for(unsigned i=0;i<2;++i)
            if(next[i] && next[i]!=CleanWaterTextures[i])SDL_ReleaseGPUTexture(GpuDevice,next[i]);
        CleanWaterFailed[0]=depth.revision;CleanWaterFailed[1]=rotation.revision;return false;
    };
    const SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if(!SDL_GPUTextureSupportsFormat(GpuDevice,SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,SDL_GPU_TEXTURETYPE_2D,usage))return fail();
    for(unsigned i=0;i<2;++i) {
        const auto &image=*images[i];
        if(image.width<2 || image.height<2 || image.width>2048 || image.height>2048
            || image.pixels.size()!=size_t(image.width)*image.height)return fail();
        if(!CleanWaterSamplers[i]) {
            SDL_GPUSamplerCreateInfo info={};
            info.min_filter=info.mag_filter=i?SDL_GPU_FILTER_NEAREST:SDL_GPU_FILTER_LINEAR;
            info.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            info.address_mode_u=info.address_mode_v=info.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            CleanWaterSamplers[i]=SDL_CreateGPUSampler(GpuDevice,&info);
            if(!CleanWaterSamplers[i])return fail();
        }
        if(CleanWaterRevisions[i]==image.revision && CleanWaterTextures[i])continue;
        // All uploads precede all draws in a batch. SDL can cycle a complete
        // rewrite for submitted work, but a recorded reader still needs the
        // old handle until this batch is submitted.
        auto *current=CleanWaterTextures[i];
        if(current && CleanWaterWidth[i]==image.width && CleanWaterHeight[i]==image.height &&
           std::none_of(Draws.begin(),Draws.end(),[current](const SdlRecordedDraw &draw) {
               for(unsigned s=0;s<draw.SamplerCount;++s)if(draw.Textures[s]==current)return true;
               for(unsigned s=0;s<draw.VertexSamplerCount;++s)if(draw.VertexTextures[s]==current)return true;
               return false;
           })) {
            next[i]=current;
            continue;
        }
        SDL_GPUTextureCreateInfo info={};info.type=SDL_GPU_TEXTURETYPE_2D;
        info.format=SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;info.usage=usage;
        info.width=image.width;info.height=image.height;info.layer_count_or_depth=1;info.num_levels=1;
        next[i]=SDL_CreateGPUTexture(GpuDevice,&info);if(!next[i])return fail();
    }
    // Allocate one staging range before queuing either upload, so failure cannot
    // leave queued references to unpublished resources.
    size_t total=0;for(unsigned i=0;i<2;++i)if(next[i])total+=images[i]->pixels.size()*sizeof(WaterCleanPrecompute::Pixel);
    uint32_t offset=0;auto *bytes=total?Upload_Space(uint32_t(total),offset):nullptr;
    if(total && !bytes)return fail();
    for(unsigned i=0;i<2;++i)if(next[i]) {
        const auto &image=*images[i];const size_t size=image.pixels.size()*sizeof(WaterCleanPrecompute::Pixel);
        memcpy(bytes,image.pixels.data(),size);
        // Only an existing image can have earlier submitted readers.
        Queue_Texture_Upload(next[i],0,image.width,image.height,offset,next[i]==CleanWaterTextures[i]);
        bytes+=size;offset+=uint32_t(size);
    }
    for(unsigned i=0;i<2;++i)if(next[i]) {
        if(CleanWaterTextures[i] && CleanWaterTextures[i]!=next[i])Release_After_Batch(CleanWaterTextures[i],nullptr);
        CleanWaterWidth[i]=images[i]->width;CleanWaterHeight[i]=images[i]->height;
        CleanWaterTextures[i]=next[i];CleanWaterRevisions[i]=images[i]->revision;++CleanWaterUploads[i];
    }
    CleanWaterFailed[0]=CleanWaterFailed[1]=0;return true;
}
