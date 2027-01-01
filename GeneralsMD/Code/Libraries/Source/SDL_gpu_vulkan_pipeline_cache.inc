// SPDX-License-Identifier: GPL-3.0-or-later
// Private SDL Vulkan backend extension. Only game devices with a profile opt in.
// The driver owns the opaque payload. Never persist pipeline or shader handles.
#define GM_VULKAN_PIPELINE_CACHE 1
#define GM_MAX_PIPELINE_CACHE_BYTES (128u * 1024u * 1024u)

typedef struct GM_CacheHeader
{
    Uint32 version, pointerSize, driver, size, checksum;
} GM_CacheHeader;

typedef struct GM_PipelineStats
{
    SDL_AtomicInt created, valid, hits;
} GM_PipelineStats;

typedef struct GM_PipelineCache
{
    VkPipelineCache handle;
    char *path;
    GM_CacheHeader loaded;
    bool trace;
    GM_PipelineStats graphics, compute;
} GM_PipelineCache;

// Vulkan's version-one header is always little endian, including on big-endian hosts.
static bool GM_CompatiblePipelineCache(const VkPhysicalDeviceProperties *gpu, const void *data, size_t size)
{
    const Uint32 expected[] = {
        SDL_Swap32LE(32), SDL_Swap32LE(VK_PIPELINE_CACHE_HEADER_VERSION_ONE),
        SDL_Swap32LE(gpu->vendorID), SDL_Swap32LE(gpu->deviceID)
    };
    return size > 32 && size <= GM_MAX_PIPELINE_CACHE_BYTES &&
           !SDL_memcmp(data, expected, sizeof(expected)) &&
           !SDL_memcmp((const Uint8 *)data + sizeof(expected), gpu->pipelineCacheUUID, VK_UUID_SIZE);
}

static void *GM_ReadPipelineCache(GM_PipelineCache *cache, const VkPhysicalDeviceProperties *gpu)
{
    SDL_IOStream *file = SDL_IOFromFile(cache->path, "rb");
    if (!file) return NULL;
    GM_CacheHeader header;
    void *data = NULL;
    if (SDL_ReadIO(file, &header, sizeof(header)) == sizeof(header) &&
        header.version == 1 && header.pointerSize == sizeof(void *) && header.driver == gpu->driverVersion &&
        header.size > 32 && header.size <= GM_MAX_PIPELINE_CACHE_BYTES &&
        SDL_GetIOSize(file) == (Sint64)(sizeof(header) + header.size)) {
        data = SDL_malloc(header.size);
        if (data && SDL_ReadIO(file, data, header.size) == header.size &&
            GM_CompatiblePipelineCache(gpu, data, header.size) &&
            SDL_murmur3_32(data, header.size, 0) == header.checksum) {
            cache->loaded = header;
        } else {
            SDL_free(data);
            data = NULL;
        }
    }
    SDL_CloseIO(file);
    return data;
}

static void GM_OpenPipelineCache(VulkanRenderer *r, SDL_PropertiesID props)
{
    const char *directory = SDL_GetStringProperty(props, "gm.vulkan.pipeline_cache_dir", NULL);
    if (!directory || !*directory) return;
    const VkPhysicalDeviceProperties *gpu = &r->physicalDeviceProperties.properties;
    GM_PipelineCache *cache = SDL_calloc(1, sizeof(*cache));
    if (!cache) return;
    if (SDL_asprintf(&cache->path, "%spipelines-%08x-%08x.bin", directory, gpu->vendorID, gpu->deviceID) < 0) {
        SDL_free(cache);
        return;
    }
    cache->trace = SDL_getenv("ZH_SHADER_CACHE_LOG") != NULL;
    void *data = GM_ReadPipelineCache(cache, gpu);
    // No EXTERNALLY_SYNCHRONIZED flag. Vulkan synchronizes access from the game's
    // render thread and pipeline workers. Export on manual completion or teardown.
    VkPipelineCacheCreateInfo info = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    info.initialDataSize = cache->loaded.size;
    info.pInitialData = data;
    VkResult result = r->vkCreatePipelineCache(r->logicalDevice, &info, NULL, &cache->handle);
    if (result != VK_SUCCESS && data) {
        SDL_zero(cache->loaded);
        info.initialDataSize = 0;
        info.pInitialData = NULL;
        result = r->vkCreatePipelineCache(r->logicalDevice, &info, NULL, &cache->handle);
    }
    SDL_free(data);
    if (result != VK_SUCCESS) {
        SDL_free(cache->path);
        SDL_free(cache);
        return;
    }
    r->gmCache = cache;
    SDL_SetNumberProperty(r->props, "gm.vulkan.pipeline_cache_loaded", cache->loaded.size);
    if (cache->trace) SDL_Log("PipelineCache: loaded %u bytes from %s", cache->loaded.size, cache->path);
}

