#include "core/timer.hpp"

#include <chrono>

namespace db::core
{
Timer::Timer() : previous_(Clock::now()) {}

void Timer::reset() noexcept
{
    previous_ = Clock::now();
}

double Timer::tick() noexcept
{
    const auto now = Clock::now();
    const std::chrono::duration<double> elapsed = now - previous_;
    previous_ = now;
    return elapsed.count();
}
} // namespace db::core
