#include "net/in_memory_transport.hpp"
#include "net/lossy_transport.hpp"
#include "shared/network_protocol.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <variant>
#include <vector>

namespace
{
using namespace db::net;
namespace protocol = db::game::network;

std::vector<TransportEvent> take_events(ITransport& transport, EventType type)
{
    auto events = transport.poll();
    std::erase_if(events, [type](const TransportEvent& event) { return event.type != type; });
    return events;
}

struct MemoryPair
{
    std::shared_ptr<InMemoryNetwork> network = std::make_shared<InMemoryNetwork>();
    InMemoryTransport server{network};
    InMemoryTransport client{network};
    PeerId server_peer = 0;
    PeerId client_peer = 0;

    MemoryPair()
    {
        REQUIRE(server.listen(45123, 4));
        REQUIRE(client.connect("localhost", 45123));
        auto server_connected = take_events(server, EventType::Connected);
        auto client_connected = take_events(client, EventType::Connected);
        REQUIRE(server_connected.size() == 1);
        REQUIRE(client_connected.size() == 1);
        server_peer = server_connected.front().peer;
        client_peer = client_connected.front().peer;
    }
};
} // namespace

TEST_CASE("M6 Hello and Welcome handshake works over in-memory transports")
{
    MemoryPair pair;
    const auto hello = protocol::encode(protocol::Hello{protocol::PROTOCOL_VERSION, "Ada"});
    REQUIRE(hello);
    REQUIRE(pair.client.send(pair.client_peer, *hello, Delivery::Reliable));

    const auto received_hello = take_events(pair.server, EventType::Received);
    REQUIRE(received_hello.size() == 1);
    REQUIRE(received_hello.front().peer == pair.server_peer);
    REQUIRE(received_hello.front().channel == kReliableChannel);
    const auto decoded_hello = protocol::decode(received_hello.front().payload);
    REQUIRE(decoded_hello);
    REQUIRE(std::get<protocol::Hello>(*decoded_hello.message).player_name == "Ada");

    const auto welcome =
        protocol::encode(protocol::Welcome{protocol::PROTOCOL_VERSION, 77, 1234, "arena"});
    REQUIRE(welcome);
    REQUIRE(pair.server.send(pair.server_peer, *welcome, Delivery::Reliable));
    const auto received_welcome = take_events(pair.client, EventType::Received);
    REQUIRE(received_welcome.size() == 1);
    REQUIRE(received_welcome.front().peer == pair.client_peer);
    const auto decoded_welcome = protocol::decode(received_welcome.front().payload);
    REQUIRE(decoded_welcome);
    REQUIRE(std::get<protocol::Welcome>(*decoded_welcome.message).player_network_id == 77);
}

TEST_CASE("in-memory transport preserves payload channels and enforces the payload limit")
{
    MemoryPair pair;
    const std::vector<std::uint8_t> payload{0x00, 0x01, 0x7f, 0xff};
    REQUIRE(pair.client.send(pair.client_peer, payload, Delivery::Unreliable));
    const auto events = take_events(pair.server, EventType::Received);
    REQUIRE(events.size() == 1);
    REQUIRE(events.front().payload == payload);
    REQUIRE(events.front().channel == kUnreliableChannel);

    const std::vector<std::uint8_t> oversized(kMaxPayloadBytes + 1, 0);
    REQUIRE_FALSE(pair.client.send(pair.client_peer, oversized, Delivery::Reliable));
    REQUIRE(take_events(pair.server, EventType::Received).empty());
}

