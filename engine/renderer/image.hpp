#pragma once

#include <volk.h>

#ifndef VMA_STATIC_VULKAN_FUNCTIONS
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#endif
#ifndef VMA_DYNAMIC_VULKAN_FUNCTIONS
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#endif
#include <vk_mem_alloc.h>

#include <cstdint>

namespace db::renderer
{
class VulkanContext;

class Image final
{
  public:
    Image() = default;
    ~Image();

    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    Image(Image&& other) noexcept;
    Image& operator=(Image&& other) noexcept;

    // Legacy image-only creation. Use the VulkanContext overload to create an image view too.
    bool create(VmaAllocator allocator,
                const VkImageCreateInfo& image_info,
                const VmaAllocationCreateInfo& allocation_info);
    bool create(VulkanContext& context,
                const VkImageCreateInfo& image_info,
                const VmaAllocationCreateInfo& allocation_info,
                VkImageAspectFlags aspect_flags);
    void destroy() noexcept;

    [[nodiscard]] VkImage handle() const noexcept;
    [[nodiscard]] VkImageView view() const noexcept;
    [[nodiscard]] VmaAllocation allocation() const noexcept;
    [[nodiscard]] VmaAllocator allocator() const noexcept;
    [[nodiscard]] VkDevice device() const noexcept;
    [[nodiscard]] VkFormat format() const noexcept;
    [[nodiscard]] std::uint32_t mip_levels() const noexcept;
    [[nodiscard]] VkExtent3D extent() const noexcept;
    [[nodiscard]] VkImageUsageFlags usage() const noexcept;

  private:
    VkDevice device_{VK_NULL_HANDLE};
    VmaAllocator allocator_{VK_NULL_HANDLE};
    VkImage image_{VK_NULL_HANDLE};
    VkImageView view_{VK_NULL_HANDLE};
    VmaAllocation allocation_{VK_NULL_HANDLE};
    VkFormat format_{VK_FORMAT_UNDEFINED};
    std::uint32_t mip_levels_{0};
    VkExtent3D extent_{};
    VkImageUsageFlags usage_{0};
};
} // namespace db::renderer
