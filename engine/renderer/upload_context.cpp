#include "renderer/upload_context.hpp"

#include "core/logger.hpp"

#include <cstring>

namespace db::renderer
{
namespace
{
bool check_vk(VkResult result, const char* operation)
{
    if (result == VK_SUCCESS)
    {
        return true;
    }
    SPDLOG_ERROR("{} failed with VkResult {}", operation, static_cast<int>(result));
    return false;
}
} // namespace

UploadContext::~UploadContext()
{
    destroy();
}

bool UploadContext::initialize(VulkanContext& context)
{
    destroy();
    if (context.device() == VK_NULL_HANDLE || context.graphics_queue() == VK_NULL_HANDLE ||
        context.allocator() == VK_NULL_HANDLE)
    {
        SPDLOG_ERROR("Cannot initialize uploads without a device, graphics queue, and allocator");
        return false;
    }

    device_ = context.device();
    queue_ = context.graphics_queue();
    allocator_ = context.allocator();

    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags =
        VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = context.graphics_queue_family();
    if (!check_vk(vkCreateCommandPool(device_, &pool_info, nullptr, &command_pool_),
                  "vkCreateCommandPool(upload)"))
    {
        destroy();
        return false;
    }

    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = command_pool_;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = 1;
    if (!check_vk(vkAllocateCommandBuffers(device_, &allocate_info, &command_buffer_),
                  "vkAllocateCommandBuffers(upload)"))
    {
        destroy();
        return false;
    }

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    if (!check_vk(vkCreateFence(device_, &fence_info, nullptr, &fence_), "vkCreateFence(upload)"))
    {
        destroy();
        return false;
    }
    return true;
}

void UploadContext::destroy() noexcept
{
    if (device_ != VK_NULL_HANDLE)
    {
        if (submitted_ && fence_ != VK_NULL_HANDLE)
        {
            static_cast<void>(vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX));
        }
        if (fence_ != VK_NULL_HANDLE)
        {
            vkDestroyFence(device_, fence_, nullptr);
        }
        if (command_pool_ != VK_NULL_HANDLE)
        {
            vkDestroyCommandPool(device_, command_pool_, nullptr);
        }
    }
    device_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
    allocator_ = VK_NULL_HANDLE;
    command_pool_ = VK_NULL_HANDLE;
    command_buffer_ = VK_NULL_HANDLE;
    fence_ = VK_NULL_HANDLE;
    submitted_ = false;
}

bool UploadContext::immediate_submit(const std::function<void(VkCommandBuffer)>& record_commands)
{
    if (device_ == VK_NULL_HANDLE || queue_ == VK_NULL_HANDLE ||
        command_buffer_ == VK_NULL_HANDLE || fence_ == VK_NULL_HANDLE || !record_commands)
    {
        return false;
    }
    if (submitted_ && !check_vk(vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX),
                                "vkWaitForFences(upload)"))
    {
        return false;
    }
    submitted_ = false;

    if (!check_vk(vkResetCommandBuffer(command_buffer_, 0), "vkResetCommandBuffer(upload)"))
    {
        return false;
    }
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check_vk(vkBeginCommandBuffer(command_buffer_, &begin_info),
                  "vkBeginCommandBuffer(upload)"))
    {
        return false;
    }
    record_commands(command_buffer_);
    if (!check_vk(vkEndCommandBuffer(command_buffer_), "vkEndCommandBuffer(upload)"))
    {
        return false;
    }
    if (!check_vk(vkResetFences(device_, 1, &fence_), "vkResetFences(upload)"))
    {
        return false;
    }

    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = command_buffer_;
    VkSubmitInfo2 submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &command_info;
    if (!check_vk(vkQueueSubmit2(queue_, 1, &submit_info, fence_), "vkQueueSubmit2(upload)"))
    {
        return false;
    }
    submitted_ = true;
    if (!check_vk(vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX),
                  "vkWaitForFences(upload completion)"))
    {
        return false;
    }
    submitted_ = false;
    return true;
}

bool UploadContext::upload_buffer(Buffer& destination,
                                  const void* data,
                                  VkDeviceSize size,
                                  VkBufferUsageFlags destination_usage)
{
    if (allocator_ == VK_NULL_HANDLE || data == nullptr || size == 0 || destination_usage == 0)
    {
        SPDLOG_ERROR("Cannot upload an empty buffer or use an invalid destination");
        return false;
    }

    VkBufferCreateInfo staging_info{};
    staging_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    staging_info.size = size;
    staging_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    staging_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo staging_allocation_info{};
    staging_allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
    staging_allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    staging_allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    staging_allocation_info.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    Buffer staging;
    if (!staging.create(allocator_, staging_info, staging_allocation_info))
    {
        return false;
    }

    void* mapped = nullptr;
    const VkResult map_result = vmaMapMemory(allocator_, staging.allocation(), &mapped);
    if (!check_vk(map_result, "vmaMapMemory(upload staging)"))
    {
        return false;
    }
    std::memcpy(mapped, data, static_cast<std::size_t>(size));
    const VkResult flush_result = vmaFlushAllocation(allocator_, staging.allocation(), 0, size);
    vmaUnmapMemory(allocator_, staging.allocation());
    if (!check_vk(flush_result, "vmaFlushAllocation(upload staging)"))
    {
        return false;
    }

    VkBufferCreateInfo destination_info{};
    destination_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    destination_info.size = size;
    destination_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | destination_usage;
    destination_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo destination_allocation_info{};
    destination_allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (!destination.create(allocator_, destination_info, destination_allocation_info))
    {
        return false;
    }

    const VkBuffer staging_buffer = staging.handle();
    const VkBuffer destination_buffer = destination.handle();
    const bool uploaded = immediate_submit(
        [staging_buffer, destination_buffer, size](VkCommandBuffer command_buffer)
        {
            VkBufferCopy copy{};
            copy.size = size;
            vkCmdCopyBuffer(command_buffer, staging_buffer, destination_buffer, 1, &copy);

            VkBufferMemoryBarrier2 barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = destination_buffer;
            barrier.offset = 0;
            barrier.size = size;

            VkDependencyInfo dependency{};
            dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dependency.bufferMemoryBarrierCount = 1;
            dependency.pBufferMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(command_buffer, &dependency);
        });
    if (!uploaded)
    {
        destination.destroy();
    }
    return uploaded;
}
} // namespace db::renderer
