// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_harness.h"
#include "Platform/ShaderCache.h"
#include "sdl3shadercache.h"
#include "sdl3shadercompile.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>

namespace {
namespace fs = std::filesystem;
using Code = std::vector<unsigned char>;

struct Profile {
    fs::path root = fs::temp_directory_path() / ("gm-shaders-" + std::to_string(SDL_GetPerformanceCounter()));
    fs::path folder = root / "ShaderCache" / "Vulkan";
    bool owned = fs::create_directory(root);
    bool open() const { return owned && ShaderCache::Open((root.u8string() + "\\").c_str()); }
    ~Profile() {
        ShaderCache::Close();
        if (owned) fs::remove_all(root);
    }
};

ShaderCache::Progress finish(bool rebuild)
{
    CHECK(ShaderCache::Start(rebuild));
    ShaderCache::Progress progress;
    do {
        SDL_Delay(1);
        progress = ShaderCache::Poll();
    } while (progress.Running);
    CHECK_EQ(progress.Done, progress.Total);
    return progress;
}
}

TEST(shader_cache_reopens_and_rejects_invalid_entries)
{
    Profile profile;
    CHECK(profile.open());
    if (!ShaderCache::Available()) return;
    Code first, code;
    std::string log;
    const std::string source = "void main() {}";
    CHECK(SDL3_Compile_HLSL_To_SPIRV(source, true, first, log));
    CHECK_EQ(ShaderCache::Stats().Written, 1u);
    CHECK_EQ(ShaderCache::Inspect().Files, 1u);
    if (!ShaderCache::Inspect().Files) return;
    const auto file = fs::directory_iterator(profile.folder)->path();
    CHECK_EQ(ShaderCache::Inspect().Bytes, fs::file_size(file));
    CHECK(profile.open());
    CHECK(SDL3_Compile_HLSL_To_SPIRV(source, true, code, log));
    CHECK(code == first);
    CHECK_EQ(ShaderCache::Stats().Hits, 1u);
    CHECK_EQ(ShaderCache::Stats().Compiled, 0u);

    // Corrupt payload, wrong version, truncated file. All three should self-heal.
    for (int damage = 0; damage < 3; ++damage) {
        if (damage == 2) fs::resize_file(file, 5);
        else {
            std::fstream bytes(file, std::ios::in | std::ios::out | std::ios::binary);
            const auto offset = damage ? 8 : fs::file_size(file) - 1;
            bytes.seekg(offset);
            const char changed = char(bytes.get() ^ 1);
            bytes.seekp(offset);
            bytes.put(changed);
        }
        CHECK(profile.open());
        CHECK(SDL3_Compile_HLSL_To_SPIRV(source, true, code, log));
        CHECK(code == first);
        CHECK_EQ(ShaderCache::Stats().Compiled, 1u);
        CHECK_EQ(ShaderCache::Stats().Written, 1u);
        CHECK(SDL3_Compile_HLSL_To_SPIRV(source, true, code, log));
        CHECK_EQ(ShaderCache::Stats().Hits, 1u);
    }
    CHECK(SDL3_Compile_HLSL_To_SPIRV(source, false, code, log));
    CHECK(SDL3_Compile_HLSL_To_SPIRV(source + "\n", true, code, log));
    CHECK(!SDL3_Compile_HLSL_To_SPIRV("#error rejected", true, code, log));
    CHECK_EQ(ShaderCache::Inspect().Files, 3u);
}

TEST(shader_cache_manual_build_and_read_only_fallback)
{
    Profile profile;
    CHECK(profile.open());
    if (!ShaderCache::Available()) return;
    const std::string compute = "[numthreads(1,1,1)] void main() {}";
    const std::string ray = "#version 460\nlayout(local_size_x=1) in; void main() {}";
    std::string log;
    Code code;
    CHECK(SDL3_Compile_Ray_Query_GLSL(ray, code, log));
    ShaderCache::Register(ShaderCache::Target::Compute, compute);
    ShaderCache::Register(ShaderCache::Target::Compute, compute);
    const auto partial = finish(false);
    CHECK_EQ(partial.Total, 2u);
    CHECK_EQ(partial.Compiled, 1u);
    CHECK_EQ(partial.Failed, 0u);
    CHECK_EQ(finish(false).Compiled, 0u);
    CHECK_EQ(finish(true).Compiled, 2u);
    CHECK(ShaderCache::Start(true));
    ShaderCache::Cancel();
    CHECK(profile.open());
    CHECK(SDL3_Compile_HLSL_To_SPIRV(compute, SDL3_ShaderStage::Compute, code, log));
    CHECK(SDL3_Compile_Ray_Query_GLSL(ray, code, log));
    CHECK_EQ(ShaderCache::Stats().Hits, 2u);

    // Force writes to fail even when tests run with elevated permissions.
    fs::remove_all(profile.folder);
    std::ofstream(profile.folder) << "unavailable";
    CHECK(SDL3_Compile_HLSL_To_SPIRV(compute, SDL3_ShaderStage::Compute, code, log));
    CHECK(!code.empty());
    CHECK_EQ(ShaderCache::Stats().WriteErrors, 1u);
    CHECK(!profile.open());
    CHECK(!ShaderCache::Available());
    CHECK(SDL3_Compile_HLSL_To_SPIRV(compute, SDL3_ShaderStage::Compute, code, log));
}
