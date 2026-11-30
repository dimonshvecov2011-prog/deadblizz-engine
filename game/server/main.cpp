#include "core/logger.hpp"
#include "shared/game_rules.hpp"
#include "sim/simulation.hpp"
#include "sim/tick_rate.hpp"

#include <chrono>
#include <csignal>
#include <thread>

namespace
{
volatile std::sig_atomic_t g_running = 1;

void request_shutdown(int signal_number)
{
    static_cast<void>(signal_number);
    g_running = 0;
}
} // namespace

int main()
{
    db::core::initialize_logger();
    std::signal(SIGINT, request_shutdown);
    std::signal(SIGTERM, request_shutdown);

    SPDLOG_INFO("{} dedicated server started ({} Hz)", db::game::GAME_TITLE, db::sim::TICK_RATE);

    db::sim::Simulation simulation;
    using Clock = std::chrono::steady_clock;
    const auto tick_interval = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>{db::sim::FIXED_DELTA_TIME});
    constexpr unsigned int max_catch_up_ticks = 5;
    auto next_tick = Clock::now() + tick_interval;

    while (g_running != 0)
    {
        auto now = Clock::now();
        if (now < next_tick)
        {
            std::this_thread::sleep_until(next_tick);
            continue;
        }

        unsigned int ticks_this_iteration = 0;
        while (g_running != 0 && now >= next_tick && ticks_this_iteration < max_catch_up_ticks)
        {
            simulation.tick();
            ++ticks_this_iteration;
            next_tick += tick_interval;

            if (simulation.tick_count() % db::sim::TICK_RATE == 0)
            {
                SPDLOG_INFO("tick {}, {} Hz, entities {}, active chunks {}", simulation.tick_count(),
                            db::sim::TICK_RATE, simulation.world().entity_count(), simulation.chunks().active_count());
            }

            now = Clock::now();
        }

        if (g_running != 0 && now >= next_tick)
        {
            SPDLOG_WARN("Server tick backlog exceeded {} catch-up ticks; dropping accumulated time",
                        max_catch_up_ticks);
            next_tick = Clock::now() + tick_interval;
        }
    }

    SPDLOG_INFO("Dedicated server stopped after {} ticks", simulation.tick_count());
    return 0;
}
