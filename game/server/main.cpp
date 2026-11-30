#include "core/logger.hpp"
#include "shared/game_rules.hpp"
#include "sim/simulation.hpp"
#include "sim/tick_rate.hpp"

#include <chrono>
#include <cmath>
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
            constexpr float TWO_PI = 6.28318530718F;
            constexpr float BOT_CIRCUIT_SECONDS = 12.0F;
            const float angle = TWO_PI * static_cast<float>(simulation.tick_count()) /
                                (static_cast<float>(db::sim::TICK_RATE) * BOT_CIRCUIT_SECONDS);
            db::game::InputCommand command{};
            command.tick = simulation.tick_count();
            command.move_x = std::cos(angle);
            command.move_z = std::sin(angle);
            command.aim_yaw = std::atan2(command.move_x, command.move_z);
            static_cast<void>(simulation.tick(command));
            ++ticks_this_iteration;
            next_tick += tick_interval;

            if (simulation.tick_count() % db::sim::TICK_RATE == 0)
            {
                const auto player = simulation.player_entity();
                const auto& position = simulation.world().get<db::game::Transform>(player).position;
                SPDLOG_INFO("tick {}, player position ({:.2f}, {:.2f}, {:.2f}), entities {}, "
                            "active chunks {}",
                            simulation.tick_count(),
                            position.x,
                            position.y,
                            position.z,
                            simulation.world().entity_count(),
                            simulation.chunks().active_count());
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
