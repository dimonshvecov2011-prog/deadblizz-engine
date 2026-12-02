#include "renderer/swapchain.hpp"

#include "core/logger.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <vector>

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

const char* present_mode_name(VkPresentModeKHR mode)
{
    switch (mode)
    {
    case VK_PRESENT_MODE_FIFO_KHR:
        return "FIFO";
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return "MAILBOX";
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return "IMMEDIATE";
    default:
        return "OTHER";
    }
}

const char* format_name(VkFormat format)
{
    switch (format)
    {
    case VK_FORMAT_B8G8R8A8_SRGB:
        return "B8G8R8A8_SRGB";
    case VK_FORMAT_R8G8B8A8_SRGB:
        return "R8G8B8A8_SRGB";
    case VK_FORMAT_B8G8R8A8_UNORM:
        return "B8G8R8A8_UNORM";
    case VK_FORMAT_R8G8B8A8_UNORM:
        return "R8G8B8A8_UNORM";
    default:
        return "other";
    }
}
} // namespace

Swapchain::~Swapchain()
{
    destroy();
}

bool Swapchain::recreate(VulkanContext& context,
                         SDL_Window* window,
                         PresentModeChoice requested_mode)
{
    destroy();
    device_ = context.device();

    int pixel_width = 0;
    int pixel_height = 0;
    if (!SDL_GetWindowSizeInPixels(window, &pixel_width, &pixel_height))
    {
        SPDLOG_ERROR("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }
    if (pixel_width <= 0 || pixel_height <= 0)
    {
        return false;
    }

    VkSurfaceCapabilitiesKHR capabilities{};
    if (!check_vk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
                      context.physical_device(), context.surface(), &capabilities),
                  "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
    {
        return false;
    }

    std::uint32_t format_count = 0;
    if (!check_vk(vkGetPhysicalDeviceSurfaceFormatsKHR(
                      context.physical_device(), context.surface(), &format_count, nullptr),
                  "vkGetPhysicalDeviceSurfaceFormatsKHR") ||
        format_count == 0)
    {
        SPDLOG_ERROR("The Vulkan surface reports no supported formats");
        return false;
    }
    std::vector<VkSurfaceFormatKHR> formats(format_count);
    if (!check_vk(vkGetPhysicalDeviceSurfaceFormatsKHR(
                      context.physical_device(), context.surface(), &format_count, formats.data()),
                  "vkGetPhysicalDeviceSurfaceFormatsKHR"))
    {
        return false;
    }

    VkSurfaceFormatKHR surface_format{};
    if (formats.size() == 1 && formats.front().format == VK_FORMAT_UNDEFINED)
    {
        surface_format = {VK_FORMAT_B8G8R8A8_SRGB, formats.front().colorSpace};
    }
    else
    {
        const auto preferred_format =
            std::find_if(formats.begin(),
                         formats.end(),
                         [](const auto& format)
                         {
                             return format.format == VK_FORMAT_B8G8R8A8_SRGB &&
                                    format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
                         });
        surface_format = preferred_format != formats.end() ? *preferred_format : formats.front();
    }

    std::uint32_t present_mode_count = 0;
    if (!check_vk(vkGetPhysicalDeviceSurfacePresentModesKHR(
                      context.physical_device(), context.surface(), &present_mode_count, nullptr),
                  "vkGetPhysicalDeviceSurfacePresentModesKHR") ||
        present_mode_count == 0)
    {
        SPDLOG_ERROR("The Vulkan surface reports no presentation modes");
        return false;
    }
    std::vector<VkPresentModeKHR> present_modes(present_mode_count);
    if (!check_vk(vkGetPhysicalDeviceSurfacePresentModesKHR(context.physical_device(),
                                                            context.surface(),
                                                            &present_mode_count,
                                                            present_modes.data()),
                  "vkGetPhysicalDeviceSurfacePresentModesKHR"))
    {
        return false;
    }
    if (std::find(present_modes.begin(), present_modes.end(), VK_PRESENT_MODE_FIFO_KHR) ==
        present_modes.end())
    {
        SPDLOG_ERROR("The Vulkan surface does not support the required FIFO present mode");
        return false;
    }

    if (capabilities.currentExtent.width != std::numeric_limits<std::uint32_t>::max())
    {
        extent_ = capabilities.currentExtent;
    }
    else
    {
        extent_.width = std::clamp(static_cast<std::uint32_t>(pixel_width),
                                   capabilities.minImageExtent.width,
                                   capabilities.maxImageExtent.width);
        extent_.height = std::clamp(static_cast<std::uint32_t>(pixel_height),
                                    capabilities.minImageExtent.height,
                                    capabilities.maxImageExtent.height);
    }
    if (extent_.width == 0 || extent_.height == 0)
    {
        return false;
    }

    std::uint32_t image_count = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && image_count > capabilities.maxImageCount)
    {
        image_count = capabilities.maxImageCount;
    }

    std::array<std::uint32_t, 2> queue_families{context.graphics_queue_family(),
                                                context.present_queue_family()};
    VkSwapchainCreateInfoKHR create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    create_info.surface = context.surface();
    create_info.minImageCount = image_count;
    create_info.imageFormat = surface_format.format;
    create_info.imageColorSpace = surface_format.colorSpace;
    create_info.imageExtent = extent_;
    create_info.imageArrayLayers = 1;
    create_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (queue_families[0] != queue_families[1])
    {
        create_info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        create_info.queueFamilyIndexCount = static_cast<std::uint32_t>(queue_families.size());
        create_info.pQueueFamilyIndices = queue_families.data();
    }
    else
    {
        create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    create_info.preTransform = capabilities.currentTransform;
    if ((capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0)
    {
        create_info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    }
    else
    {
        constexpr std::array composite_alpha_modes{VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                                   VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
                                                   VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR};
        const auto supported =
            std::find_if(composite_alpha_modes.begin(),
                         composite_alpha_modes.end(),
                         [&capabilities](auto mode)
                         { return (capabilities.supportedCompositeAlpha & mode) != 0; });
        create_info.compositeAlpha = supported != composite_alpha_modes.end()
                                         ? *supported
                                         : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    }
    const PresentModeSelection selection = select_present_mode(requested_mode, present_modes);
    if (!selection.requested_mode_supported)
    {
        SPDLOG_WARN("Requested present mode {} is unsupported; falling back to FIFO",
                    present_mode_name(requested_mode));
    }
    create_info.presentMode = selection.mode;
    present_mode_ = present_mode_choice(selection.mode);
    create_info.clipped = VK_TRUE;

    if (!check_vk(vkCreateSwapchainKHR(context.device(), &create_info, nullptr, &handle_),
                  "vkCreateSwapchainKHR"))
    {
        return false;
    }
    image_format_ = surface_format.format;

    std::uint32_t actual_image_count = 0;
    if (!check_vk(vkGetSwapchainImagesKHR(context.device(), handle_, &actual_image_count, nullptr),
                  "vkGetSwapchainImagesKHR"))
    {
        destroy();
        return false;
    }
    images_.resize(actual_image_count);
    if (!check_vk(
            vkGetSwapchainImagesKHR(context.device(), handle_, &actual_image_count, images_.data()),
            "vkGetSwapchainImagesKHR"))
    {
        destroy();
        return false;
    }
    images_.resize(actual_image_count);
    image_views_.reserve(images_.size());
    for (VkImage image_handle : images_)
    {
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = image_handle;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = image_format_;
        view_info.components = {VK_COMPONENT_SWIZZLE_IDENTITY,
                                VK_COMPONENT_SWIZZLE_IDENTITY,
                                VK_COMPONENT_SWIZZLE_IDENTITY,
                                VK_COMPONENT_SWIZZLE_IDENTITY};
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.baseMipLevel = 0;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.baseArrayLayer = 0;
        view_info.subresourceRange.layerCount = 1;

        VkImageView view = VK_NULL_HANDLE;
        if (!check_vk(vkCreateImageView(context.device(), &view_info, nullptr, &view),
                      "vkCreateImageView"))
        {
            destroy();
            return false;
        }
        image_views_.push_back(view);
    }

    SPDLOG_INFO("Swapchain: {}x{}, format {}, present mode {}",
                extent_.width,
                extent_.height,
                format_name(image_format_),
                present_mode_name(selection.mode));
    return true;
}

void Swapchain::destroy() noexcept
{
    if (device_ != VK_NULL_HANDLE)
    {
        for (VkImageView view : image_views_)
        {
            if (view != VK_NULL_HANDLE)
            {
                vkDestroyImageView(device_, view, nullptr);
            }
        }
        if (handle_ != VK_NULL_HANDLE)
        {
            vkDestroySwapchainKHR(device_, handle_, nullptr);
        }
    }
    image_views_.clear();
    images_.clear();
    handle_ = VK_NULL_HANDLE;
    image_format_ = VK_FORMAT_UNDEFINED;
    present_mode_ = PresentModeChoice::Fifo;
    extent_ = {};
}

VkSwapchainKHR Swapchain::handle() const noexcept
{
    return handle_;
}

VkFormat Swapchain::image_format() const noexcept
{
    return image_format_;
}

VkExtent2D Swapchain::extent() const noexcept
{
    return extent_;
}

PresentModeChoice Swapchain::present_mode() const noexcept
{
    return present_mode_;
}

std::size_t Swapchain::image_count() const noexcept
{
    return images_.size();
}

VkImage Swapchain::image(std::size_t index) const noexcept
{
    return index < images_.size() ? images_[index] : VK_NULL_HANDLE;
}

VkImageView Swapchain::image_view(std::size_t index) const noexcept
{
    return index < image_views_.size() ? image_views_[index] : VK_NULL_HANDLE;
}
} // namespace db::renderer
