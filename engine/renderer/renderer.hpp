#pragma once

#include "render_settings.hpp"
#include "scene_renderer.hpp"
#include <SDL3/SDL.h>
#include <cstdint>
#include <optional>
#include <string_view>

namespace db::renderer
{
class Renderer final
{
  public:
    Renderer() = default;
    ~Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool initialize(SDL_Window* window)
    {
        return implementation_.initialize(window);
    }
    void shutdown() noexcept
    {
        implementation_.shutdown();
    }
    void process_event(const SDL_Event& event) noexcept
    {
        implementation_.process_event(event);
    }
    bool begin_frame(FrameSettings& settings)
    {
        return implementation_.begin_frame(settings);
    }
    bool begin_frame()
    {
        return implementation_.begin_frame();
    }
    void end_frame()
    {
        implementation_.end_frame();
    }
    [[nodiscard]] bool is_suspended() const noexcept
    {
        return implementation_.is_suspended();
    }
    [[nodiscard]] std::optional<std::uint32_t> resolve_mesh(
        std::string_view path, const deadblizz::assets::SceneData& scene, std::uint32_t index)
    {
        return implementation_.resolve_mesh(path, scene, index);
    }

  private:
    SceneRenderer implementation_;
};
} // namespace db::renderer
