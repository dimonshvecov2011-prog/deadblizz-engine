#pragma once

#include "swapchain.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace db::renderer
{
class FrameContext final
{
  public:
    FrameContext() = default;
    ~FrameContext();

    FrameContext(const FrameContext&) = delete;
    FrameContext& operator=(const FrameContext&) = delete;

    bool initialize(VulkanContext& context, std::size_t frames_in_flight = 2);
    bool reset_swapchain_images(std::size_t image_count);
    void destroy() noexcept;

    [[nodiscard]] bool wait_current_frame() const;
    [[nodiscard]] VkResult acquire_next_image(VkSwapchainKHR swapchain,
                                              std::uint32_t& image_index) const;
    [[nodiscard]] bool wait_image(std::uint32_t image_index) const;
    void associate_image_with_current_frame(std::uint32_t image_index) noexcept;
    void advance_frame() noexcept;

    [[nodiscard]] VkCommandBuffer command_buffer() const noexcept;
    [[nodiscard]] VkSemaphore image_available_semaphore() const noexcept;
    [[nodiscard]] VkSemaphore render_finished_semaphore(std::uint32_t image_index) const noexcept;
    [[nodiscard]] VkFence in_flight_fence() const noexcept;
    [[nodiscard]] std::size_t current_frame_index() const noexcept;
    [[nodiscard]] std::size_t frame_count() const noexcept;

  private:
    VkDevice device_{VK_NULL_HANDLE};
    VkCommandPool command_pool_{VK_NULL_HANDLE};
    std::vector<VkCommandBuffer> command_buffers_;
    std::vector<VkSemaphore> image_available_semaphores_;
    std::vector<VkFence> in_flight_fences_;
    std::vector<VkSemaphore> render_finished_semaphores_;
    std::vector<VkFence> images_in_flight_;
    std::size_t current_frame_{0};
};
} // namespace db::renderer
