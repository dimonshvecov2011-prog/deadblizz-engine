#pragma once

#include "buffer.hpp"
#include "frame_context.hpp"
#include "image.hpp"
#include "imgui_layer.hpp"
#include "pipeline.hpp"
#include "render_settings.hpp"
#include "swapchain.hpp"
#include "upload_context.hpp"

#include <SDL3/SDL.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace deadblizz::assets
{
struct SceneData;
}

namespace db::renderer
{
class SceneRenderer final
{
  public:
    SceneRenderer() = default;
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    bool initialize(SDL_Window* window,
                    PresentModeChoice present_mode = PresentModeChoice::Fifo,
                    bool request_validation = true);
    void set_present_mode(PresentModeChoice mode) noexcept;
    [[nodiscard]] PresentModeChoice present_mode() const noexcept;
    void shutdown() noexcept;
    void process_event(const SDL_Event& event) noexcept;
    bool begin_frame(FrameSettings& settings);
    bool begin_frame();
    void end_frame();
    [[nodiscard]] bool is_suspended() const noexcept;
    [[nodiscard]] std::optional<std::uint32_t> resolve_mesh(
        std::string_view path, const deadblizz::assets::SceneData& scene, std::uint32_t index);

  private:
    struct SceneUniform
    {
        std::array<float, 16> view_projection{};
        std::array<float, 16> light_view_projection{};
        std::array<float, 4> light_direction{};
        std::array<float, 4> light_color_ambient{};
        std::array<float, 4> camera_position{};
        std::array<float, 4> shadow_parameters{};
    };
    struct MeshPushConstants
    {
        std::array<float, 16> model{};
        std::array<float, 4> base_color_factor{};
        std::array<float, 4> material_parameters{};
    };
    static_assert(sizeof(SceneUniform) == 192);
    static_assert(sizeof(MeshPushConstants) == 96);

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
    struct SceneRegistration
    {
        std::uint32_t mesh_base{0};
        std::uint32_t mesh_count{0};
    };
    bool recreate_swapchain();
    bool create_depth_images();
    bool initialize_scene();
    bool initialize_pipeline();
    bool initialize_fallback_assets();
    bool create_sampler_and_descriptors();
    void destroy_descriptors() noexcept;
    std::array<float, 16> make_view_projection(const FrameSettings& settings,
                                               VkExtent2D extent,
                                               std::array<float, 3>& camera_position) const;
    std::array<float, 16> make_shadow_view_projection(const FrameSettings& settings,
                                                      VkExtent2D extent) const;
    bool update_uniform(FrameSettings& settings);
    bool record_frame();
    void enter_failure_state(const char* reason) noexcept;

    SDL_Window* window_{nullptr};
    VulkanContext context_;
    Swapchain swapchain_;
    FrameContext frame_context_;
    Pipeline pipeline_;
    UploadContext upload_context_;
    ImGuiLayer imgui_layer_;
    VkSampler sampler_{VK_NULL_HANDLE};
    VkSampler shadow_sampler_{VK_NULL_HANDLE};
    VkDescriptorPool descriptor_pool_{VK_NULL_HANDLE};
    std::vector<VkDescriptorSet> descriptor_sets_;
    std::vector<FrameResources> frame_resources_;
    std::vector<GpuMesh> meshes_;
    std::vector<Image> textures_;
    std::vector<RenderInstance> render_instances_;
    std::map<std::string, SceneRegistration, std::less<>> scene_registrations_;
    // Per-swapchain depth images followed by the persistent directional shadow map.
    std::vector<Image> depth_images_;
    std::vector<std::array<float, 4>> material_factors_;
    std::vector<std::array<float, 4>> material_parameters_;
    std::vector<std::uint32_t> material_texture_indices_;
    std::uint32_t fallback_material_index_{0};
    std::uint32_t acquired_image_index_{0};
    bool shadow_map_layout_initialized_{false};
    bool shadow_map_created_{false};
    bool use_render_instances_{false};
    bool scene_ready_{false};
    bool initialized_{false};
    bool suspended_{false};
    bool frame_recording_{false};
    bool recreate_after_present_{false};
    bool failed_{false};
    PresentModeChoice requested_present_mode_{PresentModeChoice::Fifo};
    PresentModeChoice applied_present_mode_request_{PresentModeChoice::Fifo};
    bool request_validation_{true};
    FrameSettings* current_settings_{nullptr};
    double last_fence_wait_ms_{0.0};
    double last_acquire_ms_{0.0};
    double last_command_record_ms_{0.0};
    double last_present_ms_{0.0};
};
} // namespace db::renderer
