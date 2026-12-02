#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace db::sim
{
struct FixedTickBatch
{
    std::uint32_t ticks{0};
    std::uint64_t dropped_ticks{0};
    double interpolation_alpha{0.0};
};

// Accumulate wall time, run at most max_ticks fixed updates, and discard all
// remaining whole/fractional backlog when the budget is exceeded. This avoids
// the spiral of death after a long Present stall or debugger pause.
[[nodiscard]] inline FixedTickBatch consume_fixed_tick_budget(double frame_delta,
                                                              double fixed_delta,
                                                              double& accumulator,
                                                              std::uint32_t max_ticks) noexcept
{
    if (!std::isfinite(frame_delta) || frame_delta < 0.0 || !std::isfinite(fixed_delta) ||
        fixed_delta <= 0.0 || !std::isfinite(accumulator) || accumulator < 0.0 || max_ticks == 0)
    {
        accumulator = 0.0;
        return {};
    }

    accumulator += frame_delta;
    const double whole_ticks = std::floor(accumulator / fixed_delta);
    if (!std::isfinite(whole_ticks) || whole_ticks < 0.0)
    {
        accumulator = 0.0;
        return {};
    }

    const auto available_ticks = whole_ticks >= static_cast<double>(UINT64_MAX)
                                     ? UINT64_MAX
                                     : static_cast<std::uint64_t>(whole_ticks);
    const auto executed_ticks = std::min<std::uint64_t>(available_ticks, max_ticks);
    FixedTickBatch result{};
    result.ticks = static_cast<std::uint32_t>(executed_ticks);
    if (available_ticks > max_ticks)
    {
        result.dropped_ticks = available_ticks - max_ticks;
        accumulator = 0.0;
        result.interpolation_alpha = 0.0;
        return result;
    }

    accumulator -= static_cast<double>(executed_ticks) * fixed_delta;
    if (accumulator < 0.0)
    {
        accumulator = 0.0;
    }
    result.interpolation_alpha = std::clamp(accumulator / fixed_delta, 0.0, 1.0);
    return result;
}
} // namespace db::sim