static bool GM_WritePipelineCache(const char *path, const GM_CacheHeader *header, const void *data)
{
    char *temp = NULL;
    if (SDL_asprintf(&temp, "%s.%" SDL_PRIu64 ".%" SDL_PRIu64 ".tmp", path,
                     (Uint64)SDL_GetCurrentThreadID(), SDL_GetPerformanceCounter()) < 0) return false;
    SDL_IOStream *file = SDL_IOFromFile(temp, "wb");
    bool saved = false;
    if (file) {
        const bool written = SDL_WriteIO(file, header, sizeof(*header)) == sizeof(*header) &&
                             SDL_WriteIO(file, data, header->size) == header->size;
        saved = SDL_CloseIO(file) && written && SDL_RenamePath(temp, path);
        if (!saved) SDL_RemovePath(temp);
    }
    SDL_free(temp);
    return saved;
}

static bool GM_SavePipelineCache(VulkanRenderer *r, GM_PipelineCache *cache)
{
    const VkPhysicalDeviceProperties *gpu = &r->physicalDeviceProperties.properties;
    size_t size = 0;
    if (r->vkGetPipelineCacheData(r->logicalDevice, cache->handle, &size, NULL) != VK_SUCCESS ||
        size <= 32 || size > GM_MAX_PIPELINE_CACHE_BYTES) return false;
    void *data = SDL_malloc(size);
    if (!data) return false;
    bool saved = false;
    if (r->vkGetPipelineCacheData(r->logicalDevice, cache->handle, &size, data) == VK_SUCCESS &&
        GM_CompatiblePipelineCache(gpu, data, size)) {
        const GM_CacheHeader header = { 1, sizeof(void *), gpu->driverVersion, (Uint32)size, SDL_murmur3_32(data, size, 0) };
        saved = header.size == cache->loaded.size && header.checksum == cache->loaded.checksum;
        if (!saved) {
            saved = GM_WritePipelineCache(cache->path, &header, data);
            if (!saved) {
                SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "PipelineCache: could not save %s: %s", cache->path, SDL_GetError());
            } else {
                cache->loaded = header;
                if (cache->trace) SDL_Log("PipelineCache: saved %u bytes", header.size);
            }
        }
    }
    SDL_free(data);
    return saved;
}

static void GM_ClosePipelineCache(VulkanRenderer *r)
{
    GM_PipelineCache *cache = r->gmCache;
    if (!cache) return;
    if (cache->trace) {
        GM_PipelineStats *g = &cache->graphics, *c = &cache->compute;
        SDL_Log("PipelineCache: graphics %d hits, %d valid, %d created; compute %d hits, %d valid, %d created",
                SDL_GetAtomicInt(&g->hits), SDL_GetAtomicInt(&g->valid), SDL_GetAtomicInt(&g->created),
                SDL_GetAtomicInt(&c->hits), SDL_GetAtomicInt(&c->valid), SDL_GetAtomicInt(&c->created));
    }
#ifdef GM_VULKAN_TERMINAL_FAILURE
    if (!SDL_GetAtomicInt(&r->gmFailed))
#endif
        GM_SavePipelineCache(r, cache);
    r->vkDestroyPipelineCache(r->logicalDevice, cache->handle, NULL);
    SDL_free(cache->path);
    SDL_free(cache);
    r->gmCache = NULL;
}

// All four call sites build one pipeline with a local create info. Diagnostic
// feedback is optional and distinguishes application hits from the driver's own cache.
static VkResult GM_CreatePipeline(VulkanRenderer *r, VkGraphicsPipelineCreateInfo *graphics,
                                  VkComputePipelineCreateInfo *compute, VkPipeline *pipeline)
{
    GM_PipelineCache *cache = r->gmCache;
    VkPipelineCache handle = cache ? cache->handle : VK_NULL_HANDLE;
    VkPipelineCreationFeedbackEXT feedback = { 0 };
    VkPipelineCreationFeedbackCreateInfoEXT query = { VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO_EXT };
    const void **chain = graphics ? &graphics->pNext : &compute->pNext;
    const void *next = *chain;
    if (cache && cache->trace && r->supports.EXT_pipeline_creation_feedback) {
        query.pNext = next;
        query.pPipelineCreationFeedback = &feedback;
        *chain = &query;
    }
    VkResult result = graphics ? r->vkCreateGraphicsPipelines(r->logicalDevice, handle, 1, graphics, NULL, pipeline)
                               : r->vkCreateComputePipelines(r->logicalDevice, handle, 1, compute, NULL, pipeline);
    *chain = next;
    if (result == VK_SUCCESS && cache && cache->trace) {
        GM_PipelineStats *stats = graphics ? &cache->graphics : &cache->compute;
        SDL_AddAtomicInt(&stats->created, 1);
        if (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT_EXT) {
            SDL_AddAtomicInt(&stats->valid, 1);
            if (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT_EXT)
                SDL_AddAtomicInt(&stats->hits, 1);
        }
    }
    return result;
}
