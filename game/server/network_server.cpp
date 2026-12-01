#include "server/network_server.hpp"

#include "shared/game_rules.hpp"
#include "shared/network_protocol.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace db::game::server
{
namespace
{
constexpr std::uint64_t PEER_TIMEOUT_MS = 5000;
constexpr std::uint64_t MAX_INPUT_LEAD_TICKS = 3;
constexpr std::uint64_t SNAPSHOT_INTERVAL_TICKS = 3;
constexpr std::uint32_t SCENE_TRANSFER_ID = 1;
constexpr std::uint32_t MAX_PROTOCOL_VIOLATIONS = 5;
constexpr std::uint8_t DISCONNECT_PROTOCOL_ERROR = 1;
constexpr std::uint8_t DISCONNECT_SERVER_FULL = 2;
constexpr std::uint8_t DISCONNECT_TIMEOUT = 3;
constexpr double TWO_PI = 2.0 * std::numbers::pi_v<double>;

float normalized_yaw(float yaw) noexcept
{
    double result = std::fmod(static_cast<double>(yaw), TWO_PI);
    if (result < 0.0)
    {
        result += TWO_PI;
    }
    const float quantized = static_cast<float>(result);
    if (static_cast<double>(quantized) >= TWO_PI)
    {
        return 0.0F;
    }
    return quantized;
}

bool finite_vec3(const db::game::Vec3& value) noexcept
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
} // namespace

struct NetworkServer::Impl
{
    struct Peer
    {
        std::uint64_t last_received_ms{0};
        std::uint32_t network_id{0};
        bool welcomed{false};
        std::uint64_t next_input_tick{0};
        std::uint64_t acknowledged_input_tick{0};
        bool has_acknowledged_input{false};
        std::uint32_t snapshot_sequence{0};
        std::uint32_t violations{0};
        std::unordered_map<std::uint64_t, db::game::InputCommand> input_buffer;
        std::unordered_set<std::uint32_t> prior_network_ids;
        std::unordered_set<std::uint64_t> prior_stable_ids;
    };

    struct SnapshotItem
    {
        std::variant<db::game::network::SnapshotEntity, std::uint32_t, std::uint64_t> value;
    };

    Impl(db::sim::Simulation& sim,
         std::unique_ptr<db::net::ITransport> net_transport,
         std::string scene,
         std::size_t player_limit,
         std::int32_t radius)
        : simulation(sim), transport(std::move(net_transport)), scene_name(std::move(scene)),
          max_players(player_limit), interest_chunks(std::max<std::int32_t>(0, radius), 0)
    {
    }

    db::sim::Simulation& simulation;
    std::unique_ptr<db::net::ITransport> transport;
    std::string scene_name;
    std::size_t max_players;
    db::sim::ChunkManager interest_chunks;
    std::unordered_map<db::net::PeerId, Peer> peers;
    std::string scene_payload;
    std::uint64_t scene_hash{0};
    NetworkServerStats stats;
    std::uint32_t next_network_id{1};
    bool started{false};

    bool prepare_scene_transfer()
    {
        const auto scene =
            db::sim::capture_scene(simulation.world(), simulation.directional_light());
        if (!scene)
        {
            return false;
        }
        const auto serialized = db::sim::serialize_scene(scene.value());
        if (!serialized || serialized->empty() ||
            serialized->size() > db::game::network::MAX_SCENE_TRANSFER_BYTES)
        {
            return false;
        }
        scene_hash = db::sim::scene_hash(scene.value());
        scene_payload = *serialized;
        return scene_hash != 0;
    }

    bool send_scene_transfer(db::net::PeerId peer_id)
    {
        const std::size_t chunk_count =
            (scene_payload.size() + db::game::network::MAX_SCENE_CHUNK_BYTES - 1) /
            db::game::network::MAX_SCENE_CHUNK_BYTES;
        if (chunk_count == 0 || chunk_count > std::numeric_limits<std::uint16_t>::max())
        {
            return false;
        }
        for (std::size_t index = 0; index < chunk_count; ++index)
        {
            const std::size_t offset = index * db::game::network::MAX_SCENE_CHUNK_BYTES;
            const std::size_t length =
                std::min(db::game::network::MAX_SCENE_CHUNK_BYTES, scene_payload.size() - offset);
            db::game::network::SceneChunk chunk;
            chunk.transfer_id = SCENE_TRANSFER_ID;
            chunk.index = static_cast<std::uint16_t>(index);
            chunk.count = static_cast<std::uint16_t>(chunk_count);
            chunk.total_bytes = static_cast<std::uint32_t>(scene_payload.size());
            chunk.scene_hash = scene_hash;
            chunk.bytes.reserve(length);
            for (std::size_t byte = 0; byte < length; ++byte)
            {
                chunk.bytes.push_back(static_cast<std::uint8_t>(scene_payload[offset + byte]));
            }
            if (!send_message(peer_id, chunk, db::net::Delivery::Reliable))
            {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] std::uint32_t allocate_network_id()
    {
        for (std::uint64_t attempt = 0;
             attempt < static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());
             ++attempt)
        {
            std::uint32_t candidate = next_network_id++;
            if (next_network_id == 0)
            {
                next_network_id = 1;
            }
            if (candidate == 0)
            {
                continue;
            }
            const bool in_use = std::any_of(peers.begin(),
                                            peers.end(),
                                            [candidate](const auto& entry) {
                                                return entry.second.welcomed &&
                                                       entry.second.network_id == candidate;
                                            });
            if (!in_use && simulation.network_player(candidate) == entt::null)
            {
                return candidate;
            }
        }
        return 0;
    }

    bool send_message(db::net::PeerId peer_id,
                      const db::game::network::Message& message,
                      db::net::Delivery delivery)
    {
        if (transport == nullptr)
        {
            return false;
        }
        const auto packet = db::game::network::encode(message);
        return packet.has_value() && packet->size() <= db::net::kMaxPayloadBytes &&
               transport->send(peer_id, *packet, delivery);
    }

    void send_disconnect(db::net::PeerId peer_id, std::uint8_t reason, const std::string& message)
    {
        static_cast<void>(send_message(
            peer_id, db::game::network::Disconnect{reason, message}, db::net::Delivery::Reliable));
    }

    void remove_peer(db::net::PeerId peer_id, bool ask_transport, bool timeout)
    {
        const auto found = peers.find(peer_id);
        if (found == peers.end())
        {
            if (ask_transport && transport != nullptr)
            {
                transport->disconnect(peer_id);
            }
            return;
        }
        if (found->second.welcomed)
        {
            static_cast<void>(simulation.remove_network_player(found->second.network_id));
        }
        peers.erase(found);
        if (timeout)
        {
            ++stats.timeouts;
        }
        if (ask_transport && transport != nullptr)
        {
            transport->disconnect(peer_id);
        }
    }

    void violate(db::net::PeerId peer_id, const std::string& reason)
    {
        const auto found = peers.find(peer_id);
        if (found == peers.end())
        {
            return;
        }
        ++found->second.violations;
        ++stats.protocol_violations;
        if (found->second.violations >= MAX_PROTOCOL_VIOLATIONS)
        {
            send_disconnect(peer_id, DISCONNECT_PROTOCOL_ERROR, reason);
            remove_peer(peer_id, true, false);
        }
    }

    void reject_peer(db::net::PeerId peer_id, std::uint8_t reason, const std::string& message)
    {
        send_disconnect(peer_id, reason, message);
        remove_peer(peer_id, true, false);
    }

    void on_connected(db::net::PeerId peer_id, std::uint64_t now_ms)
    {
        if (peers.contains(peer_id))
        {
            return;
        }
        if (peers.size() >= max_players)
        {
            ++stats.rejected_connections;
            send_disconnect(peer_id, DISCONNECT_SERVER_FULL, "Server is full");
            if (transport != nullptr)
            {
                transport->disconnect(peer_id);
            }
            return;
        }
        Peer peer;
        peer.last_received_ms = now_ms;
        peers.emplace(peer_id, std::move(peer));
    }

    void handle_hello(db::net::PeerId peer_id, const db::game::network::Hello& hello)
    {
        auto found = peers.find(peer_id);
        if (found == peers.end())
        {
            return;
        }
        if (found->second.welcomed || hello.version != db::game::network::PROTOCOL_VERSION ||
            hello.player_name.size() > db::game::network::MAX_PLAYER_NAME_BYTES)
        {
            violate(peer_id, "Unexpected or invalid Hello");
            return;
        }
        const std::uint32_t id = allocate_network_id();
        if (id == 0)
        {
            reject_peer(peer_id, DISCONNECT_SERVER_FULL, "No player identifiers are available");
            return;
        }
        const auto player_count = player_count_value();
        const float spawn_x = static_cast<float>(player_count % 8U) * 1.5F;
        const float spawn_z = 4.0F + static_cast<float>(player_count / 8U) * 1.5F;
        const auto entity = simulation.add_network_player(
            id, {spawn_x, db::game::PLAYER_CAPSULE_HEIGHT * 0.5F, spawn_z}, hello.player_name);
        if (entity == entt::null)
        {
            reject_peer(peer_id, DISCONNECT_SERVER_FULL, "Could not create a player entity");
            return;
        }
        found = peers.find(peer_id);
        if (found == peers.end())
        {
            static_cast<void>(simulation.remove_network_player(id));
            return;
        }
        found->second.network_id = id;
        found->second.welcomed = true;
        found->second.next_input_tick = simulation.tick_count();
        const std::size_t scene_chunk_count =
            (scene_payload.size() + db::game::network::MAX_SCENE_CHUNK_BYTES - 1) /
            db::game::network::MAX_SCENE_CHUNK_BYTES;
        const db::game::network::Welcome welcome{db::game::network::PROTOCOL_VERSION,
                                                 id,
                                                 simulation.tick_count(),
                                                 scene_name,
                                                 SCENE_TRANSFER_ID,
                                                 static_cast<std::uint16_t>(scene_chunk_count),
                                                 static_cast<std::uint32_t>(scene_payload.size()),
                                                 scene_hash};
        if (!send_message(peer_id, welcome, db::net::Delivery::Reliable) ||
            !send_scene_transfer(peer_id))
        {
            remove_peer(peer_id, true, false);
        }
    }

    [[nodiscard]] std::size_t player_count_value() const noexcept
    {
        return static_cast<std::size_t>(std::count_if(
            peers.begin(), peers.end(), [](const auto& entry) { return entry.second.welcomed; }));
    }

    [[nodiscard]] bool valid_command(const db::game::InputCommand& command) const noexcept
    {
        return std::isfinite(command.move_x) && std::isfinite(command.move_z) &&
               std::isfinite(command.aim_yaw) && command.move_x >= -1.0F &&
               command.move_x <= 1.0F && command.move_z >= -1.0F && command.move_z <= 1.0F &&
               command.aim_yaw >= 0.0F && static_cast<double>(command.aim_yaw) < TWO_PI &&
               (command.buttons & ~db::game::network::KNOWN_INPUT_BUTTON_BITS) == 0;
    }

    void handle_input(db::net::PeerId peer_id,
                      const db::game::network::Input& input,
                      std::uint8_t channel)
    {
        auto found = peers.find(peer_id);
        if (found == peers.end())
        {
            return;
        }
        if (channel != db::net::kUnreliableChannel || !found->second.welcomed)
        {
            violate(peer_id, "Input arrived on the wrong channel or before Hello");
            return;
        }
        const std::uint64_t server_tick = simulation.tick_count();
        const std::uint64_t maximum_tick =
            server_tick > std::numeric_limits<std::uint64_t>::max() - MAX_INPUT_LEAD_TICKS
                ? std::numeric_limits<std::uint64_t>::max()
                : server_tick + MAX_INPUT_LEAD_TICKS;
        std::uint64_t previous_packet_tick = 0;
        bool first = true;
        for (const auto& command : input.commands)
        {
            if (!valid_command(command) || command.tick > maximum_tick ||
                (!first && command.tick <= previous_packet_tick))
            {
                violate(peer_id, "Input has invalid, stale, future, or repeated commands");
                return;
            }
            previous_packet_tick = command.tick;
            first = false;
        }
        for (const auto& command : input.commands)
        {
            // Input bundles intentionally repeat the last few commands. Ignore commands
            // already consumed or already queued, but preserve validation of their fields.
            if (command.tick < found->second.next_input_tick ||
                found->second.input_buffer.contains(command.tick))
            {
                continue;
            }
            found->second.input_buffer.emplace(command.tick, command);
        }
        ++stats.inputs_received;
    }

    void handle_received(const db::net::TransportEvent& event, std::uint64_t now_ms)
    {
        auto found = peers.find(event.peer);
        if (found == peers.end())
        {
            return;
        }
        found->second.last_received_ms = now_ms;
        if (event.payload.size() > db::net::kMaxPayloadBytes ||
            event.payload.size() > db::game::network::MAX_PACKET_BYTES)
        {
            ++stats.protocol_violations;
            reject_peer(event.peer, DISCONNECT_PROTOCOL_ERROR, "Packet exceeds the protocol limit");
            return;
        }
        const auto decoded = db::game::network::decode(event.payload);
        if (!decoded)
        {
            ++stats.protocol_violations;
            reject_peer(
                event.peer, DISCONNECT_PROTOCOL_ERROR, "Malformed or unsupported protocol packet");
            return;
        }
        std::visit(
            [this, &event](const auto& message)
            {
                using MessageType = std::decay_t<decltype(message)>;
                if constexpr (std::is_same_v<MessageType, db::game::network::Hello>)
                {
                    if (event.channel != db::net::kReliableChannel)
                    {
                        violate(event.peer, "Hello must use the reliable channel");
                    }
                    else
                    {
                        handle_hello(event.peer, message);
                    }
                }
                else if constexpr (std::is_same_v<MessageType, db::game::network::Input>)
                {
                    handle_input(event.peer, message, event.channel);
                }
                else if constexpr (std::is_same_v<MessageType, db::game::network::Disconnect>)
                {
                    const auto peer = peers.find(event.peer);
                    if (event.channel != db::net::kReliableChannel || peer == peers.end() ||
                        !peer->second.welcomed)
                    {
                        violate(event.peer, "Unexpected Disconnect message or channel");
                    }
                    else
                    {
                        remove_peer(event.peer, true, false);
                    }
                }
                else
                {
                    violate(event.peer, "Client sent a server-only message");
                }
            },
            *decoded.message);
    }

    void pump(std::uint64_t now_ms)
    {
        if (!started || transport == nullptr)
        {
            return;
        }
        const auto events = transport->poll();
        for (const auto& event : events)
        {
            switch (event.type)
            {
            case db::net::EventType::Connected:
                on_connected(event.peer, now_ms);
                break;
            case db::net::EventType::Disconnected:
                remove_peer(event.peer, false, false);
                break;
            case db::net::EventType::Received:
                handle_received(event, now_ms);
                break;
            }
        }
        std::vector<db::net::PeerId> expired;
        for (const auto& [peer_id, peer] : peers)
        {
            if (now_ms >= peer.last_received_ms &&
                now_ms - peer.last_received_ms >= PEER_TIMEOUT_MS)
            {
                expired.push_back(peer_id);
            }
        }
        for (const auto peer_id : expired)
        {
            send_disconnect(peer_id, DISCONNECT_TIMEOUT, "Peer timed out");
            remove_peer(peer_id, true, true);
        }
    }

    bool fixed_tick()
    {
        if (!started)
        {
            return false;
        }
        const std::uint64_t server_tick = simulation.tick_count();
        std::vector<db::net::PeerId> ordered_peers;
        ordered_peers.reserve(peers.size());
        for (const auto& [peer_id, peer] : peers)
        {
            if (peer.welcomed)
            {
                ordered_peers.push_back(peer_id);
            }
        }
        std::sort(ordered_peers.begin(), ordered_peers.end());

        std::vector<db::sim::EntityInput> inputs;
        inputs.reserve(ordered_peers.size());
        std::vector<std::pair<db::net::PeerId, std::uint64_t>> consumed;
        consumed.reserve(ordered_peers.size());
        std::vector<db::net::PeerId> missing_players;
        for (const auto peer_id : ordered_peers)
        {
            const auto found = peers.find(peer_id);
            if (found == peers.end())
            {
                continue;
            }
            const auto entity = simulation.network_player(found->second.network_id);
            if (entity == entt::null || !simulation.world().valid(entity))
            {
                missing_players.push_back(peer_id);
                continue;
            }
            db::game::InputCommand command{};
            command.tick = server_tick;
            if (server_tick >= MAX_INPUT_LEAD_TICKS &&
                server_tick - MAX_INPUT_LEAD_TICKS >= found->second.next_input_tick)
            {
                const auto queued = found->second.input_buffer.find(found->second.next_input_tick);
                if (queued != found->second.input_buffer.end())
                {
                    command = queued->second;
                    consumed.emplace_back(peer_id, queued->first);
                    found->second.input_buffer.erase(queued);
                }
                ++found->second.next_input_tick;
            }
            command.tick = server_tick;
            inputs.push_back({entity, command});
        }
        for (const auto peer_id : missing_players)
        {
            reject_peer(peer_id, DISCONNECT_PROTOCOL_ERROR, "Player entity no longer exists");
        }
        if (!simulation.tick(inputs))
        {
            return false;
        }
        for (auto& [peer_id, peer] : peers)
        {
            static_cast<void>(peer_id);
            for (auto queued = peer.input_buffer.begin(); queued != peer.input_buffer.end();)
            {
                if (queued->first < peer.next_input_tick)
                {
                    queued = peer.input_buffer.erase(queued);
                }
                else
                {
                    ++queued;
                }
            }
        }
        for (const auto& [peer_id, original_tick] : consumed)
        {
            const auto found = peers.find(peer_id);
            if (found != peers.end())
            {
                found->second.acknowledged_input_tick = original_tick;
                found->second.has_acknowledged_input = true;
            }
        }
        if (simulation.tick_count() % SNAPSHOT_INTERVAL_TICKS == 0)
        {
            send_snapshots();
        }
        return true;
    }

    [[nodiscard]] bool chunk_in_square(db::sim::ChunkCoord coordinate,
                                       db::sim::ChunkCoord center,
                                       std::int32_t radius) const noexcept
    {
        const auto dx = static_cast<std::int64_t>(coordinate.x) - center.x;
        const auto dz = static_cast<std::int64_t>(coordinate.z) - center.z;
        return std::abs(dx) <= radius && std::abs(dz) <= radius;
    }

    [[nodiscard]] db::game::network::SnapshotEntity make_snapshot_entity(
        db::sim::World::Entity entity, bool is_player, std::uint32_t network_id) const
    {
        db::game::network::SnapshotEntity result;
        const auto& transform = simulation.world().get<db::game::Transform>(entity);
        result.transform = transform;
        result.transform.rotation.y = normalized_yaw(result.transform.rotation.y);
        if (is_player)
        {
            result.flags = 0x01U;
            if (const auto character = simulation.physics().character_state(entity);
                character.has_value() && character->grounded)
            {
                result.flags = static_cast<std::uint8_t>(result.flags | 0x02U);
            }
            result.network_id = network_id;
            result.stable_id = 0;
            result.velocity = simulation.physics().character_velocity(entity);
        }
        else
        {
            result.stable_id = simulation.world().stable_id(entity);
            result.network_id = 0;
        }
        if (simulation.world().has<db::game::Velocity>(entity))
        {
            result.velocity = simulation.world().get<db::game::Velocity>(entity).value;
        }
        return result;
    }

    [[nodiscard]] bool can_serialize(const db::game::network::SnapshotEntity& entity) const
    {
        db::game::network::Snapshot snapshot;
        snapshot.entities.push_back(entity);
        return db::game::network::encode(db::game::network::Message{std::move(snapshot)})
            .has_value();
    }

    void send_snapshots()
    {
        std::vector<db::game::Vec3> player_positions;
        player_positions.reserve(player_count_value());
        std::vector<std::pair<db::net::PeerId, std::uint32_t>> active_peers;
        active_peers.reserve(player_count_value());
        for (const auto& [peer_id, peer] : peers)
        {
            if (!peer.welcomed)
            {
                continue;
            }
            const auto entity = simulation.network_player(peer.network_id);
            if (entity == entt::null || !simulation.world().has<db::game::Transform>(entity))
            {
                continue;
            }
            player_positions.push_back(
                simulation.world().get<db::game::Transform>(entity).position);
            active_peers.emplace_back(peer_id, peer.network_id);
        }
        interest_chunks.update(player_positions, nullptr);
        const std::unordered_set<db::sim::ChunkCoord, db::sim::ChunkCoordHash> shared_loaded(
            interest_chunks.loaded().begin(), interest_chunks.loaded().end());

        struct VisibleEntity
        {
            db::sim::ChunkCoord chunk;
            db::game::network::SnapshotEntity entity;
        };
        std::vector<VisibleEntity> candidates;
        const auto& world = simulation.world();
        for (const auto entity : world.view<db::game::Transform>())
        {
            const auto& transform = world.get<db::game::Transform>(entity);
            if (!finite_vec3(transform.position))
            {
                continue;
            }
            const auto chunk = interest_chunks.coordinate_for(transform.position);
            if (!shared_loaded.contains(chunk))
            {
                continue;
            }
            const bool is_player = world.has<db::game::PlayerControlled>(entity) &&
                                   world.has<db::game::NetworkEntityId>(entity);
            if (is_player)
            {
                const auto network_id = world.get<db::game::NetworkEntityId>(entity).value;
                if (network_id != 0)
                {
                    auto snapshot_entity = make_snapshot_entity(entity, true, network_id);
                    if (can_serialize(snapshot_entity))
                    {
                        candidates.push_back({chunk, std::move(snapshot_entity)});
                    }
                }
            }
            else if (world.has<db::game::StaticBody>(entity))
            {
                const auto stable_id = world.stable_id(entity);
                if (stable_id != 0)
                {
                    auto snapshot_entity = make_snapshot_entity(entity, false, 0);
                    if (can_serialize(snapshot_entity))
                    {
                        candidates.push_back({chunk, std::move(snapshot_entity)});
                    }
                }
            }
        }
        std::sort(candidates.begin(),
                  candidates.end(),
                  [](const VisibleEntity& left, const VisibleEntity& right)
                  {
                      if (left.entity.network_id != right.entity.network_id)
                      {
                          return left.entity.network_id < right.entity.network_id;
                      }
                      return left.entity.stable_id < right.entity.stable_id;
                  });

        for (const auto& [peer_id, own_network_id] : active_peers)
        {
            auto peer_found = peers.find(peer_id);
            if (peer_found == peers.end())
            {
                continue;
            }
            const auto own_entity = simulation.network_player(own_network_id);
            if (own_entity == entt::null || !world.has<db::game::Transform>(own_entity))
            {
                continue;
            }
            const auto own_chunk =
                interest_chunks.coordinate_for(world.get<db::game::Transform>(own_entity).position);
            const auto radius = interest_chunks_radius();
            std::vector<db::game::network::SnapshotEntity> visible_entities;
            std::unordered_set<std::uint32_t> current_network_ids;
            std::unordered_set<std::uint64_t> current_stable_ids;
            for (const auto& candidate : candidates)
            {
                if (!chunk_in_square(candidate.chunk, own_chunk, radius))
                {
                    continue;
                }
                if (candidate.entity.network_id != 0)
                {
                    current_network_ids.insert(candidate.entity.network_id);
                }
                else if (candidate.entity.stable_id != 0)
                {
                    current_stable_ids.insert(candidate.entity.stable_id);
                }
                visible_entities.push_back(candidate.entity);
            }
            std::vector<std::uint32_t> removed_network_ids;
            for (const auto id : peer_found->second.prior_network_ids)
            {
                if (!current_network_ids.contains(id))
                {
                    removed_network_ids.push_back(id);
                }
            }
            std::sort(removed_network_ids.begin(), removed_network_ids.end());
            std::vector<std::uint64_t> removed_stable_ids;
            for (const auto id : peer_found->second.prior_stable_ids)
            {
                if (!current_stable_ids.contains(id))
                {
                    removed_stable_ids.push_back(id);
                }
            }
            std::sort(removed_stable_ids.begin(), removed_stable_ids.end());
            const bool snapshot_sent = send_peer_snapshot(peer_id,
                                                          peer_found->second,
                                                          visible_entities,
                                                          removed_network_ids,
                                                          removed_stable_ids);
            peer_found = peers.find(peer_id);
            if (snapshot_sent && peer_found != peers.end())
            {
                peer_found->second.prior_network_ids = std::move(current_network_ids);
                peer_found->second.prior_stable_ids = std::move(current_stable_ids);
            }
        }
    }

    [[nodiscard]] std::int32_t interest_chunks_radius() const noexcept
    {
        // The configured radius is held by ChunkManager; its active loaded set is the source of
        // shared interest, while this cached value is provided by the construction parameter.
        return configured_interest_radius;
    }

    bool send_peer_snapshot(db::net::PeerId peer_id,
                            Peer& peer,
                            const std::vector<db::game::network::SnapshotEntity>& entities,
                            const std::vector<std::uint32_t>& removed_network_ids,
                            const std::vector<std::uint64_t>& removed_stable_ids)
    {
        std::vector<db::game::network::Snapshot> parts(1);
        auto& first = parts.front();
        first.tick = simulation.tick_count();
        first.acknowledged_input_tick = peer.acknowledged_input_tick;
        first.sequence = peer.snapshot_sequence++;

        auto try_append = [this, peer_id, &parts](const SnapshotItem& item) -> bool
        {
            auto append_to = [&item](db::game::network::Snapshot& snapshot)
            {
                std::visit(
                    [&snapshot](const auto& value)
                    {
                        using ItemType = std::decay_t<decltype(value)>;
                        if constexpr (std::is_same_v<ItemType, db::game::network::SnapshotEntity>)
                        {
                            snapshot.entities.push_back(value);
                        }
                        else if constexpr (std::is_same_v<ItemType, std::uint32_t>)
                        {
                            snapshot.removed_network_ids.push_back(value);
                        }
                        else
                        {
                            snapshot.removed_stable_ids.push_back(value);
                        }
                    },
                    item.value);
            };
            append_to(parts.back());
            auto encoded = db::game::network::encode(parts.back());
            if (encoded.has_value() && encoded->size() <= db::net::kMaxPayloadBytes)
            {
                return true;
            }
            auto& last = parts.back();
            if (!last.entities.empty() || !last.removed_network_ids.empty() ||
                !last.removed_stable_ids.empty())
            {
                std::visit(
                    [&last](const auto& value)
                    {
                        using ItemType = std::decay_t<decltype(value)>;
                        if constexpr (std::is_same_v<ItemType, db::game::network::SnapshotEntity>)
                        {
                            last.entities.pop_back();
                        }
                        else if constexpr (std::is_same_v<ItemType, std::uint32_t>)
                        {
                            last.removed_network_ids.pop_back();
                        }
                        else
                        {
                            last.removed_stable_ids.pop_back();
                        }
                    },
                    item.value);
            }
            db::game::network::Snapshot next;
            next.tick = simulation.tick_count();
            next.acknowledged_input_tick = peers.at(peer_id).acknowledged_input_tick;
            next.sequence = parts.front().sequence;
            append_to(next);
            encoded = db::game::network::encode(next);
            if (!encoded.has_value() || encoded->size() > db::net::kMaxPayloadBytes)
            {
                return false;
            }
            parts.push_back(std::move(next));
            return true;
        };

        for (const auto& entity : entities)
        {
            if (!try_append(SnapshotItem{entity}))
            {
                ++stats.snapshot_send_failures;
                return false;
            }
        }
        for (const auto id : removed_network_ids)
        {
            if (!try_append(SnapshotItem{id}))
            {
                ++stats.snapshot_send_failures;
                return false;
            }
        }
        for (const auto id : removed_stable_ids)
        {
            if (!try_append(SnapshotItem{id}))
            {
                ++stats.snapshot_send_failures;
                return false;
            }
        }
        if (parts.size() > std::numeric_limits<std::uint8_t>::max())
        {
            ++stats.snapshot_send_failures;
            return false;
        }
        const auto part_count = static_cast<std::uint8_t>(parts.size());
        bool all_sent = true;
        for (std::size_t index = 0; index < parts.size(); ++index)
        {
            parts[index].part_index = static_cast<std::uint8_t>(index);
            parts[index].part_count = part_count;
            const auto encoded = db::game::network::encode(parts[index]);
            if (!encoded.has_value() || encoded->size() > db::net::kMaxPayloadBytes ||
                !transport->send(peer_id, *encoded, db::net::Delivery::Unreliable))
            {
                ++stats.snapshot_send_failures;
                all_sent = false;
                continue;
            }
            ++stats.snapshot_parts_sent;
        }
        if (all_sent)
        {
            ++stats.snapshots_sent;
        }
        return all_sent;
    }

    std::int32_t configured_interest_radius{3};
};

NetworkServer::NetworkServer(db::sim::Simulation& simulation,
                             std::unique_ptr<db::net::ITransport> transport,
                             std::string scene_name,
                             std::size_t max_players,
                             std::int32_t interest_radius_chunks)
    : impl_(std::make_unique<Impl>(simulation,
                                   std::move(transport),
                                   std::move(scene_name),
                                   max_players,
                                   interest_radius_chunks))
{
    impl_->configured_interest_radius = std::max<std::int32_t>(0, interest_radius_chunks);
}

NetworkServer::~NetworkServer() = default;

bool NetworkServer::start(std::uint16_t port)
{
    if (impl_ == nullptr || impl_->transport == nullptr || impl_->started)
    {
        return false;
    }
    if (!impl_->prepare_scene_transfer())
    {
        return false;
    }
    impl_->started = impl_->transport->listen(port, impl_->max_players);
    return impl_->started;
}

void NetworkServer::pump(std::uint64_t now_ms)
{
    if (impl_ != nullptr)
    {
        impl_->pump(now_ms);
    }
}

bool NetworkServer::fixed_tick()
{
    return impl_ != nullptr && impl_->fixed_tick();
}

void NetworkServer::flush()
{
    if (impl_ != nullptr && impl_->transport != nullptr && impl_->started)
    {
        impl_->transport->flush();
    }
}

std::size_t NetworkServer::peer_count() const noexcept
{
    return impl_ == nullptr ? 0 : impl_->peers.size();
}

std::size_t NetworkServer::player_count() const noexcept
{
    return impl_ == nullptr ? 0 : impl_->player_count_value();
}

const NetworkServerStats& NetworkServer::stats() const noexcept
{
    static const NetworkServerStats empty{};
    return impl_ == nullptr ? empty : impl_->stats;
}

std::uint64_t NetworkServer::violation_count() const noexcept
{
    return stats().protocol_violations;
}

std::uint64_t NetworkServer::timeout_count() const noexcept
{
    return stats().timeouts;
}

std::uint64_t NetworkServer::snapshot_count() const noexcept
{
    return stats().snapshots_sent;
}
} // namespace db::game::server
