// CPU-only lifetime regression: inject GameMemory's actual throwing enum after
// acquiring detached SDL handles, before publishing their retirement records.
#include "SdlGpuStorage.h"
#include "../GameEngine/Include/Common/Errors.h"
#include "Platform/OptionalAllocation.h"
#include <cstdio>
#include <cstdlib>
#include <new>

static unsigned failure = 0, armCreate = 0, armSubmit = 0;
static unsigned buffers = 0, transfers = 0, commands = 0, injected = 0;
static unsigned allocated = 0, fences = 0, completed = 0;
void *operator new(std::size_t size)
{
    const unsigned mode = failure;
    failure = 0;
    if (mode) {
        ++injected;
        if (mode == 1) throw std::bad_alloc();
        throw mode == 2 ? ERROR_OUT_OF_MEMORY : ERROR_BUG;
    }
    if (void *bytes = std::calloc(1, size ? size : 1)) return bytes;
    throw ERROR_OUT_OF_MEMORY;
}
void operator delete(void *bytes) noexcept { std::free(bytes); }
void operator delete(void *bytes, std::size_t) noexcept { std::free(bytes); }

static SDL_GPUBuffer *allocate_buffer(SDL_GPUDevice *, const SDL_GPUBufferCreateInfo *)
{
    ++buffers;
    failure = armCreate;
    return reinterpret_cast<SDL_GPUBuffer *>(1);
}
static SDL_GPUTransferBuffer *allocate_transfer(SDL_GPUDevice *, const SDL_GPUTransferBufferCreateInfo *)
{
    ++transfers;
    return reinterpret_cast<SDL_GPUTransferBuffer *>(uintptr_t(++allocated));
}
static void *map_transfer(SDL_GPUDevice *, SDL_GPUTransferBuffer *, bool)
{
    static unsigned data[4];
    return data;
}
static void release_buffer(SDL_GPUDevice *, SDL_GPUBuffer *) { --buffers; }
static void release_transfer(SDL_GPUDevice *, SDL_GPUTransferBuffer *) { --transfers; }
static void unmap_transfer(SDL_GPUDevice *, SDL_GPUTransferBuffer *) {}
static SDL_GPUCommandBuffer *acquire_commands(SDL_GPUDevice *)
{
    ++commands;
    return reinterpret_cast<SDL_GPUCommandBuffer *>(3);
}
static SDL_GPUCopyPass *begin_copy(SDL_GPUCommandBuffer *)
{
    return reinterpret_cast<SDL_GPUCopyPass *>(4);
}
static void upload(SDL_GPUCopyPass *, const SDL_GPUTransferBufferLocation *, const SDL_GPUBufferRegion *, bool) {}
static void end_copy(SDL_GPUCopyPass *) { failure = armSubmit; }
static bool cancel_commands(SDL_GPUCommandBuffer *) { --commands; return true; }
static SDL_GPUFence *submit_commands(SDL_GPUCommandBuffer *) {
    --commands;
    ++fences;
    static uintptr_t serial=0;
    return reinterpret_cast<SDL_GPUFence *>(++serial);
}
static bool query_fence(SDL_GPUDevice *, SDL_GPUFence *fence) {
    return reinterpret_cast<uintptr_t>(fence)<=completed;
}
static bool wait_fences(SDL_GPUDevice *, bool, SDL_GPUFence *const *, Uint32) { return true; }
static void release_fence(SDL_GPUDevice *, SDL_GPUFence *) { --fences; }

