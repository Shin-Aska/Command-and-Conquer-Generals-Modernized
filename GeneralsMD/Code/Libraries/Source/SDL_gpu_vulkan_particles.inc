/* Included by the project's SDL Vulkan backend. The first draw uses SDL to
 * bind and retain all resources. Its descriptor sets and uniform slices
 * remain immutable until the command buffer completes. */
#include "SDL_gpu_vulkan_particles.h"
SDL_COMPILE_TIME_ASSERT(GM_ParticleDescriptorSize, sizeof(VkDescriptorSet) == sizeof(Uint64));

bool GM_SDLCaptureParticleBindings(SDL_GPUCommandBuffer *command, GM_SDLParticleBindings *bindings)
{
    VulkanCommandBuffer *cb = (VulkanCommandBuffer *)command;
    VulkanGraphicsPipeline *pipeline = cb->currentGraphicsPipeline;
    if (!pipeline || cb->needVertexBufferBind ||
        pipeline->resourceLayout->vertexUniformBufferCount != 1 ||
        pipeline->resourceLayout->fragmentUniformBufferCount != 1) {
        return false;
    }
    const VkDescriptorSet sets[4] = {
        cb->vertexResourceDescriptorSet, cb->vertexUniformDescriptorSet,
        cb->fragmentResourceDescriptorSet, cb->fragmentUniformDescriptorSet
    };
    bindings->command = command;
    bindings->pipeline = (SDL_GPUGraphicsPipeline *)pipeline;
    SDL_memcpy(bindings->sets, sets, sizeof(sets));
    bindings->offsets[0] = cb->vertexUniformBuffers[0]->drawOffset;
    bindings->offsets[1] = cb->fragmentUniformBuffers[0]->drawOffset;
    return true;
}

bool GM_SDLDrawParticleRange(SDL_GPUCommandBuffer *command, const GM_SDLParticleBindings *bindings,
    Uint32 first, Uint32 count)
{
    VulkanCommandBuffer *cb = (VulkanCommandBuffer *)command;
    VulkanGraphicsPipeline *pipeline = cb->currentGraphicsPipeline;
    if (command != bindings->command || !pipeline ||
        (SDL_GPUGraphicsPipeline *)pipeline != bindings->pipeline || cb->needVertexBufferBind) {
        return false;
    }
    VkDescriptorSet sets[4];
    SDL_memcpy(sets, bindings->sets, sizeof(sets));
    cb->renderer->vkCmdBindDescriptorSets(cb->commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline->resourceLayout->pipelineLayout, 0, 4, sets, 2, bindings->offsets);
    cb->renderer->vkCmdDrawIndexed(cb->commandBuffer, count, 1, first, 0, 0);
    /* SDL still tracks the last ordinary draw. Force it to restore its own
     * descriptor sets even if the next draw uses the same pipeline and data. */
    cb->needNewVertexUniformOffsets = true;
    return true;
}
