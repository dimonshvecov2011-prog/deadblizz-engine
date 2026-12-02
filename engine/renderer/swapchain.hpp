#pragma once

#include "present_mode.hpp"
#include "vulkan_context.hpp"

#include <vector>

namespace db::renderer
{
class Swapchain final
{
  public:
    Swapchain() = default;
    ~Swapchain();

    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    bool recreate(VulkanContext& context, SDL_Window* window, PresentModeChoice requested_mode);
    void destroy() noexcept;

    [[nodiscard]] VkSwapchainKHR handle() const noexcept;
    [[nodiscard]] VkFormat image_format() const noexcept;
    [[nodiscard]] VkExtent2D extent() const noexcept;
    [[nodiscard]] PresentModeChoice present_mode() const noexcept;
    [[nodiscard]] std::size_t image_count() const noexcept;
    [[nodiscard]] VkImage image(std::size_t index) const noexcept;
    [[nodiscard]] VkImageView image_view(std::size_t index) const noexcept;

  private:
    VkDevice device_{VK_NULL_HANDLE};
    VkSwapchainKHR handle_{VK_NULL_HANDLE};
    VkFormat image_format_{VK_FORMAT_UNDEFINED};
    PresentModeChoice present_mode_{PresentModeChoice::Fifo};
    VkExtent2D extent_{};
    std::vector<VkImage> images_;
    std::vector<VkImageView> image_views_;
};
} // namespace db::renderer
