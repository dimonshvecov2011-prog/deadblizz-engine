#pragma once

#include "render_settings.hpp"
#include "swapchain.hpp"
#include <SDL3/SDL.h>
#include <cstddef>
#include <string>

namespace db::renderer
{
class ImGuiLayer final
{
  public:
    ImGuiLayer() = default;
    ~ImGuiLayer();
    ImGuiLayer(const ImGuiLayer&) = delete;
    ImGuiLayer& operator=(const ImGuiLayer&) = delete;

    bool initialize(SDL_Window* window, VulkanContext& context, const Swapchain& swapchain);
    bool rebuild_vulkan_backend(VulkanContext& context, const Swapchain& swapchain);
    void shutdown(VulkanContext& context) noexcept;
    void process_event(const SDL_Event& event) noexcept;
    void build_debug_ui(FrameSettings& settings,
                        const std::string& gpu_name,
                        std::size_t mesh_count,
                        std::size_t texture_count);
    void render_draw_data(VkCommandBuffer command_buffer) const;

  private:
    SDL_Window* window_{nullptr};
    VkDevice device_{VK_NULL_HANDLE};
    VkDescriptorPool descriptor_pool_{VK_NULL_HANDLE};
    VkFormat swapchain_format_{VK_FORMAT_UNDEFINED};
    std::uint32_t image_count_{0};
    bool sdl_initialized_{false};
    bool vulkan_initialized_{false};
};
} // namespace db::renderer
