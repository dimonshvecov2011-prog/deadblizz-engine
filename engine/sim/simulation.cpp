#include "sim/simulation.hpp"

namespace db::sim
{
void Simulation::reset() noexcept
{
    tick_count_ = 0;
}

void Simulation::fixed_update(double delta_time) noexcept
{
    static_cast<void>(delta_time);
    ++tick_count_;
}

std::uint64_t Simulation::tick_count() const noexcept
{
    return tick_count_;
}
} // namespace db::sim
