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
class Image final
{
  public:
    Image() = default;
    ~Image();

    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    Image(Image&& other) noexcept;
    Image& operator=(Image&& other) noexcept;

    bool create(VmaAllocator allocator,
                const VkImageCreateInfo& image_info,
                const VmaAllocationCreateInfo& allocation_info);
    void destroy() noexcept;

    [[nodiscard]] VkImage handle() const noexcept;
    [[nodiscard]] VmaAllocation allocation() const noexcept;
    [[nodiscard]] VmaAllocator allocator() const noexcept;

  private:
    VmaAllocator allocator_{VK_NULL_HANDLE};
    VkImage image_{VK_NULL_HANDLE};
    VmaAllocation allocation_{VK_NULL_HANDLE};
};
} // namespace db::renderer
