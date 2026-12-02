#pragma once

#include "client/network_client.hpp"
#include "core/timer.hpp"
#include "editor/scene_editor.hpp"
#include "platform/input.hpp"
#include "platform/window.hpp"
#include "renderer/camera_controller.hpp"
#include "renderer/render_settings.hpp"
#include "renderer/renderer.hpp"
#include "sim/frame_pacing.hpp"
#include "sim/simulation.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>

namespace db
{
struct ClientRuntimeOptions
{
    renderer::PresentModeChoice present_mode{renderer::PresentModeChoice::Fifo};
    std::uint32_t unfocused_fps{30};
    bool validation{true};
};

struct NetworkConnectionOptions
{
    std::string host;
    std::uint16_t port{0};
    std::string player_name{"Player"};
    std::uint32_t simulated_latency_ms{0};
    std::uint8_t simulated_loss_percent{0};
};

class Application
{
  public:
    bool init(std::optional<NetworkConnectionOptions> network = std::nullopt,
              ClientRuntimeOptions options = {});
    void run();
    void shutdown() noexcept;

    [[nodiscard]] const platform::Input& input() const noexcept;

  private:
    void update();
    void render(double alpha, double frame_delta, double fps);
    void pump_network();

    platform::Window window_;
    renderer::Renderer renderer_;
    renderer::CameraController camera_controller_;
    platform::Input input_;
    core::Timer timer_;
    sim::Simulation simulation_;
    editor::SceneEditor editor_;
    std::unique_ptr<game::network::NetworkClient> network_client_;
    renderer::FrameSettings frame_settings_{};
    std::unordered_set<std::string> logged_asset_errors_;
    double accumulator_{0.0};
    ClientRuntimeOptions options_{};
    std::uint64_t dropped_ticks_{0};
    std::uint32_t last_ticks_per_frame_{0};
    double last_update_time_ms_{0.0};
    bool focused_{true};
    bool occluded_{false};
    bool running_{false};
    bool initialized_{false};
    bool shutdown_{false};
    bool logged_network_error_{false};
};
} // namespace db
