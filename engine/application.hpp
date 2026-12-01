#pragma once

#include "core/timer.hpp"
#include "editor/scene_editor.hpp"
#include "platform/input.hpp"
#include "platform/window.hpp"
#include "renderer/camera_controller.hpp"
#include "renderer/render_settings.hpp"
#include "renderer/renderer.hpp"
#include "sim/simulation.hpp"

#include <string>
#include <unordered_set>

namespace db
{
class Application
{
  public:
    bool init();
    void run();
    void shutdown() noexcept;

    [[nodiscard]] const platform::Input& input() const noexcept;

  private:
    void update();
    void render(double alpha, double frame_delta, double fps);

    platform::Window window_;
    renderer::Renderer renderer_;
    renderer::CameraController camera_controller_;
    platform::Input input_;
    core::Timer timer_;
    sim::Simulation simulation_;
    editor::SceneEditor editor_;
    renderer::FrameSettings frame_settings_{};
    std::unordered_set<std::string> logged_asset_errors_;
    double accumulator_{0.0};
    bool running_{false};
    bool initialized_{false};
    bool shutdown_{false};
};
} // namespace db
