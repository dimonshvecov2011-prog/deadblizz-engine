#pragma once

#include "swapchain.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace db::renderer
{
class Renderer final
{
  public:
    Renderer() = default;
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool initialize(SDL_Window* window);
    void shutdown() noexcept;
    bool begin_frame();
    void end_frame();

    [[nodiscard]] bool is_suspended() const noexcept;

  private:
    struct FrameResources
    {
        VkCommandBuffer command_buffer{VK_NULL_HANDLE};
        VkSemaphore image_available{VK_NULL_HANDLE};
        VkFence in_flight{VK_NULL_HANDLE};
    };

    bool create_command_resources();
    bool create_render_finished_semaphores();
    bool create_graphics_pipeline();
    bool recreate_swapchain();
    bool record_frame();
    void destroy_render_finished_semaphores() noexcept;
    void destroy_graphics_pipeline() noexcept;

    SDL_Window* window_{nullptr};
    VulkanContext context_;
    Swapchain swapchain_;
    VkCommandPool command_pool_{VK_NULL_HANDLE};
    VkPipelineLayout pipeline_layout_{VK_NULL_HANDLE};
    VkPipeline pipeline_{VK_NULL_HANDLE};
    VkFormat pipeline_format_{VK_FORMAT_UNDEFINED};
    std::array<FrameResources, 2> frames_{};
    std::vector<VkSemaphore> render_finished_semaphores_;
    std::vector<VkFence> images_in_flight_;
    std::size_t current_frame_{0};
    std::uint32_t acquired_image_index_{0};
    bool initialized_{false};
    bool suspended_{false};
    bool frame_recording_{false};
    bool recreate_after_present_{false};
};
} // namespace db::renderer
