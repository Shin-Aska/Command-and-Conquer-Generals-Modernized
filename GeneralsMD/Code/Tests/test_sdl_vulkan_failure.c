// SPDX-License-Identifier: GPL-3.0-or-later
// Build the private backend in this test only. Swap function pointers on our
// own device so failures do not require an actual driver reset or memory pressure.
#define SDL_MAIN_HANDLED
#include "gpu/vulkan/SDL_gpu_vulkan.c"
#undef main
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #expr, SDL_GetError()); \
    return 1; \
} } while (0)

static PFN_vkDestroyImage realDestroy;
static Uint32 imageDestroys, binds, submits;

static VKAPI_ATTR void VKAPI_CALL countDestroy(VkDevice device, VkImage image, const VkAllocationCallbacks *callbacks)
{
    if (++imageDestroys == 1) realDestroy(device, image, callbacks);
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectBind(VkDevice d, VkImage i, VkDeviceMemory m, VkDeviceSize offset)
{
    ++binds;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectBuffer(VkDevice d, const VkBufferCreateInfo *info,
                                                     const VkAllocationCallbacks *callbacks, VkBuffer *buffer)
{
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectSubmit(VkQueue q, Uint32 n, const VkSubmitInfo *submitsInfo, VkFence f)
{
    ++submits;
    return VK_ERROR_DEVICE_LOST;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectCommand(VkDevice d, const VkCommandBufferAllocateInfo *info,
                                                     VkCommandBuffer *cmd)
{
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectPresent(VkQueue q, const VkPresentInfoKHR *info)
{
    return VK_ERROR_DEVICE_LOST;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectAcquire(VkDevice d, VkSwapchainKHR s, Uint64 timeout,
                                                    VkSemaphore sem, VkFence fence, Uint32 *index)
{
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectMap(VkDevice d, VkDeviceMemory m, VkDeviceSize offset,
                                                VkDeviceSize size, VkMemoryMapFlags flags, void **data)
{
    return VK_ERROR_MEMORY_MAP_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectAllocate(VkDevice d, const VkMemoryAllocateInfo *info,
                                                     const VkAllocationCallbacks *callbacks, VkDeviceMemory *mem)
{
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectCreate(VkDevice d, const VkImageCreateInfo *info,
                                                   const VkAllocationCallbacks *callbacks, VkImage *image)
{
    // Failed Vulkan calls may leave their output undefined.
    *image = (VkImage)(uintptr_t)1;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectView(VkDevice d, const VkImageViewCreateInfo *info,
                                                 const VkAllocationCallbacks *callbacks, VkImageView *view)
{
    *view = (VkImageView)(uintptr_t)1;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectBegin(VkCommandBuffer cmd, const VkCommandBufferBeginInfo *info)
{
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

static VKAPI_ATTR VkResult VKAPI_CALL rejectResetFences(VkDevice d, Uint32 count, const VkFence *fences)
{
    return VK_ERROR_DEVICE_LOST;
}

static PFN_vkDeviceWaitIdle realWait;
static VKAPI_ATTR VkResult VKAPI_CALL rejectIdle(VkDevice d)
{
    // Only report loss once the real driver's work is complete.
    realWait(d);
    return VK_ERROR_DEVICE_LOST;
}

int main(int argc, char **argv)
{
    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO)) return 77;
    static const char *operations[] = {
        "vkQueueSubmit", "uniform buffer", "vkAllocateCommandBuffers",
        "vkQueuePresentKHR", "vkAcquireNextImageKHR", "vkBeginCommandBuffer",
        "vkResetFences", "vkDeviceWaitIdle"
    };
    for (int scenario = 0; scenario < (int)SDL_arraysize(operations); ++scenario) {
        SDL_Window *window = NULL;
        const char *operation = operations[scenario];
        SDL_GPUDevice *device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
        if (!device && !scenario) {
            fprintf(stderr, "No Vulkan device: %s\n", SDL_GetError());
            return 77;
        }
        REQUIRE(device);
        VulkanRenderer *r = (VulkanRenderer *)device->driverData;
        SDL_PropertiesID props = SDL_GetGPUDeviceProperties(device);
        SDL_AtomicInt *stopped = SDL_GetPointerProperty(props, "gm.vulkan.failed", NULL);
        REQUIRE(stopped && !SDL_GetAtomicInt(stopped));

        if (scenario == 0) {
            SDL_GPUTextureCreateInfo info = {0};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.width = info.height = 32;
            info.layer_count_or_depth = info.num_levels = 1;
            PFN_vkBindImageMemory bind = r->vkBindImageMemory;
            realDestroy = r->vkDestroyImage;
            r->vkDestroyImage = countDestroy;
            PFN_vkCreateImage create = r->vkCreateImage;
            r->vkCreateImage = rejectCreate;
            REQUIRE(!SDL_CreateGPUTexture(device, &info));
            REQUIRE(imageDestroys == 0);
            r->vkCreateImage = create;
            r->vkBindImageMemory = rejectBind;
            REQUIRE(!SDL_CreateGPUTexture(device, &info));
            REQUIRE(binds && imageDestroys == 1 && !GM_Stopped(r));
            r->vkBindImageMemory = bind;
            PFN_vkCreateImageView createView = r->vkCreateImageView;
            r->vkCreateImageView = rejectView;
            imageDestroys = 0;
            REQUIRE(!SDL_CreateGPUTexture(device, &info));
            REQUIRE(imageDestroys == 1 && !GM_Stopped(r));
            r->vkCreateImageView = createView;
            r->vkDestroyImage = realDestroy;

            Uint32 type;
            for (type = 0; type < r->memoryProperties.memoryTypeCount; ++type)
                if (r->memoryProperties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) break;
            REQUIRE(type < r->memoryProperties.memoryTypeCount);
            VulkanMemorySubAllocator *pool = &r->memoryAllocator->subAllocators[type];
            Uint32 count = pool->allocationCount;
            VulkanMemoryAllocation *allocation = NULL;
            PFN_vkAllocateMemory allocate = r->vkAllocateMemory;
            r->vkAllocateMemory = rejectAllocate;
            REQUIRE(!VULKAN_INTERNAL_AllocateMemory(r, type, 4096, 1, &allocation));
            REQUIRE(pool->allocationCount == count && !allocation);
            r->vkAllocateMemory = allocate;
            PFN_vkMapMemory map = r->vkMapMemory;
            r->vkMapMemory = rejectMap;
            REQUIRE(!VULKAN_INTERNAL_AllocateMemory(r, type, 4096, 1, &allocation));
            REQUIRE(pool->allocationCount == count && !allocation);
            r->vkMapMemory = map;

            SDL_GPUTexture *texture = SDL_CreateGPUTexture(device, &info);
            REQUIRE(texture);
            SDL_ReleaseGPUTexture(device, texture);
            REQUIRE(SDL_WaitForGPUIdle(device));

            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(cmd);
            r->vkQueueSubmit = rejectSubmit;
            REQUIRE(!SDL_SubmitGPUCommandBufferAndAcquireFence(cmd));
            REQUIRE(submits == 1 && r->submittedCommandBufferCount == 0);
        } else if (scenario == 1) {
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(cmd);
            Uint32 previous = r->uniformBufferPoolCount;
            r->uniformBufferPoolCount = 0;
            r->vkCreateBuffer = rejectBuffer;
            Uint32 data = 1;
            SDL_PushGPUVertexUniformData(cmd, 0, &data, sizeof(data));
            r->uniformBufferPoolCount = previous;
            REQUIRE(GM_Stopped(r));
            REQUIRE(!SDL_SubmitGPUCommandBuffer(cmd));
        } else if (scenario == 2) {
            r->vkAllocateCommandBuffers = rejectCommand;
            REQUIRE(!SDL_AcquireGPUCommandBuffer(device));
        } else if (scenario == 3 || scenario == 4) {
            window = SDL_CreateWindow("Vulkan failure test", 64, 64,
                SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_UTILITY);
            REQUIRE(window && SDL_ClaimWindowForGPUDevice(device, window));
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
            SDL_GPUTexture *texture = NULL;
            REQUIRE(cmd && SDL_AcquireGPUSwapchainTexture(cmd, window, &texture, NULL, NULL));
            REQUIRE(!texture && !GM_Stopped(r));
            REQUIRE(SDL_ShowWindow(window));
            SDL_PumpEvents();
            if (scenario == 3) {
                REQUIRE(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &texture, NULL, NULL));
                REQUIRE(texture);
                r->vkQueuePresentKHR = rejectPresent;
                REQUIRE(!SDL_SubmitGPUCommandBufferAndAcquireFence(cmd));
                REQUIRE(r->submittedCommandBufferCount >= 1);
                REQUIRE(SDL_WaitForGPUIdle(device));
                REQUIRE(!r->submittedCommandBufferCount);
            } else {
                r->vkAcquireNextImageKHR = rejectAcquire;
                REQUIRE(!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &texture, NULL, NULL));
                REQUIRE(!SDL_SubmitGPUCommandBuffer(cmd));
            }
        } else if (scenario == 5) {
            r->vkBeginCommandBuffer = rejectBegin;
            REQUIRE(!SDL_AcquireGPUCommandBuffer(device));
        } else {
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(cmd && SDL_SubmitGPUCommandBuffer(cmd));
            if (scenario == 6) {
                REQUIRE(SDL_WaitForGPUIdle(device));
                REQUIRE(r->fencePool.availableFenceCount > 0);
                r->vkResetFences = rejectResetFences;
                cmd = SDL_AcquireGPUCommandBuffer(device);
                REQUIRE(cmd && !SDL_SubmitGPUCommandBuffer(cmd));
            } else {
                realWait = r->vkDeviceWaitIdle;
                r->vkDeviceWaitIdle = rejectIdle;
                REQUIRE(!SDL_WaitForGPUIdle(device));
                REQUIRE(!r->submittedCommandBufferCount);
                r->vkDeviceWaitIdle = realWait;
            }
        }

        REQUIRE(SDL_GetAtomicInt(stopped));

        GM_StopVulkan(r, "later error", "must not mask the cause");
        REQUIRE(SDL_strstr(SDL_GetStringProperty(props, "gm.vulkan.error", ""), operation));
        for (int i = 0; i < 1000; ++i) REQUIRE(!SDL_AcquireGPUCommandBuffer(device));
        REQUIRE(submits == 1);
        if (window) {
            SDL_ReleaseWindowFromGPUDevice(device, window);
            SDL_DestroyWindow(window);
        }
        SDL_DestroyGPUDevice(device);
        fprintf(stderr, "Passed %s\n", operation);
    }
    SDL_Quit();
    return 0;
}
