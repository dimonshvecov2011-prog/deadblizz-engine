#pragma once

#include <chrono>

namespace db::core
{
class Timer
{
  public:
    Timer();

    void reset() noexcept;
    [[nodiscard]] double tick() noexcept;

  private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous_;
};
} // namespace db::core
