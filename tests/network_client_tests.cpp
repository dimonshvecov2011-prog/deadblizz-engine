#include "client/network_client.hpp"
#include "net/in_memory_transport.hpp"
#include "net/lossy_transport.hpp"
#include "server/network_server.hpp"
#include "sim/scene.hpp"
#include "sim/simulation.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
struct ClientSession
{
    std::unique_ptr<db::sim::Simulation> simulation;
    std::unique_ptr<db::game::network::NetworkClient> client;
};

std::unique_ptr<db::net::ITransport>
make_transport(const std::shared_ptr<db::net::InMemoryNetwork>& network,
               const std::shared_ptr<std::uint64_t>& simulated_time,
               std::uint32_t seed,
               bool impaired)
{
    std::unique_ptr<db::net::ITransport> transport =
        std::make_unique<db::net::InMemoryTransport>(network);
    if (!impaired)
    {
        return transport;
    }

    db::net::LossyTransportConfig config;
    config.seed = seed;
    config.loss_percent = 5;
    config.min_delay_ms = 50;
    config.max_delay_ms = 50;
    config.preserve_reliable_delivery = true;
    config.now_ms = [simulated_time] { return *simulated_time; };
    return std::make_unique<db::net::LossyTransport>(std::move(transport), std::move(config));
}

void initialize_simulation(db::sim::Simulation& simulation, bool load_test_scene)
{
    if (load_test_scene)
    {
        const auto scene = db::sim::load_scene_file("assets/scenes/test.dbscene");
        REQUIRE(scene);
        std::string error;
        REQUIRE(simulation.replace_scene(scene.value(), &error));
    }
    simulation.tick();
}

struct NetworkHarness
{
    std::shared_ptr<db::net::InMemoryNetwork> network =
        std::make_shared<db::net::InMemoryNetwork>();
    std::shared_ptr<std::uint64_t> simulated_time = std::make_shared<std::uint64_t>(100);
    db::sim::Simulation server_simulation;
    db::game::server::NetworkServer server;
    std::vector<std::unique_ptr<ClientSession>> clients;
    std::uint64_t now_ms{100};
    bool impaired{false};

    explicit NetworkHarness(bool use_impairment = false)
        : server(server_simulation,
                 make_transport(network, simulated_time, 1776, use_impairment),
                 "test.dbscene",
                 4,
                 1),
          impaired(use_impairment)
    {
        initialize_simulation(server_simulation, true);
        REQUIRE(server.start(46311));
    }

    void add_client(std::string name)
    {
        auto session = std::make_unique<ClientSession>();
        session->simulation = std::make_unique<db::sim::Simulation>();
        initialize_simulation(*session->simulation, false);
        const auto seed = static_cast<std::uint32_t>(2024U + clients.size());
        session->client = std::make_unique<db::game::network::NetworkClient>(
            *session->simulation,
            make_transport(network, simulated_time, seed, impaired),
            std::move(name),
            "test.dbscene");
        REQUIRE(session->client->connect("localhost", 46311));
        clients.push_back(std::move(session));
    }

    void step()
    {
        now_ms += 17;
        *simulated_time = now_ms;
        for (auto& session : clients)
        {
            session->client->pump(now_ms);
        }
        server.pump(now_ms);
        for (auto& session : clients)
        {
            session->client->pump(now_ms);
        }
        for (auto& session : clients)
        {
            if (!session->client->ready())
            {
                continue;
            }
            db::game::InputCommand command{};
            command.move_z = 0.25F;
            REQUIRE(session->client->fixed_tick(command));
        }
        server.pump(now_ms);
        REQUIRE(server.fixed_tick());
        server.flush();
        for (auto& session : clients)
        {
            session->client->pump(now_ms);
            session->client->update_remote_render(now_ms);
        }
    }
};

std::size_t network_player_count(const db::sim::Simulation& simulation)
{
    std::size_t count = 0;
    for (const auto entity : simulation.world().view<db::game::NetworkEntityId>())
    {
        static_cast<void>(entity);
        ++count;
    }
    return count;
}

std::optional<db::game::Vec3> position_for_network_id(const db::sim::Simulation& simulation,
                                                      std::uint32_t network_id)
{
    for (const auto entity :
         simulation.world().view<db::game::NetworkEntityId, db::game::Transform>())
    {
        if (simulation.world().get<db::game::NetworkEntityId>(entity).value == network_id)
        {
            return simulation.world().get<db::game::Transform>(entity).position;
        }
    }
    return std::nullopt;
}

