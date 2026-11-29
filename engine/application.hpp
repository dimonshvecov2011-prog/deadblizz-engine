#pragma once

#include "core/timer.hpp"
#include "platform/input.hpp"
#include "platform/window.hpp"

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
    void render();

    platform::Window window_;
    platform::Input input_;
    core::Timer timer_;
    bool running_{false};
    bool initialized_{false};
    bool shutdown_{false};
};
} // namespace db
