#pragma once

#include "buffer.hpp"
#include "vulkan_context.hpp"

#include <functional>

namespace db::renderer
{
class Image;

class UploadContext final
{
  public:
    UploadContext() = default;
    ~UploadContext();

    UploadContext(const UploadContext&) = delete;
    UploadContext& operator=(const UploadContext&) = delete;

    bool initialize(VulkanContext& context);
    void destroy() noexcept;
    bool immediate_submit(const std::function<void(VkCommandBuffer)>& record_commands);
    bool upload_buffer(Buffer& destination,
                       const void* data,
                       VkDeviceSize size,
                       VkBufferUsageFlags destination_usage);
    bool upload_image(Image& destination,
                      const void* rgba_data,
                      VkDeviceSize byte_size,
                      VkExtent2D extent,
                      std::uint32_t mip_levels);

  private:
    VkPhysicalDevice physical_device_{VK_NULL_HANDLE};
    VkDevice device_{VK_NULL_HANDLE};
    VkQueue queue_{VK_NULL_HANDLE};
    VmaAllocator allocator_{VK_NULL_HANDLE};
    VkCommandPool command_pool_{VK_NULL_HANDLE};
    VkCommandBuffer command_buffer_{VK_NULL_HANDLE};
    VkFence fence_{VK_NULL_HANDLE};
    bool submitted_{false};
};
} // namespace db::renderer
