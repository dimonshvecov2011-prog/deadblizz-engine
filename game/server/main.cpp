#include "core/build_info.hpp"
#include "core/logger.hpp"
#include "net/lossy_transport.hpp"
#include "net/transport.hpp"
#include "server/network_server.hpp"
#include "shared/game_rules.hpp"
#include "sim/scene.hpp"
#include "sim/simulation.hpp"
#include "sim/tick_rate.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace
{
volatile std::sig_atomic_t g_running = 1;

void request_shutdown(int signal_number)
{
    static_cast<void>(signal_number);
    g_running = 0;
}

void print_usage(const char* executable)
{
    SPDLOG_INFO("Usage: {} [--scene <path>] [--validate-only] [--port <n>] "
                "[--max-players <n>] [--sim-latency-ms <n>] [--sim-loss-percent <n>]",
                executable);
}

bool parse_unsigned(const char* value, std::uint32_t& result)
{
    if (value == nullptr || *value == '\0')
    {
        return false;
    }
    const char* end = value;
    while (*end != '\0')
    {
        ++end;
    }
    const auto parsed = std::from_chars(value, end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

int run_network_server(db::sim::Simulation& simulation,
                       std::uint16_t port,
                       std::size_t max_players,
                       std::uint32_t simulated_latency_ms,
                       std::uint32_t simulated_loss_percent,
                       const std::string& scene_name)
{
    using Clock = std::chrono::steady_clock;
    std::unique_ptr<db::net::ITransport> transport = std::make_unique<db::net::EnetTransport>();
    if (simulated_latency_ms != 0 || simulated_loss_percent != 0)
    {
        const auto started = Clock::now();
        db::net::LossyTransportConfig conditions;
        conditions.loss_percent = static_cast<std::uint8_t>(simulated_loss_percent);
        conditions.min_delay_ms = simulated_latency_ms / 2U;
        conditions.max_delay_ms = conditions.min_delay_ms;
        conditions.now_ms = [started]
        {
            return static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started)
                    .count());
        };
        transport =
            std::make_unique<db::net::LossyTransport>(std::move(transport), std::move(conditions));
    }

    db::game::server::NetworkServer server(
        simulation, std::move(transport), scene_name, max_players);
    if (!server.start(port))
    {
        SPDLOG_ERROR("Could not listen on UDP port {}", port);
        return 1;
    }
    SPDLOG_INFO(
        "Authoritative ENet server listening on UDP {} for up to {} players", port, max_players);

    const auto tick_interval = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>{db::sim::FIXED_DELTA_TIME});
    constexpr unsigned int max_catch_up_ticks = 5;
    auto next_tick = Clock::now() + tick_interval;
    auto next_log = Clock::now() + std::chrono::seconds(1);
    while (g_running != 0)
    {
        const auto now = Clock::now();
        const auto now_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        server.pump(now_ms);

        if (now < next_tick)
        {
            server.flush();
            std::this_thread::sleep_until(std::min(next_tick, now + std::chrono::milliseconds(2)));
            continue;
        }

        unsigned int ticks_this_iteration = 0;
        auto tick_now = now;
        while (g_running != 0 && tick_now >= next_tick && ticks_this_iteration < max_catch_up_ticks)
        {
            if (!server.fixed_tick())
            {
                SPDLOG_ERROR("Authoritative simulation rejected tick {}", simulation.tick_count());
                return 1;
            }
            ++ticks_this_iteration;
            next_tick += tick_interval;
            tick_now = Clock::now();
        }
        if (g_running != 0 && tick_now >= next_tick)
        {
            SPDLOG_WARN("Server tick backlog exceeded {} catch-up ticks; dropping accumulated time",
                        max_catch_up_ticks);
            next_tick = Clock::now() + tick_interval;
        }
        server.flush();

        if (Clock::now() >= next_log)
        {
            SPDLOG_INFO(
                "tick {}, players {}/{}, peers {}, snapshots {}, violations {}, timeouts {}",
                simulation.tick_count(),
                server.player_count(),
                max_players,
                server.peer_count(),
                server.snapshot_count(),
                server.violation_count(),
                server.timeout_count());
            next_log = Clock::now() + std::chrono::seconds(1);
        }
    }
    SPDLOG_INFO("Network server stopped after {} ticks", simulation.tick_count());
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    db::core::initialize_logger();
    SPDLOG_INFO("Deadblizz Engine version {}", db::core::BUILD_VERSION);
    std::filesystem::path scene_path;
    bool validate_only = false;
    std::optional<std::uint16_t> listen_port;
    std::size_t max_players = 16;
    std::uint32_t simulated_latency_ms = 0;
    std::uint32_t simulated_loss_percent = 0;
    for (int index = 1; index < argc; ++index)
    {
        const std::string argument(argv[index]);
        if (argument == "--scene")
        {
            if (index + 1 >= argc || argv[index + 1][0] == '\0')
            {
                SPDLOG_ERROR("--scene requires a file path");
                print_usage(argv[0]);
                return 2;
            }
            scene_path = argv[++index];
        }
        else if (argument == "--validate-only")
        {
            validate_only = true;
        }
        else if (argument == "--port" || argument == "--max-players" ||
                 argument == "--sim-latency-ms" || argument == "--sim-loss-percent")
        {
            if (index + 1 >= argc)
            {
                SPDLOG_ERROR("{} requires a numeric value", argument);
                print_usage(argv[0]);
                return 2;
            }
            std::uint32_t value = 0;
            if (!parse_unsigned(argv[++index], value))
            {
                SPDLOG_ERROR("{} requires an unsigned integer", argument);
                print_usage(argv[0]);
                return 2;
            }
            if (argument == "--port")
            {
                if (value == 0 || value > 65535)
                {
                    SPDLOG_ERROR("--port must be in [1, 65535]");
                    return 2;
                }
                listen_port = static_cast<std::uint16_t>(value);
            }
            else if (argument == "--max-players")
            {
                if (value == 0 || value > 16)
                {
                    SPDLOG_ERROR("--max-players must be in [1, 16]");
                    return 2;
                }
                max_players = value;
            }
            else if (argument == "--sim-latency-ms")
            {
                if (value > 10000)
                {
                    SPDLOG_ERROR("--sim-latency-ms must not exceed 10000");
                    return 2;
                }
                simulated_latency_ms = value;
            }
            else
            {
                if (value > 100)
                {
                    SPDLOG_ERROR("--sim-loss-percent must be in [0, 100]");
                    return 2;
                }
                simulated_loss_percent = value;
            }
        }
        else
        {
            SPDLOG_ERROR("Unknown server argument: {}", argument);
            print_usage(argv[0]);
            return 2;
        }
    }
    if (validate_only && scene_path.empty())
    {
        SPDLOG_ERROR("--validate-only requires --scene <path>");
        print_usage(argv[0]);
        return 2;
    }
    if (listen_port.has_value() && scene_path.empty())
    {
        SPDLOG_ERROR("--port requires --scene <path>");
        print_usage(argv[0]);
        return 2;
    }

    std::signal(SIGINT, request_shutdown);
    std::signal(SIGTERM, request_shutdown);
    SPDLOG_INFO("{} dedicated server started ({} Hz)", db::game::GAME_TITLE, db::sim::TICK_RATE);

    db::sim::Simulation simulation;
    if (!scene_path.empty())
    {
        auto loaded = db::sim::load_scene_file(scene_path);
        if (!loaded)
        {
            SPDLOG_ERROR("Could not load scene: {}", loaded.error());
            return 1;
        }
        std::string error;
        if (!simulation.replace_scene(loaded.value(), &error))
        {
            SPDLOG_ERROR("Could not apply scene {}: {}", scene_path.string(), error);
            return 1;
        }
        db::game::InputCommand bootstrap{};
        bootstrap.tick = simulation.tick_count();
        if (!simulation.tick(bootstrap))
        {
            SPDLOG_ERROR("Could not initialize physics for scene {}", scene_path.string());
            return 1;
        }
        SPDLOG_INFO("Loaded scene {}: {} entities, {} static colliders",
                    scene_path.string(),
                    simulation.world().entity_count(),
                    simulation.physics().static_body_count());
        if (validate_only)
        {
            return 0;
        }
    }

    if (listen_port.has_value())
    {
        const std::string scene_name = scene_path.filename().string();
        return run_network_server(simulation,
                                  *listen_port,
                                  max_players,
                                  simulated_latency_ms,
                                  simulated_loss_percent,
                                  scene_name);
    }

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
            db::game::InputCommand command{};
            command.tick = simulation.tick_count();
            const auto player = simulation.player_entity();
            if (simulation.world().valid(player))
            {
                const float angle = TWO_PI * static_cast<float>(simulation.tick_count()) /
                                    (static_cast<float>(db::sim::TICK_RATE) * BOT_CIRCUIT_SECONDS);
                command.move_x = std::cos(angle);
                command.move_z = std::sin(angle);
                command.aim_yaw = std::atan2(command.move_x, command.move_z);
            }
            static_cast<void>(simulation.tick(command));
            ++ticks_this_iteration;
            next_tick += tick_interval;

            if (simulation.tick_count() % db::sim::TICK_RATE == 0)
            {
                const auto logged_player = simulation.player_entity();
                if (simulation.world().valid(logged_player) &&
                    simulation.world().has<db::game::Transform>(logged_player))
                {
                    const auto& position =
                        simulation.world().get<db::game::Transform>(logged_player).position;
                    SPDLOG_INFO("tick {}, player position ({:.2f}, {:.2f}, {:.2f}), entities {}, "
                                "active chunks {}",
                                simulation.tick_count(),
                                position.x,
                                position.y,
                                position.z,
                                simulation.world().entity_count(),
                                simulation.chunks().active_count());
                }
                else
                {
                    SPDLOG_INFO("tick {}, entities {}, active chunks {}",
                                simulation.tick_count(),
                                simulation.world().entity_count(),
                                simulation.chunks().active_count());
                }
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