// Compile the production implementation against detached handle accounting.
// The fake fences allow deterministic completion without a device or window.
#define SDL_ReleaseGPUBuffer release_buffer
#define SDL_ReleaseGPUTransferBuffer release_transfer
#define SDL_UnmapGPUTransferBuffer unmap_transfer
#define SDL_AcquireGPUCommandBuffer acquire_commands
#define SDL_BeginGPUCopyPass begin_copy
#define SDL_UploadToGPUBuffer upload
#define SDL_EndGPUCopyPass end_copy
#define SDL_CancelGPUCommandBuffer cancel_commands
#define SDL_SubmitGPUCommandBufferAndAcquireFence submit_commands
#define SDL_QueryGPUFence query_fence
#define SDL_WaitForGPUFences wait_fences
#define SDL_ReleaseGPUFence release_fence
#include "../GameEngineDevice/Source/Renderer/SDL3/SdlGpuStorage.cpp"

#define CHECK(value) do { if (!(value)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #value); return 1; } } while (0)
int main()
{
    std::string error;
    error.reserve(128);
    auto *device = reinterpret_cast<SDL_GPUDevice *>(5);
    const SdlStorageAllocator allocator = {allocate_buffer, allocate_transfer, map_transfer};
    for (unsigned mode : {1u, 2u, 3u}) {
        bool propagated = false;
        {
            SdlGpuStorage storage(device, [] { return true; }, [](SDL_GPUBuffer *) {}, allocator);
            SdlGpuStorage::Buffer buffer;
            armCreate = mode;
            bool accepted = false;
            try {
                accepted = OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
                    return storage.Create(16, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, buffer, error);
                });
            } catch (ErrorCode caught) { propagated = caught == ERROR_BUG; }
            armCreate = 0;
            CHECK(!accepted && propagated == (mode == 3) && !failure);
            CHECK(buffers == 0 && storage.Native(buffer) == nullptr);
            CHECK(storage.Create(16, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, buffer, error));
            CHECK(buffers == 1 && storage.Native(buffer));
            unsigned data[4] = {};
            const SdlStorageUpdate update = {0, sizeof(data), data};
            armSubmit = mode;
            propagated = false;
            try {
                accepted = OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
                    return storage.Write(buffer, &update, 1, error);
                });
            } catch (ErrorCode caught) { propagated = caught == ERROR_BUG; }
            armSubmit = 0;
            CHECK(!accepted && propagated == (mode == 3) && !failure);
            CHECK(buffers == 1 && transfers == 0 && commands == 0);
            CHECK(storage.PendingSubmissions() == 0 && storage.Native(buffer));
        }
        CHECK(buffers == 0 && transfers == 0 && commands == 0);
    }
    CHECK(injected == 6);
    {
        SdlGpuStorage storage(device, [] { return true; }, [](SDL_GPUBuffer *) {}, allocator);
        SdlGpuStorage::Buffer buffer;
        CHECK(storage.Create(16, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, buffer, error));
        unsigned data[4] = {};
        const SdlStorageUpdate full = {0, sizeof(data), data}, partial = {4, 4, data};
        allocated=0;
        // An outstanding copy must never hand its source to another write.
        CHECK(storage.Write(buffer,&full,1,error));
        CHECK(storage.Write(buffer,&full,1,error));
        CHECK(allocated==2 && transfers==2 && fences==2);
        completed=1;
        storage.Collect();
        CHECK(storage.PendingSubmissions()==1 && fences==1 && transfers==2);
        CHECK(storage.Write(buffer,&partial,1,error));
        CHECK(allocated==2 && transfers==2);
        completed=3;
        storage.Collect();
        // A short copy must retain the true capacity of the upload it used.
        CHECK(storage.Write(buffer,&full,1,error));
        CHECK(storage.Write(buffer,&full,1,error));
        CHECK(allocated==2);
        for(unsigned i=0;i<10;++i) CHECK(storage.Write(buffer,&full,1,error));
        CHECK(allocated==12 && fences==12);
        completed=15;
        storage.Collect();
        CHECK(storage.PendingSubmissions()==0 && fences==0 && transfers==8);
        CHECK(storage.Write(buffer,&full,1,error));
        CHECK(storage.Close(error));
        CHECK(!buffers && !transfers && !commands && !fences);
    }
    std::printf("PASS storage allocation refusal cleans handles and preserves non-memory errors\n");
}
