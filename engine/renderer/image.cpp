#include "renderer/image.hpp"

#include "core/logger.hpp"

#include <utility>

namespace db::renderer
{
Image::~Image()
{
    destroy();
}

Image::Image(Image&& other) noexcept
    : allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)),
      image_(std::exchange(other.image_, VK_NULL_HANDLE)),
      allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE))
{
}

Image& Image::operator=(Image&& other) noexcept
{
    if (this != &other)
    {
        destroy();
        allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
        image_ = std::exchange(other.image_, VK_NULL_HANDLE);
        allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
    }
    return *this;
}

bool Image::create(VmaAllocator allocator,
                   const VkImageCreateInfo& image_info,
                   const VmaAllocationCreateInfo& allocation_info)
{
    destroy();
    if (allocator == VK_NULL_HANDLE)
    {
        SPDLOG_ERROR("Cannot create an image with an invalid allocator");
        return false;
    }

    VkImage created_image = VK_NULL_HANDLE;
    VmaAllocation created_allocation = VK_NULL_HANDLE;
    const VkResult result = vmaCreateImage(
        allocator, &image_info, &allocation_info, &created_image, &created_allocation, nullptr);
    if (result != VK_SUCCESS)
    {
        SPDLOG_ERROR("vmaCreateImage failed with VkResult {}", static_cast<int>(result));
        return false;
    }
    allocator_ = allocator;
    image_ = created_image;
    allocation_ = created_allocation;
    return true;
}

void Image::destroy() noexcept
{
    if (allocator_ != VK_NULL_HANDLE && image_ != VK_NULL_HANDLE && allocation_ != VK_NULL_HANDLE)
    {
        vmaDestroyImage(allocator_, image_, allocation_);
    }
    allocator_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    allocation_ = VK_NULL_HANDLE;
}

VkImage Image::handle() const noexcept
{
    return image_;
}

VmaAllocation Image::allocation() const noexcept
{
    return allocation_;
}

VmaAllocator Image::allocator() const noexcept
{
    return allocator_;
}
} // namespace db::renderer
