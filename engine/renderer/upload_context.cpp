#include "renderer/upload_context.hpp"

#include "core/logger.hpp"
#include "renderer/image.hpp"

#include <cstring>
#include <limits>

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
    if (context.physical_device() == VK_NULL_HANDLE || context.device() == VK_NULL_HANDLE ||
        context.graphics_queue() == VK_NULL_HANDLE || context.allocator() == VK_NULL_HANDLE)
    {
        SPDLOG_ERROR("Cannot initialize uploads without a device, graphics queue, and allocator");
        return false;
    }

    physical_device_ = context.physical_device();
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
    physical_device_ = VK_NULL_HANDLE;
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

bool UploadContext::upload_image(Image& destination,
                                 const void* rgba_data,
                                 VkDeviceSize byte_size,
                                 VkExtent2D extent,
                                 std::uint32_t mip_levels)
{
    if (device_ == VK_NULL_HANDLE || physical_device_ == VK_NULL_HANDLE ||
        queue_ == VK_NULL_HANDLE || command_buffer_ == VK_NULL_HANDLE || fence_ == VK_NULL_HANDLE ||
        allocator_ == VK_NULL_HANDLE || rgba_data == nullptr || byte_size == 0 ||
        extent.width == 0 || extent.height == 0 || mip_levels == 0 ||
        extent.width > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) ||
        extent.height > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
    {
        SPDLOG_ERROR("Cannot upload an image with invalid data, extent, mip levels, or context");
        return false;
    }
    if (destination.handle() == VK_NULL_HANDLE || destination.view() == VK_NULL_HANDLE ||
        destination.allocator() != allocator_ || destination.device() != device_ ||
        destination.format() == VK_FORMAT_UNDEFINED || destination.extent().width != extent.width ||
        destination.extent().height != extent.height || destination.extent().depth != 1 ||
        mip_levels != destination.mip_levels() ||
        (destination.usage() & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0 ||
        (destination.usage() & VK_IMAGE_USAGE_SAMPLED_BIT) == 0)
    {
        SPDLOG_ERROR("Image upload destination is invalid, incompatible, or lacks required usage");
        return false;
    }
    if (destination.format() != VK_FORMAT_R8G8B8A8_UNORM &&
        destination.format() != VK_FORMAT_R8G8B8A8_SRGB)
    {
        SPDLOG_ERROR("RGBA image upload currently supports only R8G8B8A8_UNORM and _SRGB formats");
        return false;
    }
    if (extent.width > std::numeric_limits<VkDeviceSize>::max() / extent.height / 4)
    {
        SPDLOG_ERROR("RGBA image extent overflows the byte-size calculation");
        return false;
    }
    const VkDeviceSize required_byte_size =
        static_cast<VkDeviceSize>(extent.width) * extent.height * 4;
    if (byte_size < required_byte_size || byte_size > std::numeric_limits<std::size_t>::max())
    {
        SPDLOG_ERROR(
            "RGBA image byte size {} is too small or exceeds host addressable size (need {})",
            byte_size,
            required_byte_size);
        return false;
    }

    std::uint32_t maximum_mip_levels = 1;
    for (std::uint32_t dimension = extent.width > extent.height ? extent.width : extent.height;
         dimension > 1;
         dimension >>= 1)
    {
        ++maximum_mip_levels;
    }
    if (mip_levels > maximum_mip_levels)
    {
        SPDLOG_ERROR("Requested {} mip levels exceed the maximum {} for extent {}x{}",
                     mip_levels,
                     maximum_mip_levels,
                     extent.width,
                     extent.height);
        return false;
    }
    if (mip_levels > 1 && (destination.usage() & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) == 0)
    {
        SPDLOG_ERROR("Mip generation requires the destination image to have TRANSFER_SRC usage");
        return false;
    }
    if (mip_levels > 1)
    {
        VkFormatProperties format_properties{};
        vkGetPhysicalDeviceFormatProperties(
            physical_device_, destination.format(), &format_properties);
        constexpr VkFormatFeatureFlags required_features =
            VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((format_properties.optimalTilingFeatures & required_features) != required_features)
        {
            SPDLOG_ERROR("Image format {} lacks optimal-tiling blit source/destination or "
                         "linear-filter support",
                         static_cast<int>(destination.format()));
            return false;
        }
    }

    VkBufferCreateInfo staging_info{};
    staging_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    staging_info.size = byte_size;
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
    if (!check_vk(vmaMapMemory(allocator_, staging.allocation(), &mapped),
                  "vmaMapMemory(image staging)"))
    {
        return false;
    }
    std::memcpy(mapped, rgba_data, static_cast<std::size_t>(byte_size));
    const VkResult flush_result =
        vmaFlushAllocation(allocator_, staging.allocation(), 0, byte_size);
    vmaUnmapMemory(allocator_, staging.allocation());
    if (!check_vk(flush_result, "vmaFlushAllocation(image staging)"))
    {
        return false;
    }

    const VkImage image = destination.handle();
    const VkBuffer staging_buffer = staging.handle();
    const bool uploaded = immediate_submit(
        [image, staging_buffer, extent, mip_levels](VkCommandBuffer command_buffer)
        {
            VkImageMemoryBarrier2 to_transfer{};
            to_transfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            to_transfer.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
            to_transfer.srcAccessMask = VK_ACCESS_2_NONE;
            to_transfer.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            to_transfer.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            to_transfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_transfer.image = image;
            to_transfer.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            to_transfer.subresourceRange.baseMipLevel = 0;
            to_transfer.subresourceRange.levelCount = mip_levels;
            to_transfer.subresourceRange.baseArrayLayer = 0;
            to_transfer.subresourceRange.layerCount = 1;
            VkDependencyInfo initial_dependency{};
            initial_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            initial_dependency.imageMemoryBarrierCount = 1;
            initial_dependency.pImageMemoryBarriers = &to_transfer;
            vkCmdPipelineBarrier2(command_buffer, &initial_dependency);

            VkBufferImageCopy copy{};
            copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copy.imageSubresource.mipLevel = 0;
            copy.imageSubresource.baseArrayLayer = 0;
            copy.imageSubresource.layerCount = 1;
            copy.imageExtent = {extent.width, extent.height, 1};
            vkCmdCopyBufferToImage(command_buffer,
                                   staging_buffer,
                                   image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   1,
                                   &copy);

            VkExtent2D source_extent = extent;
            for (std::uint32_t mip = 1; mip < mip_levels; ++mip)
            {
                VkImageMemoryBarrier2 to_source{};
                to_source.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
                to_source.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
                to_source.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
                to_source.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
                to_source.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
                to_source.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                to_source.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                to_source.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                to_source.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                to_source.image = image;
                to_source.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                to_source.subresourceRange.baseMipLevel = mip - 1;
                to_source.subresourceRange.levelCount = 1;
                to_source.subresourceRange.baseArrayLayer = 0;
                to_source.subresourceRange.layerCount = 1;
                VkDependencyInfo source_dependency{};
                source_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
                source_dependency.imageMemoryBarrierCount = 1;
                source_dependency.pImageMemoryBarriers = &to_source;
                vkCmdPipelineBarrier2(command_buffer, &source_dependency);

                const VkExtent2D destination_extent{
                    source_extent.width > 1 ? source_extent.width / 2 : 1,
                    source_extent.height > 1 ? source_extent.height / 2 : 1};
                VkImageBlit blit{};
                blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                blit.srcSubresource.mipLevel = mip - 1;
                blit.srcSubresource.layerCount = 1;
                blit.srcOffsets[1] = {static_cast<std::int32_t>(source_extent.width),
                                      static_cast<std::int32_t>(source_extent.height),
                                      1};
                blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                blit.dstSubresource.mipLevel = mip;
                blit.dstSubresource.layerCount = 1;
                blit.dstOffsets[1] = {static_cast<std::int32_t>(destination_extent.width),
                                      static_cast<std::int32_t>(destination_extent.height),
                                      1};
                vkCmdBlitImage(command_buffer,
                               image,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               1,
                               &blit,
                               VK_FILTER_LINEAR);

                VkImageMemoryBarrier2 to_shader{};
                to_shader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
                to_shader.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
                to_shader.srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
                to_shader.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                to_shader.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
                to_shader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                to_shader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                to_shader.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                to_shader.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                to_shader.image = image;
                to_shader.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                to_shader.subresourceRange.baseMipLevel = mip - 1;
                to_shader.subresourceRange.levelCount = 1;
                to_shader.subresourceRange.baseArrayLayer = 0;
                to_shader.subresourceRange.layerCount = 1;
                VkDependencyInfo shader_dependency{};
                shader_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
                shader_dependency.imageMemoryBarrierCount = 1;
                shader_dependency.pImageMemoryBarriers = &to_shader;
                vkCmdPipelineBarrier2(command_buffer, &shader_dependency);
                source_extent = destination_extent;
            }

            VkImageMemoryBarrier2 final_to_shader{};
            final_to_shader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            final_to_shader.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            final_to_shader.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            final_to_shader.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            final_to_shader.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
            final_to_shader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            final_to_shader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            final_to_shader.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            final_to_shader.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            final_to_shader.image = image;
            final_to_shader.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            final_to_shader.subresourceRange.baseMipLevel = mip_levels - 1;
            final_to_shader.subresourceRange.levelCount = 1;
            final_to_shader.subresourceRange.baseArrayLayer = 0;
            final_to_shader.subresourceRange.layerCount = 1;
            VkDependencyInfo final_dependency{};
            final_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            final_dependency.imageMemoryBarrierCount = 1;
            final_dependency.pImageMemoryBarriers = &final_to_shader;
            vkCmdPipelineBarrier2(command_buffer, &final_dependency);
        });
    return uploaded;
}
} // namespace db::renderer
