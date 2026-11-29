#pragma once

#include "core/timer.hpp"
#include "platform/input.hpp"
#include "platform/window.hpp"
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
    void update(double delta_time);
    void render(double alpha);

    platform::Window window_;
    platform::Input input_;
    core::Timer timer_;
    sim::Simulation simulation_;
    double accumulator_{0.0};
    bool running_{false};
    bool initialized_{false};
    bool shutdown_{false};
};
} // namespace db
