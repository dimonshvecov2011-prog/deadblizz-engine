#pragma once

#include <cstdint>

namespace db::sim
{
class Simulation
{
  public:
    void reset() noexcept;
    void fixed_update(double delta_time) noexcept;

    [[nodiscard]] std::uint64_t tick_count() const noexcept;

  private:
    std::uint64_t tick_count_{0};
};
} // namespace db::sim
