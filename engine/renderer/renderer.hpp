#pragma once

#include "buffer.hpp"
#include "frame_context.hpp"
#include "image.hpp"
#include "pipeline.hpp"
#include "render_settings.hpp"
#include "swapchain.hpp"
#include "upload_context.hpp"

#include <SDL3/SDL.h>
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
    void process_event(const SDL_Event& event) noexcept;
    bool begin_frame(FrameSettings& settings);
    bool begin_frame();
    void end_frame();

    [[nodiscard]] bool is_suspended() const noexcept;

  private:
    struct GpuMesh
    {
        Buffer vertex_buffer;
        Buffer index_buffer;
        std::uint32_t index_count{0};
        std::uint32_t material_index{0};
    };
    struct FrameResources
    {
        Buffer uniform_buffer;
        void* mapped_uniform{nullptr};
    };
    bool recreate_swapchain();
    bool create_depth_images();
    bool initialize_scene();
    bool initialize_pipeline();
    bool load_scene_and_upload();
    bool create_sampler_and_descriptors();
    bool create_imgui();
    void destroy_imgui() noexcept;
    void destroy_descriptors() noexcept;
    void enter_failure_state(const char* reason) noexcept;
    bool update_uniform(FrameSettings& settings);
    void build_debug_ui(FrameSettings& settings);
    bool record_frame();

    SDL_Window* window_{nullptr};
    VulkanContext context_;
    Swapchain swapchain_;
    FrameContext frame_context_;
    Pipeline pipeline_;
    UploadContext upload_context_;
    VkSampler sampler_{VK_NULL_HANDLE};
    VkDescriptorPool descriptor_pool_{VK_NULL_HANDLE};
    VkDescriptorPool imgui_descriptor_pool_{VK_NULL_HANDLE};
    std::vector<VkDescriptorSet> descriptor_sets_;
    std::vector<FrameResources> frame_resources_;
    std::vector<GpuMesh> meshes_;
    std::vector<Image> textures_;
    std::vector<Image> depth_images_;
    std::vector<std::array<float, 4>> material_factors_;
    std::vector<std::uint32_t> material_texture_indices_;
    std::uint32_t fallback_material_index_{0};
    VkFormat swapchain_format_cache_{VK_FORMAT_UNDEFINED};
    std::uint32_t acquired_image_index_{0};
    bool imgui_sdl_initialized_{false};
    bool imgui_vulkan_initialized_{false};
    bool scene_ready_{false};
    bool initialized_{false};
    bool suspended_{false};
    bool frame_recording_{false};
    bool recreate_after_present_{false};
    bool failed_{false};
};
} // namespace db::renderer
