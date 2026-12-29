// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_harness.h"
#include "sdl3shadercompile.h"
#include "SDL_gpu_vulkan_rayquery.h"
#include <SDL3/SDL.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace {
namespace fs = std::filesystem;

// Create a new device each time. No VkPipeline or in-memory cache survives a call.
Sint64 createPipeline(const fs::path &directory, const std::vector<unsigned char> &code, bool checkpoint = false)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, "gm.vulkan.pipeline_cache_dir", (directory.u8string() + "/").c_str());
    SDL_GPUDevice *device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    if (!device) return -1;

    const Sint64 loaded = SDL_GetNumberProperty(SDL_GetGPUDeviceProperties(device),
                                                "gm.vulkan.pipeline_cache_loaded", -1);
    CHECK(loaded >= 0);
    SDL_GPUComputePipelineCreateInfo info{};
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.code = code.data();
    info.code_size = code.size();
    info.entrypoint = "main";
    info.threadcount_x = info.threadcount_y = info.threadcount_z = 1;
    auto *pipeline = SDL_CreateGPUComputePipeline(device, &info);
    CHECK(pipeline);
    if (pipeline) SDL_ReleaseGPUComputePipeline(device, pipeline);
    // Compile Missing must persist while the device is still alive.
    const bool saved = checkpoint && GM_SDLSavePipelineCache(device);
    if (saved) {
        CHECK(!fs::is_empty(directory));
        CHECK(GM_SDLSavePipelineCache(device)); // unchanged data is already saved
    }
    SDL_DestroyGPUDevice(device);
    if (checkpoint && !fs::is_empty(directory)) CHECK(saved);
    return loaded;
}
}

TEST(vulkan_pipeline_cache_survives_device_recreation)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) std::exit(77);
    struct Shutdown { ~Shutdown() { SDL_Quit(); } } shutdown;
    if (!SDL_GPUSupportsShaderFormats(SDL_GPU_SHADERFORMAT_SPIRV, "vulkan")) std::exit(77);
    std::string log;
    std::vector<unsigned char> code;
    CHECK(SDL3_Compile_HLSL_To_SPIRV("[numthreads(1,1,1)] void main() {}",
                                    SDL3_ShaderStage::Compute, code, log));
    if (code.empty()) return;
    const auto root = fs::temp_directory_path() / ("gm-pipelines-" + std::to_string(SDL_GetPerformanceCounter()));
    const bool owned = fs::create_directory(root);
    CHECK(owned);
    if (!owned) return;
    struct Cleanup { fs::path root; ~Cleanup() { fs::remove_all(root); } } cleanup{root};
    CHECK_EQ(createPipeline(root, code, true), 0);
    if (fs::is_empty(root)) {
        // Vulkan permits drivers to export just the 32-byte compatibility header.
        std::printf("Driver exported no pipeline data\n");
        return;
    }
    const auto path = fs::directory_iterator(root)->path();
    CHECK_EQ(path.extension().string(), ".bin");
    CHECK(createPipeline(root, code) > 32);

    // A stale driver, a truncated file and a damaged payload must all start
    // empty, still render, and leave a usable replacement for the next device.
    for (int damage = 0; damage < 3; ++damage) {
        if (damage == 0) fs::resize_file(path, 8);
        else {
            std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
            const auto offset = damage == 1 ? 8 : fs::file_size(path) - 1;
            file.seekg(offset);
            const char changed = char(file.get() ^ 1);
            file.seekp(offset);
            file.put(changed);
        }
        CHECK_EQ(createPipeline(root, code), 0);
        CHECK(createPipeline(root, code) > 32);
    }
    // A non-directory as the cache root also works when running as root.
    CHECK_EQ(createPipeline(path, code), 0);
}
