#include "renderer/image.hpp"

#include "core/logger.hpp"
#include "renderer/vulkan_context.hpp"

#include <utility>

namespace db::renderer
{
Image::~Image()
{
    destroy();
}

Image::Image(Image&& other) noexcept
    : device_(std::exchange(other.device_, VK_NULL_HANDLE)),
      allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)),
      image_(std::exchange(other.image_, VK_NULL_HANDLE)),
      view_(std::exchange(other.view_, VK_NULL_HANDLE)),
      allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE)),
      format_(std::exchange(other.format_, VK_FORMAT_UNDEFINED)),
      mip_levels_(std::exchange(other.mip_levels_, 0)),
      extent_(std::exchange(other.extent_, VkExtent3D{})), usage_(std::exchange(other.usage_, 0))
{
}

Image& Image::operator=(Image&& other) noexcept
{
    if (this != &other)
    {
        destroy();
        device_ = std::exchange(other.device_, VK_NULL_HANDLE);
        allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
        image_ = std::exchange(other.image_, VK_NULL_HANDLE);
        view_ = std::exchange(other.view_, VK_NULL_HANDLE);
        allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
        format_ = std::exchange(other.format_, VK_FORMAT_UNDEFINED);
        mip_levels_ = std::exchange(other.mip_levels_, 0);
        extent_ = std::exchange(other.extent_, VkExtent3D{});
        usage_ = std::exchange(other.usage_, 0);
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
    if (image_info.imageType != VK_IMAGE_TYPE_2D || image_info.extent.width == 0 ||
        image_info.extent.height == 0 || image_info.extent.depth != 1 ||
        image_info.mipLevels == 0 || image_info.arrayLayers == 0 ||
        image_info.format == VK_FORMAT_UNDEFINED)
    {
        SPDLOG_ERROR("Cannot create an invalid 2D image (extent, mip levels, layers, or format)");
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
    format_ = image_info.format;
    mip_levels_ = image_info.mipLevels;
    extent_ = image_info.extent;
    usage_ = image_info.usage;
    return true;
}

bool Image::create(VulkanContext& context,
                   const VkImageCreateInfo& image_info,
                   const VmaAllocationCreateInfo& allocation_info,
                   VkImageAspectFlags aspect_flags)
{
    destroy();
    if (context.device() == VK_NULL_HANDLE || context.allocator() == VK_NULL_HANDLE ||
        aspect_flags == 0)
    {
        SPDLOG_ERROR("Cannot create an image view without a valid device, allocator, and aspect");
        return false;
    }
    if (!create(context.allocator(), image_info, allocation_info))
    {
        return false;
    }

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = image_;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = image_info.format;
    view_info.subresourceRange.aspectMask = aspect_flags;
    view_info.subresourceRange.baseMipLevel = 0;
    view_info.subresourceRange.levelCount = image_info.mipLevels;
    view_info.subresourceRange.baseArrayLayer = 0;
    view_info.subresourceRange.layerCount = 1;

    VkImageView created_view = VK_NULL_HANDLE;
    const VkResult result = vkCreateImageView(context.device(), &view_info, nullptr, &created_view);
    if (result != VK_SUCCESS)
    {
        SPDLOG_ERROR("vkCreateImageView failed with VkResult {}", static_cast<int>(result));
        destroy();
        return false;
    }
    device_ = context.device();
    view_ = created_view;
    return true;
}

void Image::destroy() noexcept
{
    if (device_ != VK_NULL_HANDLE && view_ != VK_NULL_HANDLE)
    {
        vkDestroyImageView(device_, view_, nullptr);
    }
    if (allocator_ != VK_NULL_HANDLE && image_ != VK_NULL_HANDLE && allocation_ != VK_NULL_HANDLE)
    {
        vmaDestroyImage(allocator_, image_, allocation_);
    }
    device_ = VK_NULL_HANDLE;
    allocator_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    view_ = VK_NULL_HANDLE;
    allocation_ = VK_NULL_HANDLE;
    format_ = VK_FORMAT_UNDEFINED;
    mip_levels_ = 0;
    extent_ = {};
    usage_ = 0;
}

VkImage Image::handle() const noexcept
{
    return image_;
}

VkImageView Image::view() const noexcept
{
    return view_;
}

VmaAllocation Image::allocation() const noexcept
{
    return allocation_;
}

VmaAllocator Image::allocator() const noexcept
{
    return allocator_;
}

VkDevice Image::device() const noexcept
{
    return device_;
}

VkFormat Image::format() const noexcept
{
    return format_;
}

std::uint32_t Image::mip_levels() const noexcept
{
    return mip_levels_;
}

VkExtent3D Image::extent() const noexcept
{
    return extent_;
}

VkImageUsageFlags Image::usage() const noexcept
{
    return usage_;
}
} // namespace db::renderer
