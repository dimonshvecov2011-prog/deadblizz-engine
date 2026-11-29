#pragma once

#include <volk.h>

#ifndef VMA_STATIC_VULKAN_FUNCTIONS
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#endif
#ifndef VMA_DYNAMIC_VULKAN_FUNCTIONS
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#endif
#include <vk_mem_alloc.h>

namespace db::renderer
{
class Buffer final
{
  public:
    Buffer() = default;
    ~Buffer();

    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    Buffer(Buffer&& other) noexcept;
    Buffer& operator=(Buffer&& other) noexcept;

    bool create(VmaAllocator allocator,
                const VkBufferCreateInfo& buffer_info,
                const VmaAllocationCreateInfo& allocation_info);
    void destroy() noexcept;

    [[nodiscard]] VkBuffer handle() const noexcept;
    [[nodiscard]] VmaAllocation allocation() const noexcept;
    [[nodiscard]] VmaAllocator allocator() const noexcept;
    [[nodiscard]] VkDeviceSize size() const noexcept;

  private:
    VmaAllocator allocator_{VK_NULL_HANDLE};
    VkBuffer buffer_{VK_NULL_HANDLE};
    VmaAllocation allocation_{VK_NULL_HANDLE};
    VkDeviceSize size_{0};
};
} // namespace db::renderer