TEST_CASE("lossy transport deterministically drops packets and duplicates delayed packets")
{
    auto network = std::make_shared<InMemoryNetwork>();
    InMemoryTransport server(network);
    REQUIRE(server.listen(45124, 1));
    LossyTransportConfig config;
    config.seed = 99;
    config.loss_percent = 100;
    auto dropped_client = std::make_unique<InMemoryTransport>(network);
    LossyTransport loss(std::move(dropped_client), config);
    REQUIRE(loss.connect("localhost", 45124));
    const auto client_connected = take_events(loss, EventType::Connected);
    const auto server_connected = take_events(server, EventType::Connected);
    REQUIRE(client_connected.size() == 1);
    REQUIRE(server_connected.size() == 1);
    REQUIRE(
        loss.send(client_connected.front().peer, std::vector<std::uint8_t>{1}, Delivery::Reliable));
    REQUIRE(take_events(server, EventType::Received).empty());

    std::uint64_t simulated_now = 0;
    LossyTransportConfig delayed;
    delayed.seed = 7;
    delayed.duplicate_percent = 100;
    delayed.min_delay_ms = 10;
    delayed.max_delay_ms = 10;
    delayed.now_ms = [&simulated_now] { return simulated_now; };
    auto delayed_client = std::make_unique<InMemoryTransport>(network);
    // Use a separate listener because each endpoint connects only once.
    InMemoryTransport delayed_server(network);
    REQUIRE(delayed_server.listen(45125, 1));
    LossyTransport duplicate(std::move(delayed_client), delayed);
    REQUIRE(duplicate.connect("localhost", 45125));
    const auto duplicate_connected = take_events(duplicate, EventType::Connected);
    REQUIRE(duplicate_connected.size() == 1);
    static_cast<void>(take_events(delayed_server, EventType::Connected));
    REQUIRE(duplicate.send(
        duplicate_connected.front().peer, std::vector<std::uint8_t>{4, 2}, Delivery::Unreliable));
    REQUIRE(take_events(duplicate, EventType::Received).empty());
    static_cast<void>(duplicate.poll());
    REQUIRE(take_events(delayed_server, EventType::Received).empty());
    simulated_now = 9;
    static_cast<void>(duplicate.poll());
    REQUIRE(take_events(delayed_server, EventType::Received).empty());
    simulated_now = 10;
    static_cast<void>(duplicate.poll());
    const auto duplicated = take_events(delayed_server, EventType::Received);
    REQUIRE(duplicated.size() == 2);
    REQUIRE(duplicated[0].payload == std::vector<std::uint8_t>{4, 2});
    REQUIRE(duplicated[1].payload == duplicated[0].payload);
}

TEST_CASE("lossy transport deterministically reorders equal-time packets")
{
    auto network = std::make_shared<InMemoryNetwork>();
    InMemoryTransport server(network);
    REQUIRE(server.listen(45126, 1));
    LossyTransportConfig config;
    config.seed = 12;
    config.reorder_percent = 100;
    auto inner = std::make_unique<InMemoryTransport>(network);
    LossyTransport client(std::move(inner), config);
    REQUIRE(client.connect("localhost", 45126));
    const auto connected = take_events(client, EventType::Connected);
    REQUIRE(connected.size() == 1);
    static_cast<void>(take_events(server, EventType::Connected));

    REQUIRE(
        client.send(connected.front().peer, std::vector<std::uint8_t>{1}, Delivery::Unreliable));
    REQUIRE(
        client.send(connected.front().peer, std::vector<std::uint8_t>{2}, Delivery::Unreliable));
    REQUIRE(
        client.send(connected.front().peer, std::vector<std::uint8_t>{3}, Delivery::Unreliable));
    static_cast<void>(client.poll());
    const auto received = take_events(server, EventType::Received);
    REQUIRE(received.size() == 3);
    REQUIRE(received[0].payload == std::vector<std::uint8_t>{3});
    REQUIRE(received[1].payload == std::vector<std::uint8_t>{2});
    REQUIRE(received[2].payload == std::vector<std::uint8_t>{1});
}

TEST_CASE("disconnect emits matching events at both in-memory endpoints")
{
    MemoryPair pair;
    pair.client.disconnect(pair.client_peer);
    const auto server_disconnected = take_events(pair.server, EventType::Disconnected);
    const auto client_disconnected = take_events(pair.client, EventType::Disconnected);
    REQUIRE(server_disconnected.size() == 1);
    REQUIRE(client_disconnected.size() == 1);
    REQUIRE(server_disconnected.front().peer == pair.server_peer);
    REQUIRE(client_disconnected.front().peer == pair.client_peer);
    REQUIRE_FALSE(
        pair.client.send(pair.client_peer, std::vector<std::uint8_t>{9}, Delivery::Reliable));
}