float distance(const db::game::Vec3& left, const db::game::Vec3& right)
{
    const float x = left.x - right.x;
    const float y = left.y - right.y;
    const float z = left.z - right.z;
    return std::sqrt(x * x + y * y + z * z);
}
} // namespace

TEST_CASE("NetworkClient predicts locally and receives authoritative players from the server")
{
    NetworkHarness harness;
    harness.add_client("Player One");
    harness.add_client("Player Two");

    for (int tick = 0; tick < 90; ++tick)
    {
        harness.step();
    }

    REQUIRE(harness.server.player_count() == 2);
    for (const auto& session : harness.clients)
    {
        REQUIRE(session->client->connected());
        REQUIRE(session->client->ready());
        REQUIRE(network_player_count(*session->simulation) == 2);
        const auto server_scene_ground = session->simulation->world().find(2);
        REQUIRE(server_scene_ground != entt::null);
        REQUIRE(session->simulation->world().has<db::game::StaticBody>(server_scene_ground));
        REQUIRE(session->simulation->world().has<db::game::Collider>(server_scene_ground));
        REQUIRE(session->client->stats().server_tick >= 60);
        REQUIRE(session->client->stats().interest_count >= 2);
    }
}

TEST_CASE("NetworkClient times out after five seconds without server traffic")
{
    NetworkHarness harness;
    harness.add_client("Idle Client");
    for (int tick = 0; tick < 30 && !harness.clients.front()->client->ready(); ++tick)
    {
        harness.step();
    }
    REQUIRE(harness.clients.front()->client->ready());

    harness.clients.front()->client->pump(harness.now_ms + 5000);
    REQUIRE_FALSE(harness.clients.front()->client->connected());
    REQUIRE(harness.clients.front()->client->error().find("timed out") != std::string::npos);
}

TEST_CASE("Prediction and remote interpolation converge with 100 ms latency and 5 percent loss")
{
    NetworkHarness harness(true);
    harness.add_client("Lagged One");
    harness.add_client("Lagged Two");

    std::vector<std::optional<db::game::Vec3>> previous_remote(harness.clients.size());
    float maximum_remote_step = 0.0F;
    for (int tick = 0; tick < 360; ++tick)
    {
        harness.step();
        for (std::size_t client_index = 0; client_index < harness.clients.size(); ++client_index)
        {
            const auto& session = harness.clients[client_index];
            if (!session->client->ready())
            {
                continue;
            }
            const auto local_network_id =
                session->simulation->world()
                    .get<db::game::NetworkEntityId>(session->client->local_player())
                    .value;
            for (const auto entity : session->simulation->world()
                                         .view<db::game::NetworkEntityId, db::game::Transform>())
            {
                if (session->simulation->world().get<db::game::NetworkEntityId>(entity).value ==
                    local_network_id)
                {
                    continue;
                }
                const auto position =
                    session->simulation->world().get<db::game::Transform>(entity).position;
                if (previous_remote[client_index].has_value())
                {
                    maximum_remote_step = std::max(
                        maximum_remote_step, distance(position, *previous_remote[client_index]));
                }
                previous_remote[client_index] = position;
            }
        }
    }

    REQUIRE(harness.server.player_count() == 2);
    CAPTURE(harness.server.stats().inputs_received,
            harness.server.stats().protocol_violations,
            harness.server.stats().snapshots_sent);
    REQUIRE(maximum_remote_step < 0.75F);
    for (const auto& session : harness.clients)
    {
        REQUIRE(session->client->ready());
        CAPTURE(session->client->stats().ping_ms,
                session->client->stats().server_tick_offset,
                session->client->stats().snapshot_loss);
        REQUIRE(session->client->stats().ping_ms >= 50.0);
        REQUIRE(session->client->stats().ping_ms <= 300.0);
        REQUIRE(std::isfinite(session->client->stats().server_tick_offset));
        REQUIRE(std::abs(session->client->stats().server_tick_offset) < 30.0);
        const auto network_id = session->simulation->world()
                                    .get<db::game::NetworkEntityId>(session->client->local_player())
                                    .value;
        const auto server_position = position_for_network_id(harness.server_simulation, network_id);
        REQUIRE(server_position.has_value());
        const auto client_position = session->simulation->world()
                                         .get<db::game::Transform>(session->client->local_player())
                                         .position;
        CAPTURE(network_id,
                client_position.x,
                client_position.y,
                client_position.z,
                server_position->x,
                server_position->y,
                server_position->z,
                session->client->stats().server_tick,
                session->client->stats().client_tick);
        REQUIRE(distance(client_position, *server_position) < 0.75F);
    }
}
