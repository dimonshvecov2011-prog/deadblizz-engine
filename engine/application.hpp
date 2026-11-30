#pragma once

#include "client/gltf_test_chunk_loader.hpp"
#include "core/timer.hpp"
#include "platform/input.hpp"
#include "platform/window.hpp"
#include "renderer/camera_controller.hpp"
#include "renderer/render_settings.hpp"
#include "renderer/renderer.hpp"
#include "sim/simulation.hpp"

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
    client::GltfTestChunkLoader chunk_loader_;
    sim::Simulation simulation_;
    renderer::FrameSettings frame_settings_{};
    double accumulator_{0.0};
    bool running_{false};
    bool initialized_{false};
    bool shutdown_{false};
};
} // namespace db
