#include "net/in_memory_transport.hpp"
#include "server/network_server.hpp"
#include "shared/game_rules.hpp"
#include "shared/network_protocol.hpp"
#include "sim/scene.hpp"
#include "sim/simulation.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace
{
namespace net = db::net;
namespace protocol = db::game::network;

struct ClientLink
{
    net::PeerId peer{0};
    std::uint32_t player_id{0};
};

struct Fixture
{
    std::shared_ptr<net::InMemoryNetwork> network = std::make_shared<net::InMemoryNetwork>();
    db::sim::Simulation simulation;
    db::game::server::NetworkServer server;
    std::vector<std::unique_ptr<net::InMemoryTransport>> clients;

    Fixture()
        : server(
              simulation, std::make_unique<net::InMemoryTransport>(network), "test.dbscene", 4, 1)
    {
        const auto scene = db::sim::load_scene_file("assets/scenes/test.dbscene");
        REQUIRE(scene);
        std::string error;
        REQUIRE(simulation.replace_scene(scene.value(), &error));
        simulation.tick();
        REQUIRE(server.start(46310));
    }

    ClientLink connect_client(const std::string& name)
    {
        auto client = std::make_unique<net::InMemoryTransport>(network);
        REQUIRE(client->connect("localhost", 46310));
        auto client_events = client->poll();
        REQUIRE(client_events.size() == 1);
        REQUIRE(client_events.front().type == net::EventType::Connected);
        const net::PeerId peer = client_events.front().peer;
        server.pump(100);

        const auto hello = protocol::encode(protocol::Hello{protocol::PROTOCOL_VERSION, name});
        REQUIRE(hello);
        REQUIRE(client->send(peer, *hello, net::Delivery::Reliable));
        server.pump(101);
        auto received = client->poll();
        REQUIRE(!received.empty());
        REQUIRE(received.front().type == net::EventType::Received);
        REQUIRE(received.front().channel == net::kReliableChannel);
        const auto welcome = protocol::decode(received.front().payload);
        REQUIRE(welcome);
        const auto* value = std::get_if<protocol::Welcome>(&*welcome.message);
        REQUIRE(value != nullptr);
        clients.push_back(std::move(client));
        return {peer, value->player_network_id};
    }
};

std::vector<protocol::Snapshot> read_snapshots(net::ITransport& transport)
{
    std::vector<protocol::Snapshot> snapshots;
    for (const auto& event : transport.poll())
    {
        if (event.type != net::EventType::Received)
        {
            continue;
        }
        const auto decoded = protocol::decode(event.payload);
        if (decoded)
        {
            if (const auto* snapshot = std::get_if<protocol::Snapshot>(&*decoded.message))
            {
                snapshots.push_back(*snapshot);
            }
        }
    }
    return snapshots;
}
} // namespace

TEST_CASE("NetworkServer performs Hello-Welcome and creates a network player")
{
    Fixture fixture;
    const auto client = fixture.connect_client("Ada");
    REQUIRE(client.player_id != 0);
    const auto entity = fixture.simulation.network_player(client.player_id);
    REQUIRE(entity != entt::null);
    REQUIRE(fixture.simulation.world().valid(entity));
    REQUIRE(fixture.simulation.world().get<db::game::NetworkEntityId>(entity).value ==
            client.player_id);
    REQUIRE(fixture.server.player_count() == 1);
}

TEST_CASE("NetworkServer tolerates repeated input bundles and moves only the matching player")
{
    Fixture fixture;
    auto client = std::make_unique<net::InMemoryTransport>(fixture.network);
    REQUIRE(client->connect("localhost", 46310));
    const auto client_events = client->poll();
    REQUIRE(client_events.size() == 1);
    const net::PeerId peer = client_events.front().peer;
    fixture.server.pump(100);

    const auto hello = protocol::encode(protocol::Hello{1, "Player A"});
    REQUIRE(hello);
    REQUIRE(client->send(peer, *hello, net::Delivery::Reliable));
    fixture.server.pump(101);
    const auto welcome_events = client->poll();
    REQUIRE(!welcome_events.empty());
    const auto welcome_result = protocol::decode(welcome_events.front().payload);
    REQUIRE(welcome_result);
    const auto player_id = std::get<protocol::Welcome>(*welcome_result.message).player_network_id;
    const auto player = fixture.simulation.network_player(player_id);
    const auto start = fixture.simulation.world().get<db::game::Transform>(player).position;

    protocol::Input input;
    input.commands = {{1, 0.0F, 1.0F, 0.0F, 0}, {2, 0.0F, 1.0F, 0.0F, 0}, {3, 0.0F, 1.0F, 0.0F, 0}};
    const auto packet = protocol::encode(input);
    REQUIRE(packet);
    REQUIRE(client->send(peer, *packet, net::Delivery::Unreliable));
    fixture.server.pump(102);
    for (int index = 0; index < 5; ++index)
    {
        REQUIRE(fixture.server.fixed_tick());
        // Resend the last-three-input bundle to model normal redundancy and packet loss.
        REQUIRE(client->send(peer, *packet, net::Delivery::Unreliable));
        fixture.server.pump(103 + static_cast<std::uint64_t>(index));
    }

    REQUIRE(fixture.server.stats().inputs_received > 0);
    const auto end = fixture.simulation.world().get<db::game::Transform>(player).position;
    REQUIRE(end.z > start.z + 0.01F);
    REQUIRE(fixture.server.violation_count() == 0);
}

