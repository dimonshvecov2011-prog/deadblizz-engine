#pragma once

#include <cstdint>

namespace db::sim
{
inline constexpr std::uint32_t TICK_RATE = 60;
inline constexpr double FIXED_DELTA_TIME = 1.0 / static_cast<double>(TICK_RATE);
} // namespace db::sim
