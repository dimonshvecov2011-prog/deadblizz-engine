#include "client/network_client.hpp"
#include "core/logger.hpp"
#include "net/transport.hpp"
#include "sim/simulation.hpp"
#include "sim/tick_rate.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numbers>
#include <string>
#include <thread>

namespace
{
using Clock = std::chrono::steady_clock;
constexpr auto SMOKE_DURATION = std::chrono::seconds(30);
constexpr float BOT_SPEED_SCALE = 0.3F;

bool parse_port(const std::string& text, std::uint16_t& port)
{
    try
    {
        const unsigned long value = std::stoul(text);
        if (value == 0 || value > 65535)
        {
            return false;
        }
        port = static_cast<std::uint16_t>(value);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

std::size_t remote_players(const db::sim::Simulation& simulation, std::uint32_t local_network_id)
{
    std::size_t count = 0;
    for (const auto entity : simulation.world().view<db::game::NetworkEntityId>())
    {
        if (simulation.world().get<db::game::NetworkEntityId>(entity).value != local_network_id)
        {
            ++count;
        }
    }
    return count;
}

float distance(const db::game::Vec3& left, const db::game::Vec3& right)
{
    const float x = left.x - right.x;
    const float y = left.y - right.y;
    const float z = left.z - right.z;
    return std::sqrt(x * x + y * y + z * z);
}

db::game::InputCommand scripted_command(const std::string& name, std::uint64_t tick)
{
    db::game::InputCommand command{};
    if (name == "Smoke-One")
    {
        constexpr double circle_period_seconds = 18.0;
        const double phase = 2.0 * std::numbers::pi_v<double> * static_cast<double>(tick) /
                             (static_cast<double>(db::sim::TICK_RATE) * circle_period_seconds);
        command.move_x = BOT_SPEED_SCALE * static_cast<float>(std::cos(phase));
        command.move_z = BOT_SPEED_SCALE * static_cast<float>(std::sin(phase));
    }
    else
    {
        const std::uint64_t segment = (tick / (db::sim::TICK_RATE * 3U)) % 4U;
        constexpr float directions[4][2] = {
            {1.0F, 1.0F}, {-1.0F, 1.0F}, {-1.0F, -1.0F}, {1.0F, -1.0F}};
        command.move_x = directions[segment][0] * BOT_SPEED_SCALE;
        command.move_z = directions[segment][1] * BOT_SPEED_SCALE;
    }
    constexpr double two_pi = 2.0 * std::numbers::pi_v<double>;
    double yaw =
        std::atan2(static_cast<double>(command.move_x), static_cast<double>(command.move_z));
    if (yaw < 0.0)
    {
        yaw += two_pi;
    }
    command.aim_yaw = static_cast<float>(yaw);
    if (static_cast<double>(command.aim_yaw) >= two_pi)
    {
        command.aim_yaw = 0.0F;
    }
    return command;
}
} // namespace

int main(int argc, char** argv)
{
    db::core::initialize_logger();
    if (argc != 5)
    {
        std::cerr << "Usage: deadblizz_net_bot <host> <port> <name> <scene-name>\n";
        return EXIT_FAILURE;
    }

    std::uint16_t port = 0;
    if (!parse_port(argv[2], port))
    {
        std::cerr << "Invalid port\n";
        return EXIT_FAILURE;
    }

    db::sim::Simulation simulation;
    simulation.tick();

    db::game::network::NetworkClient client(
        simulation, std::make_unique<db::net::EnetTransport>(), argv[3], argv[4]);
    if (!client.connect(argv[1], port))
    {
        std::cerr << "Could not start ENet connection\n";
        return EXIT_FAILURE;
    }

    const auto started = Clock::now();
    auto next_tick = started;
    bool saw_remote_player = false;
    while (Clock::now() - started < SMOKE_DURATION)
    {
        const auto now = Clock::now();
        const auto now_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count());
        client.pump(now_ms);
        client.update_remote_render(now_ms);
        if (!client.error().empty())
        {
            std::cerr << "Network error: " << client.error() << '\n';
            client.shutdown();
            return EXIT_FAILURE;
        }
        if (client.ready() && now >= next_tick)
        {
            auto command = scripted_command(argv[3], simulation.tick_count());
            if (!client.fixed_tick(command))
            {
                std::cerr << "Predicted simulation tick failed\n";
                client.shutdown();
                return EXIT_FAILURE;
            }
            next_tick += std::chrono::duration_cast<Clock::duration>(
                std::chrono::duration<double>{db::sim::FIXED_DELTA_TIME});
            const auto local_network_id =
                simulation.world().get<db::game::NetworkEntityId>(client.local_player()).value;
            saw_remote_player =
                saw_remote_player || remote_players(simulation, local_network_id) >= 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    float authoritative_error = std::numeric_limits<float>::infinity();
    if (client.authoritative_local_position().has_value() &&
        simulation.world().valid(client.local_player()))
    {
        authoritative_error =
            distance(simulation.world().get<db::game::Transform>(client.local_player()).position,
                     *client.authoritative_local_position());
    }
    const bool passed = client.ready() && saw_remote_player && authoritative_error < 1.0F;
    std::cout << argv[3] << ": ready=" << (client.ready() ? "yes" : "no")
              << ", remote player observed=" << (saw_remote_player ? "yes" : "no")
              << ", authoritative position error=" << authoritative_error
              << ", interest=" << client.stats().interest_count << '\n';
    client.shutdown();
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