TEST_CASE("NetworkServer timeout removes the player entity and Jolt character")
{
    Fixture fixture;
    const auto client = fixture.connect_client("Idle");
    REQUIRE(fixture.server.player_count() == 1);
    REQUIRE(fixture.simulation.physics().character_count() == 1);

    fixture.server.pump(5101);
    REQUIRE(fixture.server.player_count() == 0);
    REQUIRE(fixture.server.timeout_count() == 1);
    REQUIRE(fixture.simulation.network_player(client.player_id) == entt::null);
    REQUIRE(fixture.server.fixed_tick());
    REQUIRE(fixture.simulation.physics().character_count() == 0);
}

TEST_CASE("NetworkServer disconnects repeated future input violations and cleans the player")
{
    Fixture fixture;
    const auto client = fixture.connect_client("BadClock");
    REQUIRE(fixture.simulation.physics().character_count() == 1);

    const auto future_input = protocol::encode(
        protocol::Input{{{fixture.simulation.tick_count() + 100, 0.0F, 1.0F, 0.0F, 0}}});
    REQUIRE(future_input);
    for (int violation = 0; violation < 5; ++violation)
    {
        REQUIRE(
            fixture.clients.back()->send(client.peer, *future_input, net::Delivery::Unreliable));
    }
    fixture.server.pump(200);
    REQUIRE(fixture.server.violation_count() == 5);
    REQUIRE(fixture.server.player_count() == 0);
    REQUIRE(fixture.simulation.network_player(client.player_id) == entt::null);
    REQUIRE(fixture.server.fixed_tick());
    REQUIRE(fixture.simulation.physics().character_count() == 0);
}

TEST_CASE("NetworkServer emits interest entry and removal events as a player crosses chunks")
{
    Fixture fixture;
    net::InMemoryTransport first_client(fixture.network);
    net::InMemoryTransport second_client(fixture.network);
    REQUIRE(first_client.connect("localhost", 46310));
    REQUIRE(second_client.connect("localhost", 46310));
    const auto first_connected = first_client.poll();
    const auto second_connected = second_client.poll();
    REQUIRE(first_connected.size() == 1);
    REQUIRE(second_connected.size() == 1);
    fixture.server.pump(100);

    const auto first_hello = protocol::encode(protocol::Hello{1, "First"});
    const auto second_hello = protocol::encode(protocol::Hello{1, "Second"});
    REQUIRE(first_hello);
    REQUIRE(second_hello);
    REQUIRE(first_client.send(first_connected.front().peer, *first_hello, net::Delivery::Reliable));
    REQUIRE(
        second_client.send(second_connected.front().peer, *second_hello, net::Delivery::Reliable));
    fixture.server.pump(101);
    const auto first_welcome_events = first_client.poll();
    const auto second_welcome_events = second_client.poll();
    REQUIRE(!first_welcome_events.empty());
    REQUIRE(!second_welcome_events.empty());
    const auto first_welcome = protocol::decode(first_welcome_events.front().payload);
    const auto second_welcome = protocol::decode(second_welcome_events.front().payload);
    REQUIRE(first_welcome);
    REQUIRE(second_welcome);
    const auto first_id = std::get<protocol::Welcome>(*first_welcome.message).player_network_id;
    const auto second_id = std::get<protocol::Welcome>(*second_welcome.message).player_network_id;

    // Drain the initial snapshots sent at the third simulation tick.
    for (int index = 0; index < 2; ++index)
    {
        REQUIRE(fixture.server.fixed_tick());
    }
    static_cast<void>(read_snapshots(first_client));
    static_cast<void>(read_snapshots(second_client));

    const auto second_entity = fixture.simulation.network_player(second_id);
    REQUIRE(second_entity != entt::null);
    db::sim::PhysicsWorld::CharacterState far_state{
        {512.0F, db::game::PLAYER_CAPSULE_HEIGHT * 0.5F, 4.0F}, {}, true};
    REQUIRE(fixture.simulation.physics().set_character_state(second_entity, far_state));
    fixture.simulation.world().get<db::game::Transform>(second_entity).position =
        far_state.position;
    for (int index = 0; index < 3; ++index)
    {
        REQUIRE(fixture.server.fixed_tick());
    }
    const auto snapshots = read_snapshots(first_client);
    bool saw_removed_player = false;
    for (const auto& snapshot : snapshots)
    {
        saw_removed_player =
            saw_removed_player || std::find(snapshot.removed_network_ids.begin(),
                                            snapshot.removed_network_ids.end(),
                                            second_id) != snapshot.removed_network_ids.end();
    }
    REQUIRE(saw_removed_player);
    REQUIRE(fixture.simulation.network_player(first_id) != entt::null);

    db::sim::PhysicsWorld::CharacterState near_state{
        {1.5F, db::game::PLAYER_CAPSULE_HEIGHT * 0.5F, 4.0F}, {}, true};
    REQUIRE(fixture.simulation.physics().set_character_state(second_entity, near_state));
    fixture.simulation.world().get<db::game::Transform>(second_entity).position =
        near_state.position;
    for (int index = 0; index < 3; ++index)
    {
        REQUIRE(fixture.server.fixed_tick());
    }
    const auto entered_snapshots = read_snapshots(first_client);
    bool saw_entered_player = false;
    for (const auto& snapshot : entered_snapshots)
    {
        saw_entered_player =
            saw_entered_player ||
            std::any_of(snapshot.entities.begin(),
                        snapshot.entities.end(),
                        [second_id](const auto& entity) { return entity.network_id == second_id; });
    }
    REQUIRE(saw_entered_player);
}
