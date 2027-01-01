// SPDX-License-Identifier: GPL-3.0-or-later
#include "sdl3shadercache.h"
#include "sdl3shadercompile.h"
#include "Platform/ShaderCache.h"

#include <SDL3/SDL.h>
#include <glslang/build_info.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>

namespace ShaderCache
{
namespace
{
using Source = std::pair<Target, std::string>;
using Code = std::vector<unsigned char>;

// Bump the revision when changing compiler flags, entry point or targets.
// Source changes get separate keys. No driver or GPU-specific data is stored.
constexpr Uint32 Revision = 1;
constexpr Uint32 MaxBytes = 8 * 1024 * 1024;
struct Header
{
    Uint64 Key;
    Uint32 Revision, Major, Minor, Patch, Stage, SourceHash, Size, CodeHash;
};
static_assert(sizeof(Header) == 40);

std::string directory;
bool trace = false;
std::atomic<unsigned> hits{0}, compiled{0}, written{0}, writeErrors{0};
std::mutex sourcesMutex;
std::set<Source> sources;

struct Batch
{
    SDL_Thread *Thread = nullptr;
    std::vector<Source> Jobs;
    bool Rebuild = false;
    std::atomic<bool> Stop{false}, Finished{false};
    std::atomic<unsigned> Done{0}, Compiled{0}, Failed{0};
} batch;

struct Entry
{
    Header Info{};
    std::string Path;

    Entry(Target target, const std::string &source)
    {
        Uint64 hash = 14695981039346656037ull ^ Uint64(target);
        for (unsigned char c : source) hash = (hash ^ c) * 1099511628211ull;
        Info = {hash, Revision, GLSLANG_VERSION_MAJOR, GLSLANG_VERSION_MINOR, GLSLANG_VERSION_PATCH,
            Uint32(target), SDL_murmur3_32(source.data(), source.size(), 0), 0, 0};
        char name[32];
        std::snprintf(name, sizeof(name), "%016llx.gmsc", static_cast<unsigned long long>(hash));
        Path = directory + name;
    }

    bool read(Code &code) const
    {
        SDL_IOStream *file = SDL_IOFromFile(Path.c_str(), "rb");
        if (!file) return false;
        Header saved;
        bool ok = SDL_ReadIO(file, &saved, sizeof(saved)) == sizeof(saved)
            && !std::memcmp(&saved, &Info, offsetof(Header, Size))
            && saved.Size >= 20 && saved.Size <= MaxBytes && saved.Size % 4 == 0
            && SDL_GetIOSize(file) == Sint64(sizeof(saved) + saved.Size);
        if (ok) {
            code.resize(saved.Size);
            ok = SDL_ReadIO(file, code.data(), code.size()) == code.size()
                && SDL_murmur3_32(code.data(), code.size(), 0) == saved.CodeHash;
            if (ok) {
                // Bound the reflection tables before handing bytes to the renderer.
                Uint32 words[5];
                std::memcpy(words, code.data(), sizeof(words));
                ok = words[0] == 0x07230203 && words[1] == (Info.Stage == Uint32(Target::RayQuery) ? 0x10400u : 0x10000u)
                    && words[3] && words[3] <= 0x3fffff && !words[4];
            }
        }
        SDL_CloseIO(file);
        return ok;
    }

