#include "renderer/present_mode.hpp"
#include "sim/frame_pacing.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>

TEST_CASE("fixed tick budget caps catch-up and discards excess backlog")
{
    double accumulator = 0.0;
    const auto batch = db::sim::consume_fixed_tick_budget(0.2, 1.0 / 60.0, accumulator, 5);
    REQUIRE(batch.ticks == 5);
    REQUIRE(batch.dropped_ticks == 7);
    REQUIRE(accumulator == 0.0);
    REQUIRE(batch.interpolation_alpha == 0.0);
}

TEST_CASE("fixed tick accumulator preserves fractional remainder below budget")
{
    double accumulator = 0.0;
    const auto batch = db::sim::consume_fixed_tick_budget(0.025, 0.01, accumulator, 5);
    REQUIRE(batch.ticks == 2);
    REQUIRE(batch.dropped_ticks == 0);
    REQUIRE(std::abs(accumulator - 0.005) < 1.0e-9);
    REQUIRE(std::abs(batch.interpolation_alpha - 0.5) < 1.0e-9);
}

TEST_CASE("unsupported presentation mode falls back to FIFO")
{
    constexpr std::array supported{VK_PRESENT_MODE_FIFO_KHR};
    const auto selection =
        db::renderer::select_present_mode(db::renderer::PresentModeChoice::Mailbox, supported);
    REQUIRE(selection.mode == VK_PRESENT_MODE_FIFO_KHR);
    REQUIRE_FALSE(selection.requested_mode_supported);
}
