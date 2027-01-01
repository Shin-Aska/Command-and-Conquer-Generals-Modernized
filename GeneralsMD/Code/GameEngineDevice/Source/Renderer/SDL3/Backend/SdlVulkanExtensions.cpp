// Services provided by the project's private SDL Vulkan extensions.
#include "SdlGpuBackend.h"
#include "SdlDeviceProperties.h"
#include "SdlGpuFrame.h"
#include "Platform/GraphicsAdapters.h"
#include "SDL_gpu_vulkan_rayquery.h"
#include "sdl3shadercache.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#if !defined(_WIN32)
#include <execinfo.h>
#endif

namespace SdlGpuBackend {
const Capabilities Features = [] {
	Capabilities caps;
	caps.RayQueries = true;
	caps.MappedSunShadows = true;
	caps.LightShafts = true;
	caps.WaterCapture = true;
	caps.WaterMaterialProfiles = true;
	caps.SceneColourTailByDefault = true;
	caps.DeviceLocalMemory = true;
	return caps;
}();

static void SDLCALL CollectAdapter(void *context, SDL_PropertiesID list, const char *id)
{
	auto &devices = static_cast<GraphicsAdapters *>(context)->devices;
	devices.push_back({id, SDL_GetStringProperty(list, id, "")});
}

SDL_GPUDevice *CreateWithProperties(SDL_PropertiesID props, GraphicsAdapters *adapters)
{
	const char *cacheDir = ShaderCache::Directory();
	if (*cacheDir) SDL_SetStringProperty(props, "gm.vulkan.pipeline_cache_dir", cacheDir);
	// The Vulkan backend reports eligible UUID/name pairs from the very
	// same instance that ranks devices. A retry gets a fresh list.
	const SDL_PropertiesID list = adapters ? SDL_CreateProperties() : 0;
	if (list) {
		SDL_SetNumberProperty(props, "gm.vulkan.adapters", list);
		SDL_SetStringProperty(props, "gm.vulkan.preferred", adapters->preferred.c_str());
	}
	SDL_GPUDevice *device = SDL_CreateGPUDeviceWithProperties(props);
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
	return device;
}

bool IsDiscrete(SDL_GPUDevice *device)
{
	return device && SDL_GetBooleanProperty(SDL_GetGPUDeviceProperties(device), "zhr.vulkan.device.discrete", false);
}
int DeviceLocalMemoryMiB(SDL_GPUDevice *device) { return GM_SDLVulkanDeviceLocalMemoryMiB(device); }
bool SavePipelineCache(SDL_GPUDevice *device) { return GM_SDLSavePipelineCache(device); }
bool RayQueriesSupported(SDL_GPUDevice *device, char *diagnostic, std::size_t capacity)
{
	return ZHR_SDLRayQuerySupported(device, diagnostic, capacity);
}
bool ParticleBindingsSupported(SDL_GPUDevice *device)
{
	const char *driver = device ? SDL_GetGPUDeviceDriver(device) : nullptr;
	return driver && strcmp(driver, "vulkan") == 0;
}

bool UseOceanCompute(SDL_GPUDevice *device)
{
	static const bool enabled = [] {
		const char *option = std::getenv("ZH_WATER_COMPUTE_FFT");
		return !option || strcmp(option, "0") != 0;
	}();
	return enabled && device && strcmp(SDL_GetGPUDeviceDriver(device), "vulkan") == 0;
}

void TraceTargetAlias(unsigned event)
{
#if !defined(_WIN32)
	void *stack[16];
	const int count = backtrace(stack, 16);
	fprintf(stderr, "target-alias-stack: begin event=%u frames=%d\n", event, count);
	fflush(stderr);
	backtrace_symbols_fd(stack, count, 2);
	fprintf(stderr, "target-alias-stack: end event=%u\n", event);
#else
	(void)event;
#endif
}
}

void SdlGpuFrame::Release_Water_Timestamps()
{
	if (WaterGpuTimer) {
		// Successful timestamp reads already waited on the covering SDL fence.
		if (WaterGpuTimingFailed && ZHR_SDLRayWaitForRetirement(GpuDevice) == ZHR_SDLRAY_RETIRE_REFUSED)
			std::terminate();
		ZHR_SDLGpuTimerDestroy(WaterGpuTimer);
		WaterGpuTimer = nullptr;
	}
}

void SdlGpuFrame::Enable_Water_Gpu_Timing()
{
	if (TriedWaterGpuTiming) return;
	TriedWaterGpuTiming = true;
	WaterGpuTimer = ZHR_SDLGpuTimerCreate(GpuDevice, SDL_arraysize(WaterTimerPasses));
	fprintf(stderr, "Modern water GPU timestamps: %s\n", WaterGpuTimer ? "enabled" : "unavailable on this device");
}

void SdlGpuFrame::Reset_Water_Timestamps(SDL_GPUCommandBuffer *commands)
{
	if (!Water_Gpu_Timing_Enabled() || !SerializeSubmits) return;
	WaterTimerBatch = commands;
	WaterTimerCount = 0;
	ZHR_SDLGpuTimerReset(WaterGpuTimer, commands);
}

unsigned SdlGpuFrame::Begin_Water_Timestamps(SDL_GPUCommandBuffer *commands, SdlWaterGpuTiming::Pass pass)
{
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
	return NoWaterTimestamp;
}

void SdlGpuFrame::End_Water_Timestamps(SDL_GPUCommandBuffer *commands, unsigned scope)
{
	if (scope != NoWaterTimestamp)
		ZHR_SDLGpuTimerStamp(WaterGpuTimer, commands, 2 * scope + 1);
}

void SdlGpuFrame::Collect_Water_Timestamps(SDL_GPUCommandBuffer *commands, bool completed)
{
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
}
