// SDL driver selection and the retry policy shared by the game and standalone tools.
#include "SdlGpuBackend.h"
#include "SdlDeviceProperties.h"
#include <SDL3/SDL.h>
#include <cstdlib>
#include <cstring>

namespace SdlGpuBackend {
static bool RayOption(const char *name)
{
	if (!Features.RayQueries) return false;
	const char *value = std::getenv(name);
	return value && std::strcmp(value, "1") == 0;
}

bool HardwareSunRequested() { return RayOption("ZH_HARDWARE_SUN_SHADOW"); }
bool HardwareWaterPathRequested() { return RayOption("ZH_HARDWARE_WATER_PATH_TRACING"); }
bool HardwareWaterRequested()
{
	return RayOption("ZH_HARDWARE_WATER_REFLECTIONS") || HardwareWaterPathRequested();
}

SDL_GPUDevice *CreateDevice(bool optionalRayQuery, GraphicsAdapters *adapters, std::string &error)
{
#if defined(ZH_SDL_GPU_VULKAN)
	constexpr auto configuredDriver = "vulkan";
	constexpr auto shaderProperty = SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN;
#elif defined(ZH_SDL_GPU_METAL)
	constexpr auto configuredDriver = "metal";
	constexpr auto shaderProperty = SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN;
#else
#error Configure exactly one SDL GPU driver capability
#endif
	const bool debug = std::getenv("ZH_GPU_DEBUG") != nullptr;
	const bool requiredRayQuery = RayOption("ZH_GPU_RAY_QUERY") || HardwareSunRequested() || HardwareWaterRequested();
	optionalRayQuery = optionalRayQuery && Features.RayQueries;
	// SDL checks this hint before the device creation property.
	SDL_SetHintWithPriority(SDL_HINT_GPU_DRIVER, configuredDriver, SDL_HINT_OVERRIDE);
	auto createDevice = [debug, adapters](bool requireRayQuery, bool allowRayQuery) {
		SDL_PropertiesID props = SDL_CreateProperties();
		SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug);
		SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, configuredDriver);
		SDL_SetBooleanProperty(props, shaderProperty, true);
		if (requireRayQuery) {
			SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_REQUIRE_HARDWARE_ACCELERATION_BOOLEAN, true);
			SDL_SetBooleanProperty(props, "zhr.vulkan.ray_query", true);
		} else if (allowRayQuery) {
			SDL_SetBooleanProperty(props, "zhr.vulkan.ray_query_optional", true);
		}
		SDL_GPUDevice *device = CreateWithProperties(props, adapters);
		SDL_DestroyProperties(props);
		return device;
	};
	SDL_GPUDevice *device = createDevice(requiredRayQuery, optionalRayQuery);
	if (!device && (requiredRayQuery || optionalRayQuery)) {
		SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "Ray-query opt-in unavailable: %s; retrying ordinary Vulkan rendering", SDL_GetError());
		// Retry with the same driver and shader format.
		device = createDevice(false, false);
	}
	if (device == NULL) {
		error = std::string("SDL GPU ") + configuredDriver + " device creation failed: " + SDL_GetError();
		return nullptr;
	}
	const char *actualDriver = SDL_GetGPUDeviceDriver(device);
	if (actualDriver == NULL || strcmp(actualDriver, configuredDriver) != 0) {
		error = std::string("SDL GPU requires configured driver ") + configuredDriver + "; SDL returned "
			+ (actualDriver ? actualDriver : "an unnamed GPU driver");
		SDL_DestroyGPUDevice(device);
		return nullptr;
	}
	return device;
}

bool UseSceneColourTail()
{
	const char *option = std::getenv("ZH_SCENE_COLOUR_TAIL");
	return Features.SceneColourTailByDefault ? !option || strcmp(option, "0") != 0
	                                         : option && strcmp(option, "1") == 0;
}
}