    bool write(const Code &code) const
    {
        if (code.size() > MaxBytes) return false;
        Header saved = Info;
        saved.Size = Uint32(code.size());
        saved.CodeHash = SDL_murmur3_32(code.data(), code.size(), 0);
        // A game launch and the manual build can race. Never truncate a live entry.
        const auto temp = Path + "." + std::to_string(SDL_GetCurrentThreadID()) + "."
            + std::to_string(SDL_GetPerformanceCounter()) + ".tmp";
        SDL_IOStream *file = SDL_IOFromFile(temp.c_str(), "wb");
        if (!file) return false;
        const bool ok = SDL_WriteIO(file, &saved, sizeof(saved)) == sizeof(saved)
            && SDL_WriteIO(file, code.data(), code.size()) == code.size();
        if (SDL_CloseIO(file) && ok && SDL_RenamePath(temp.c_str(), Path.c_str())) return true;
        SDL_RemovePath(temp.c_str());
        return false;
    }
};

bool get(Target target, const std::string &source, Code &code, std::string &log)
{
    if (!Available()) return CompileUncached(target, source, code, log);
    Entry entry(target, source);
    const bool hit = entry.read(code);
    if (trace) std::fprintf(stderr, "ShaderCache: %s %s\n", hit ? "hit" : "compile", entry.Path.c_str());
    if (hit) {
        log.clear();
        ++hits;
    } else {
        ++compiled;
        if (!CompileUncached(target, source, code, log)) return false;
        if (entry.write(code)) ++written;
        else ++writeErrors; // A read-only or full disk must not break rendering.
    }
    Register(target, source);
    return true;
}

int SDLCALL build(void *)
{
    Code code;
    std::string log;
    for (const auto &job : batch.Jobs) {
        if (batch.Stop) break;
        Entry entry(job.first, job.second);
        if (batch.Rebuild || !entry.read(code)) {
            if (CompileUncached(job.first, job.second, code, log) && entry.write(code))
                ++batch.Compiled;
            else {
                ++batch.Failed;
                std::fprintf(stderr, "ShaderCache: failed to build %s (%s)\n", entry.Path.c_str(),
                    log.empty() ? SDL_GetError() : log.c_str());
            }
        }
        ++batch.Done;
    }
    batch.Finished = true;
    return 0;
}

SDL_EnumerationResult SDLCALL countFile(void *userdata, const char *dir, const char *name)
{
    if (std::strspn(name, "0123456789abcdef") == 16 && !std::strcmp(name + 16, ".gmsc")) {
        SDL_PathInfo info;
        if (SDL_GetPathInfo((std::string(dir) + name).c_str(), &info) && info.type == SDL_PATHTYPE_FILE) {
            auto &inventory = *static_cast<Inventory *>(userdata);
            inventory.Bytes += info.size;
            ++inventory.Files;
        }
    }
    return SDL_ENUM_CONTINUE;
}
} // namespace

bool Open(const char *userData)
{
    Close();
    if (!userData || !*userData) return false;
    std::string path(userData);
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.back() != '/') path += '/';
    path += "ShaderCache/Vulkan";
    if (!SDL_CreateDirectory(path.c_str())) return false;
    directory = path + '/';
    hits = compiled = written = writeErrors = 0;
    trace = SDL_getenv("ZH_SHADER_CACHE_LOG") != nullptr;
    return true;
}

void Close()
{
    Cancel();
    sources.clear();
    directory.clear();
}

bool Available() { return !directory.empty(); }
const char *Directory() { return directory.c_str(); }
Statistics Stats() { return {hits, compiled, written, writeErrors}; }

void Register(Target target, const std::string &source)
{
    if (!Available()) return;
    std::lock_guard<std::mutex> lock(sourcesMutex);
    sources.emplace(target, source);
}

Inventory Inspect()
{
    Inventory result;
    if (!Available()) return result;
    SDL_EnumerateDirectory(directory.c_str(), countFile, &result);
    return result;
}

bool Start(bool rebuild)
{
    if (!Available() || batch.Thread) return false;
    {
        std::lock_guard<std::mutex> lock(sourcesMutex);
        batch.Jobs.assign(sources.begin(), sources.end());
    }
    if (batch.Jobs.empty()) return false;
    batch.Rebuild = rebuild;
    batch.Stop = batch.Finished = false;
    batch.Done = batch.Compiled = batch.Failed = 0;
    batch.Thread = SDL_CreateThread(build, "shader cache", nullptr);
    if (!batch.Thread) batch.Jobs.clear();
    return batch.Thread != nullptr;
}

Progress Poll()
{
    const bool running = batch.Thread && !batch.Finished;
    Progress p{batch.Done, unsigned(batch.Jobs.size()), batch.Compiled, batch.Failed, running};
    if (!running) Cancel();
    return p;
}

void Cancel()
{
    if (batch.Thread) {
        batch.Stop = true;
        SDL_WaitThread(batch.Thread, nullptr);
        batch.Thread = nullptr;
    }
    batch.Jobs.clear();
}
} // namespace ShaderCache

bool SDL3_Compile_HLSL_To_SPIRV(const std::string &source, SDL3_ShaderStage stage,
    std::vector<unsigned char> &spirv, std::string &log)
{
    using ShaderCache::Target;
    return ShaderCache::get(stage == SDL3_ShaderStage::Compute ? Target::Compute
        : stage == SDL3_ShaderStage::Vertex ? Target::Vertex : Target::Fragment, source, spirv, log);
}

bool SDL3_Compile_Ray_Query_GLSL(const std::string &source, std::vector<unsigned char> &spirv, std::string &log)
{
    return ShaderCache::get(ShaderCache::Target::RayQuery, source, spirv, log);
}
