#pragma once

#include "frame_context.hpp"
#include "pipeline.hpp"
#include "swapchain.hpp"
#include "upload_context.hpp"

#include <cstddef>
#include <cstdint>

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
    bool recreate_swapchain();
    bool record_frame();

    SDL_Window* window_{nullptr};
    VulkanContext context_;
    Swapchain swapchain_;
    FrameContext frame_context_;
    Pipeline pipeline_;
    UploadContext upload_context_;
    std::uint32_t acquired_image_index_{0};
    bool initialized_{false};
    bool suspended_{false};
    bool frame_recording_{false};
    bool recreate_after_present_{false};
};
} // namespace db::renderer
