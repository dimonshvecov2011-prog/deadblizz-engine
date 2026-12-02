#include "client/network_client.hpp"

#include "sim/tick_rate.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

namespace db::game::network
{
namespace
{
constexpr std::uint64_t kPeerTimeoutMs = 5000;
constexpr std::uint64_t kSnapshotIntervalTicks = 3;
constexpr std::uint64_t kHistoryCapacity = 512;
constexpr std::size_t kRemoteHistoryCapacity = 64;
constexpr std::size_t kMaxRemoteEntities = 256;
constexpr std::uint64_t kCorrectionDurationMs = 100;
constexpr std::uint64_t kMaxExtrapolationTicks = 6;
constexpr float kMeaningfulPositionErrorSquared = 0.0004F;
constexpr float kMeaningfulVelocityErrorSquared = 0.0025F;
constexpr double kTwoPi = 2.0 * std::numbers::pi_v<double>;

[[nodiscard]] float squared_length(const Vec3& value) noexcept
{
    return value.x * value.x + value.y * value.y + value.z * value.z;
}

[[nodiscard]] Vec3 subtract(const Vec3& left, const Vec3& right) noexcept
{
    return {left.x - right.x, left.y - right.y, left.z - right.z};
}

[[nodiscard]] Vec3 add(const Vec3& left, const Vec3& right) noexcept
{
    return {left.x + right.x, left.y + right.y, left.z + right.z};
}

[[nodiscard]] Vec3 scale(const Vec3& value, float amount) noexcept
{
    return {value.x * amount, value.y * amount, value.z * amount};
}

[[nodiscard]] Vec3 interpolate_vec3(const Vec3& from, const Vec3& to, float alpha) noexcept
{
    return {from.x + (to.x - from.x) * alpha,
            from.y + (to.y - from.y) * alpha,
            from.z + (to.z - from.z) * alpha};
}

[[nodiscard]] Transform
interpolate_transform(const Transform& from, const Transform& to, float alpha) noexcept
{
    Transform result;
    result.position = interpolate_vec3(from.position, to.position, alpha);
    result.rotation = interpolate_vec3(from.rotation, to.rotation, alpha);
    const float yaw_delta = static_cast<float>(
        std::remainder(static_cast<double>(to.rotation.y - from.rotation.y), kTwoPi));
    result.rotation.y = from.rotation.y + yaw_delta * alpha;
    result.scale = interpolate_vec3(from.scale, to.scale, alpha);
    return result;
}

[[nodiscard]] bool valid_input(const InputCommand& command) noexcept
{
    return std::isfinite(command.move_x) && std::isfinite(command.move_z) &&
           std::isfinite(command.aim_yaw) && command.move_x >= -1.0F && command.move_x <= 1.0F &&
           command.move_z >= -1.0F && command.move_z <= 1.0F && command.aim_yaw >= 0.0F &&
           static_cast<double>(command.aim_yaw) < kTwoPi &&
           (command.buttons & ~KNOWN_INPUT_BUTTON_BITS) == 0;
}
} // namespace

NetworkClient::NetworkClient(db::sim::Simulation& simulation,
                             std::unique_ptr<db::net::ITransport> transport,
                             std::string player_name,
                             std::string scene_name)
    : simulation_(simulation), transport_(std::move(transport)),
      player_name_(std::move(player_name)), scene_name_(std::move(scene_name))
{
}

NetworkClient::~NetworkClient()
{
    shutdown();
}

bool NetworkClient::connect(const std::string& host, std::uint16_t port)
{
    if (transport_ == nullptr)
    {
        error_ = "NetworkClient has no transport";
        return false;
    }
    if (connected_ || ready_)
    {
        error_ = "NetworkClient is already connected";
        return false;
    }
    if (player_name_.size() > MAX_PLAYER_NAME_BYTES || scene_name_.size() > MAX_SCENE_NAME_BYTES)
    {
        error_ = "Player or scene name exceeds the protocol limit";
        return false;
    }

    error_.clear();
    peer_ = 0;
    connected_ = false;
    ready_ = false;
    shutting_down_ = false;
    connect_started_ms_ = 0;
    connect_clock_started_ = false;
    last_receive_ms_ = 0;
    last_snapshot_ms_ = 0;
    command_history_.clear();
    authoritative_local_position_.reset();
    scene_data_.clear();
    scene_received_chunks_.clear();
    scene_received_bytes_ = 0;
    scene_transfer_id_ = 0;
    scene_chunk_count_ = 0;
    scene_byte_count_ = 0;
    scene_hash_ = 0;
    welcome_server_tick_ = 0;
    have_welcome_ = false;
    current_time_ms_ = 0;
    have_snapshot_sequence_ = false;
    received_snapshots_ = 0;
    lost_snapshots_ = 0;
    stats_ = {};
    have_tick_offset_ = false;
    if (!transport_->connect(host, port))
    {
        error_ = "Transport connection attempt failed";
        return false;
    }
    return true;
}

void NetworkClient::pump(std::uint64_t now_ms)
{
    current_time_ms_ = now_ms;
    stats_.client_tick = simulation_.tick_count();
    update_rates(now_ms);
    if (transport_ == nullptr || shutting_down_)
    {
        return;
    }

    const auto poll_started = std::chrono::steady_clock::now();
    const auto events = transport_->poll();
    ++polls_in_window_;
    if (last_poll_rate_ms_ == 0)
    {
        last_poll_rate_ms_ = now_ms;
    }
    else if (now_ms > last_poll_rate_ms_ && now_ms - last_poll_rate_ms_ >= 1000)
    {
        stats_.polls_per_second = static_cast<double>(polls_in_window_) * 1000.0 /
                                  static_cast<double>(now_ms - last_poll_rate_ms_);
        polls_in_window_ = 0;
        last_poll_rate_ms_ = now_ms;
    }
    for (const auto& event : events)
    {
        handle_event(event, now_ms);
    }

    stats_.poll_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - poll_started)
            .count();
    if (!connected_ && error_.empty())
    {
        if (!connect_clock_started_)
        {
            connect_started_ms_ = now_ms;
            connect_clock_started_ = true;
        }
        else if (now_ms >= connect_started_ms_ && now_ms - connect_started_ms_ >= kPeerTimeoutMs)
        {
            fail("Connection timed out before the transport connected");
        }
    }
    else if (connected_ && now_ms >= last_receive_ms_ &&
             now_ms - last_receive_ms_ >= kPeerTimeoutMs)
    {
        fail("Connection timed out while waiting for server traffic");
    }

    stats_.client_tick = simulation_.tick_count();
}

bool NetworkClient::fixed_tick(const InputCommand& command)
{
    if (!ready_ || !simulation_.world().valid(local_player_) || !valid_input(command))
    {
        return false;
    }
    if (next_network_tick_ == std::numeric_limits<std::uint64_t>::max())
    {
        fail("Client input tick counter exhausted");
        return false;
    }

    InputCommand network_command = command;
    network_command.tick = next_network_tick_++;
    InputCommand local_command = command;
    local_command.tick = simulation_.tick_count();
    const auto prediction_started = std::chrono::steady_clock::now();
    const bool ticked = simulation_.tick(local_command);
    stats_.prediction_ms = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - prediction_started)
                               .count();
    if (!ticked)
    {
        fail("Simulation rejected a local prediction tick", false);
        return false;
    }
    stats_.client_tick = simulation_.tick_count();

    command_history_.push_back({network_command, 0, false});
    while (command_history_.size() > kHistoryCapacity)
    {
        command_history_.pop_front();
    }

    Input input;
    const std::size_t first = command_history_.size() > 3 ? command_history_.size() - 3 : 0;
    for (std::size_t index = first; index < command_history_.size(); ++index)
    {
        input.commands.push_back(command_history_[index].command);
    }
    const std::uint64_t now_ms = current_time_ms_;
    if (!send_message(Message{std::move(input)}, db::net::Delivery::Unreliable))
    {
        fail("Could not send client input");
        return false;
    }
    for (std::size_t index = first; index < command_history_.size(); ++index)
    {
        command_history_[index].sent_ms = now_ms;
        command_history_[index].has_sent = true;
    }
    return true;
}

void NetworkClient::resynchronize_prediction()
{
    if (!ready_ || !authoritative_local_position_.has_value() ||
        !simulation_.world().valid(local_player_))
    {
        return;
    }
    auto& world = simulation_.world();
    const auto current = simulation_.physics().character_state(local_player_);
    if (!current.has_value())
    {
        return;
    }
    const db::sim::PhysicsWorld::CharacterState authoritative{
        *authoritative_local_position_, current->velocity, current->grounded};
    if (!simulation_.physics().set_character_state(local_player_, authoritative))
    {
        return;
    }
    world.get<Transform>(local_player_).position = authoritative.position;
    world.get<db::game::PreviousTransform>(local_player_).value =
        world.get<Transform>(local_player_);
    for (const auto& sent : command_history_)
    {
        if (sent.command.tick > last_acknowledged_tick_)
        {
            const db::sim::EntityInput input{local_player_, sent.command};
            simulation_.physics().step(world,
                                       std::span<const db::sim::EntityInput>(&input, 1),
                                       static_cast<float>(db::sim::FIXED_DELTA_TIME));
        }
    }
    const auto replayed = simulation_.physics().character_state(local_player_);
    if (replayed.has_value())
    {
        world.get<Transform>(local_player_).position = replayed->position;
        world.get<db::game::PreviousTransform>(local_player_).value =
            world.get<Transform>(local_player_);
    }
    render_correction_ = {};
    correction_active_ = false;
}

void NetworkClient::update_remote_render(std::uint64_t now_ms)
{
    if (correction_active_)
    {
        const std::uint64_t elapsed =
            now_ms >= correction_started_ms_ ? now_ms - correction_started_ms_ : 0;
        if (elapsed >= kCorrectionDurationMs)
        {
            render_correction_ = {};
            correction_active_ = false;
        }
        else
        {
            const float remaining =
                1.0F - static_cast<float>(elapsed) / static_cast<float>(kCorrectionDurationMs);
            render_correction_ = scale(correction_start_, remaining);
        }
    }

    if (!have_snapshot_sequence_ || remote_entities_.empty())
    {
        stats_.interest_count = remote_entities_.size() + visible_static_ids_.size();
        return;
    }
    const std::uint64_t estimated_tick = estimated_server_tick(now_ms);
    const std::uint64_t delay_ticks = 2 * kSnapshotIntervalTicks;
    const std::uint64_t target_tick =
        estimated_tick > delay_ticks ? estimated_tick - delay_ticks : 0;
    const double tick_seconds = db::sim::FIXED_DELTA_TIME;

    for (auto& [network_id, remote] : remote_entities_)
    {
        static_cast<void>(network_id);
        if (!simulation_.world().valid(remote.entity) || remote.history.empty() ||
            !simulation_.world().has<Transform>(remote.entity) ||
            !simulation_.world().has<db::game::PreviousTransform>(remote.entity))
        {
            continue;
        }

        Transform desired = remote.history.front().transform;
        const auto& history = remote.history;
        bool interpolated = false;
        for (std::size_t index = 1; index < history.size(); ++index)
        {
            if (target_tick <= history[index].tick)
            {
                const auto& before = history[index - 1];
                const auto& after = history[index];
                if (target_tick <= before.tick)
                {
                    desired = before.transform;
                    interpolated = true;
                    break;
                }
                const std::uint64_t span = after.tick - before.tick;
                const float alpha = span == 0 ? 1.0F
                                              : static_cast<float>(target_tick - before.tick) /
                                                    static_cast<float>(span);
                desired = interpolate_transform(before.transform, after.transform, alpha);
                interpolated = true;
                break;
            }
        }
        if (!interpolated)
        {
            const auto& newest = history.back();
            desired = newest.transform;
            if (target_tick > newest.tick)
            {
                const std::uint64_t ticks_ahead =
                    std::min(target_tick - newest.tick, kMaxExtrapolationTicks);
                const float elapsed =
                    static_cast<float>(static_cast<double>(ticks_ahead) * tick_seconds);
                desired.position = add(desired.position, scale(newest.velocity, elapsed));
            }
        }

        auto& world = simulation_.world();
        world.get<db::game::PreviousTransform>(remote.entity).value =
            world.get<Transform>(remote.entity);
        world.get<Transform>(remote.entity) = desired;
    }
    stats_.interest_count = remote_entities_.size() + visible_static_ids_.size();
}

void NetworkClient::shutdown()
{
    if (transport_ == nullptr || shutting_down_)
    {
        return;
    }
    shutting_down_ = true;
    if (connected_ && ready_)
    {
        const auto packet = encode(Message{Disconnect{0, "Client shutdown"}});
        if (packet.has_value())
        {
            static_cast<void>(transport_->send(peer_, *packet, db::net::Delivery::Reliable));
            transport_->flush();
        }
    }
    if (connected_)
    {
        transport_->disconnect(peer_);
        transport_->flush();
    }
    connected_ = false;
    ready_ = false;
    peer_ = 0;
    remove_all_remote_entities();
}

bool NetworkClient::connected() const noexcept
{
    return connected_;
}

bool NetworkClient::ready() const noexcept
{
    return ready_;
}

db::sim::World::Entity NetworkClient::local_player() const noexcept
{
    return local_player_;
}

std::optional<Vec3> NetworkClient::authoritative_local_position() const noexcept
{
    return authoritative_local_position_;
}

Vec3 NetworkClient::render_correction() const noexcept
{
    return render_correction_;
}

const std::string& NetworkClient::error() const noexcept
{
    return error_;
}

const NetworkStats& NetworkClient::stats() const noexcept
{
    return stats_;
}

void NetworkClient::handle_event(const db::net::TransportEvent& event, std::uint64_t now_ms)
{
    if (event.type == db::net::EventType::Connected)
    {
        if (connected_)
        {
            if (event.peer != peer_)
            {
                transport_->disconnect(event.peer);
            }
            return;
        }
        peer_ = event.peer;
        connected_ = true;
        last_receive_ms_ = now_ms;
        connect_started_ms_ = now_ms;
        connect_clock_started_ = true;
        const Hello hello{PROTOCOL_VERSION, player_name_};
        if (!send_message(Message{hello}, db::net::Delivery::Reliable))
        {
            fail("Could not send the reliable Hello message");
        }
        return;
    }

    if (event.peer != peer_ || !connected_)
    {
        return;
    }
    if (event.type == db::net::EventType::Disconnected)
    {
        connected_ = false;
        ready_ = false;
        if (error_.empty())
        {
            error_ = "Disconnected from server";
        }
        remove_all_remote_entities();
        return;
    }

    rate_bytes_in_ += static_cast<std::uint64_t>(event.payload.size());
    last_receive_ms_ = now_ms;
    if (event.payload.size() > db::net::kMaxPayloadBytes || event.payload.size() > MAX_PACKET_BYTES)
    {
        fail("Received packet exceeds the protocol size limit");
        return;
    }
    const DecodeResult decoded = decode(event.payload);
    if (!decoded)
    {
        fail("Malformed network packet: " + decoded.error);
        return;
    }
    handle_message(event, *decoded.message, now_ms);
}

void NetworkClient::handle_message(const db::net::TransportEvent& event,
                                   const Message& message,
                                   std::uint64_t now_ms)
{
    std::visit(
        [this, &event, now_ms](const auto& value)
        {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, Welcome>)
            {
                if (event.channel != db::net::kReliableChannel || ready_)
                {
                    fail("Unexpected Welcome message or channel");
                    return;
                }
                handle_welcome(value, now_ms);
            }
            else if constexpr (std::is_same_v<T, SceneChunk>)
            {
                if (event.channel != db::net::kReliableChannel || !have_welcome_ || ready_)
                {
                    fail("Unexpected scene chunk or delivery channel");
                    return;
                }
                handle_scene_chunk(value, now_ms);
            }
            else if constexpr (std::is_same_v<T, Snapshot>)
            {
                if (event.channel != db::net::kUnreliableChannel)
                {
                    fail("Unexpected Snapshot message or channel");
                    return;
                }
                if (!ready_)
                {
                    return;
                }
                handle_snapshot(value, now_ms);
            }
            else if constexpr (std::is_same_v<T, Disconnect>)
            {
                if (event.channel != db::net::kReliableChannel)
                {
                    fail("Disconnect message arrived on the wrong channel");
                    return;
                }
                error_ = value.message.empty() ? "Server disconnected the client" : value.message;
                if (transport_ != nullptr)
                {
                    transport_->disconnect(peer_);
                    transport_->flush();
                }
                connected_ = false;
                ready_ = false;
                peer_ = 0;
                remove_all_remote_entities();
            }
            else
            {
                fail("Received a client-only message from the server");
            }
        },
        message);
}

void NetworkClient::handle_welcome(const Welcome& welcome, std::uint64_t now_ms)
{
    if (welcome.version != PROTOCOL_VERSION || welcome.player_network_id == 0 ||
        welcome.scene_name.empty() || welcome.scene_chunk_count == 0 ||
        welcome.scene_byte_count == 0 || welcome.scene_byte_count > MAX_SCENE_TRANSFER_BYTES ||
        welcome.scene_transfer_id == 0 || welcome.scene_hash == 0)
    {
        fail("Welcome message contains invalid authoritative scene metadata");
        return;
    }

    local_network_id_ = welcome.player_network_id;
    welcome_server_tick_ = welcome.server_tick;
    scene_transfer_id_ = welcome.scene_transfer_id;
    scene_chunk_count_ = welcome.scene_chunk_count;
    scene_byte_count_ = welcome.scene_byte_count;
    scene_hash_ = welcome.scene_hash;
    scene_data_.resize(scene_byte_count_);
    scene_received_chunks_.assign(scene_chunk_count_, false);
    have_welcome_ = true;
    last_receive_ms_ = now_ms;
}

void NetworkClient::handle_scene_chunk(const SceneChunk& chunk, std::uint64_t now_ms)
{
    if (chunk.transfer_id != scene_transfer_id_ || chunk.count != scene_chunk_count_ ||
        chunk.total_bytes != scene_byte_count_ || chunk.scene_hash != scene_hash_ ||
        chunk.index >= scene_received_chunks_.size())
    {
        fail("Scene chunk metadata does not match Welcome");
        return;
    }
    const std::size_t offset = static_cast<std::size_t>(chunk.index) * MAX_SCENE_CHUNK_BYTES;
    if (offset > scene_data_.size() || chunk.bytes.size() > scene_data_.size() - offset)
    {
        fail("Scene chunk exceeds the declared scene size");
        return;
    }
    if (scene_received_chunks_[chunk.index])
    {
        if (!std::equal(chunk.bytes.begin(),
                        chunk.bytes.end(),
                        scene_data_.begin() + static_cast<std::ptrdiff_t>(offset)))
        {
            fail("Conflicting duplicate scene chunk");
        }
        return;
    }
    std::copy(chunk.bytes.begin(),
              chunk.bytes.end(),
              scene_data_.begin() + static_cast<std::ptrdiff_t>(offset));
    scene_received_chunks_[chunk.index] = true;
    scene_received_bytes_ += chunk.bytes.size();
    last_receive_ms_ = now_ms;
    if (scene_received_bytes_ == scene_data_.size() &&
        std::all_of(scene_received_chunks_.begin(),
                    scene_received_chunks_.end(),
                    [](bool value) { return value; }))
    {
        apply_authoritative_scene(now_ms);
    }
}

void NetworkClient::apply_authoritative_scene(std::uint64_t now_ms)
{
    const std::string serialized(scene_data_.begin(), scene_data_.end());
    const auto scene = db::sim::parse_scene(serialized);
    if (!scene)
    {
        fail("Could not parse authoritative scene: " + scene.error());
        return;
    }
    if (db::sim::scene_hash(scene.value()) != scene_hash_)
    {
        fail("Authoritative scene hash does not match its transfer metadata");
        return;
    }
    std::string scene_error;
    if (!simulation_.replace_scene(scene.value(), &scene_error))
    {
        fail("Could not apply authoritative scene: " + scene_error);
        return;
    }

    Vec3 spawn{};
    const auto existing_player = simulation_.player_entity();
    if (simulation_.world().valid(existing_player) &&
        simulation_.world().has<Transform>(existing_player))
    {
        spawn = simulation_.world().get<Transform>(existing_player).position;
    }
    else
    {
        spawn.y = 0.9F;
    }
    local_player_ = simulation_.add_network_player(local_network_id_, spawn, player_name_);
    if (local_player_ == entt::null)
    {
        fail("Simulation could not create or register the local network player");
        return;
    }

    const std::uint64_t handshake_elapsed_ms =
        now_ms > connect_started_ms_ ? now_ms - connect_started_ms_ : 0;
    const auto elapsed_server_ticks = static_cast<std::uint64_t>(
        static_cast<double>(handshake_elapsed_ms) / (db::sim::FIXED_DELTA_TIME * 1000.0));
    next_network_tick_ =
        welcome_server_tick_ > std::numeric_limits<std::uint64_t>::max() - elapsed_server_ticks
            ? std::numeric_limits<std::uint64_t>::max()
            : welcome_server_tick_ + elapsed_server_ticks;
    stats_.server_tick = welcome_server_tick_;
    stats_.client_tick = simulation_.tick_count();
    last_acknowledged_tick_ = welcome_server_tick_ == 0 ? 0 : welcome_server_tick_ - 1;
    last_receive_ms_ = now_ms;
    ready_ = true;
}

void NetworkClient::handle_snapshot(const Snapshot& snapshot, std::uint64_t now_ms)
{
    if (have_snapshot_sequence_)
    {
        const std::uint32_t difference = snapshot.sequence - last_snapshot_sequence_;
        if (difference >= 0x80000000U)
        {
            return;
        }
        if (difference != 0 && difference < 0x80000000U)
        {
            if (difference > 1)
            {
                lost_snapshots_ += static_cast<std::uint64_t>(difference - 1U);
            }
            last_snapshot_sequence_ = snapshot.sequence;
            ++received_snapshots_;
        }
    }
    else
    {
        have_snapshot_sequence_ = true;
        last_snapshot_sequence_ = snapshot.sequence;
        ++received_snapshots_;
    }
    const std::uint64_t total_snapshots = received_snapshots_ + lost_snapshots_;
    stats_.snapshot_loss = total_snapshots == 0 ? 0.0
                                                : static_cast<double>(lost_snapshots_) /
                                                      static_cast<double>(total_snapshots);

    stats_.server_tick = std::max(stats_.server_tick, snapshot.tick);
    if (snapshot.tick >= last_snapshot_tick_)
    {
        last_snapshot_tick_ = snapshot.tick;
        last_snapshot_ms_ = now_ms;
    }

    if (snapshot.acknowledged_input_tick > last_acknowledged_tick_)
    {
        const auto acknowledged = std::find_if(
            command_history_.rbegin(),
            command_history_.rend(),
            [&snapshot](const SentCommand& sent)
            { return sent.command.tick <= snapshot.acknowledged_input_tick && sent.has_sent; });
        if (acknowledged != command_history_.rend() && now_ms >= acknowledged->sent_ms)
        {
            stats_.ping_ms = static_cast<double>(now_ms - acknowledged->sent_ms);
        }
        last_acknowledged_tick_ = snapshot.acknowledged_input_tick;
    }

    const double half_rtt_ticks = stats_.ping_ms * 0.5 / (db::sim::FIXED_DELTA_TIME * 1000.0);
    const double estimated_server_tick_at_receive =
        static_cast<double>(snapshot.tick) + half_rtt_ticks;
    const double observed_offset =
        estimated_server_tick_at_receive - static_cast<double>(simulation_.tick_count());
    if (std::isfinite(observed_offset))
    {
        stats_.server_tick_offset = have_tick_offset_
                                        ? stats_.server_tick_offset * 0.8 + observed_offset * 0.2
                                        : observed_offset;
        have_tick_offset_ = true;
    }

    for (const auto& entity : snapshot.entities)
    {
        if ((entity.network_id != 0 && ((entity.flags & 0x01U) == 0 || entity.stable_id != 0)) ||
            (entity.network_id == 0 && ((entity.flags & 0x01U) != 0 || entity.stable_id == 0)))
        {
            fail("Snapshot entity has inconsistent network identity flags");
            return;
        }
        if (entity.network_id == local_network_id_)
        {
            const auto reconcile_started = std::chrono::steady_clock::now();
            reconcile_local(entity, snapshot.acknowledged_input_tick, now_ms);
            stats_.reconcile_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - reconcile_started)
                                      .count();
        }
        else if (entity.network_id != 0)
        {
            update_remote_entity(entity, snapshot.tick);
        }
        else
        {
            const auto found_entity = simulation_.world().find(entity.stable_id);
            if (found_entity != entt::null && simulation_.world().valid(found_entity) &&
                simulation_.world().has<Transform>(found_entity))
            {
                auto& world = simulation_.world();
                if (world.has<db::game::PreviousTransform>(found_entity))
                {
                    world.get<db::game::PreviousTransform>(found_entity).value =
                        world.get<Transform>(found_entity);
                }
                else
                {
                    world.emplace<db::game::PreviousTransform>(
                        found_entity,
                        db::game::PreviousTransform{world.get<Transform>(found_entity)});
                }
                world.get<Transform>(found_entity) = entity.transform;
                if (world.has<Velocity>(found_entity))
                {
                    world.get<Velocity>(found_entity).value = entity.velocity;
                }
                visible_static_ids_.insert(entity.stable_id);
            }
        }
    }

    for (const std::uint32_t removed_id : snapshot.removed_network_ids)
    {
        if (removed_id != 0 && removed_id != local_network_id_)
        {
            remove_remote_entity(removed_id);
        }
    }
    for (const std::uint64_t removed_id : snapshot.removed_stable_ids)
    {
        if (removed_id != 0)
        {
            // Static scene entities are local scene-owned objects; interest removal only forgets
            // their visibility and must never destroy them.
            visible_static_ids_.erase(removed_id);
        }
    }

    command_history_.erase(
        std::remove_if(command_history_.begin(),
                       command_history_.end(),
                       [&snapshot](const SentCommand& command)
                       { return command.command.tick <= snapshot.acknowledged_input_tick; }),
        command_history_.end());
    stats_.interest_count = remote_entities_.size() + visible_static_ids_.size();
}

void NetworkClient::reconcile_local(const SnapshotEntity& entity,
                                    std::uint64_t acknowledged_tick,
                                    std::uint64_t now_ms)
{
    if (!simulation_.world().valid(local_player_) ||
        !simulation_.world().has<Transform>(local_player_))
    {
        return;
    }
    const auto current_state = simulation_.physics().character_state(local_player_);
    if (!current_state.has_value())
    {
        return;
    }

    const db::sim::PhysicsWorld::CharacterState authoritative{
        entity.transform.position, entity.velocity, (entity.flags & 0x02U) != 0};
    authoritative_local_position_ = authoritative.position;
    const Vec3 position_error = subtract(current_state->position, authoritative.position);
    const Vec3 velocity_error = subtract(current_state->velocity, authoritative.velocity);
    const bool meaningful = squared_length(position_error) > kMeaningfulPositionErrorSquared ||
                            squared_length(velocity_error) > kMeaningfulVelocityErrorSquared ||
                            current_state->grounded != authoritative.grounded;
    if (!meaningful)
    {
        return;
    }

    auto& world = simulation_.world();
    const Vec3 old_visual_position =
        add(world.get<Transform>(local_player_).position, render_correction_);
    if (!simulation_.physics().set_character_state(local_player_, authoritative))
    {
        return;
    }
    world.get<Transform>(local_player_) = entity.transform;
    world.get<db::game::PreviousTransform>(local_player_).value = entity.transform;

    for (const auto& sent : command_history_)
    {
        if (sent.command.tick <= acknowledged_tick)
        {
            continue;
        }
        const db::sim::EntityInput input{local_player_, sent.command};
        simulation_.physics().step(world,
                                   std::span<const db::sim::EntityInput>(&input, 1),
                                   static_cast<float>(db::sim::FIXED_DELTA_TIME));
    }
    const auto replayed_state = simulation_.physics().character_state(local_player_);
    if (replayed_state.has_value())
    {
        world.get<Transform>(local_player_).position = replayed_state->position;
        world.get<Transform>(local_player_).rotation = entity.transform.rotation;
        world.get<db::game::PreviousTransform>(local_player_).value =
            world.get<Transform>(local_player_);
    }

    correction_start_ = subtract(old_visual_position, world.get<Transform>(local_player_).position);
    render_correction_ = correction_start_;
    correction_started_ms_ = now_ms;
    correction_active_ = squared_length(render_correction_) > 0.000001F;
    ++stats_.prediction_corrections;
}

void NetworkClient::update_remote_entity(const SnapshotEntity& entity, std::uint64_t tick)
{
    auto found = remote_entities_.find(entity.network_id);
    if (found == remote_entities_.end())
    {
        if (remote_entities_.size() >= kMaxRemoteEntities)
        {
            return;
        }
        const auto remote_entity = simulation_.world().create();
        if (remote_entity == entt::null)
        {
            return;
        }
        auto& world = simulation_.world();
        world.emplace<Transform>(remote_entity, entity.transform);
        world.emplace<db::game::PreviousTransform>(remote_entity,
                                                   db::game::PreviousTransform{entity.transform});
        world.emplace<MeshRef>(remote_entity, MeshRef{"m3_test_scene.gltf", 2});
        world.get<Name>(remote_entity).value = "Remote Player " + std::to_string(entity.network_id);
        world.emplace<NetworkEntityId>(remote_entity, NetworkEntityId{entity.network_id});
        world.emplace<Velocity>(remote_entity, Velocity{entity.velocity});
        RemoteEntity remote;
        remote.entity = remote_entity;
        found = remote_entities_.emplace(entity.network_id, std::move(remote)).first;
    }
    else if (!simulation_.world().valid(found->second.entity))
    {
        remote_entities_.erase(found);
        update_remote_entity(entity, tick);
        return;
    }

    auto& history = found->second.history;
    const RemoteSample sample{tick, entity.transform, entity.velocity};
    const auto existing =
        std::find_if(history.begin(),
                     history.end(),
                     [tick](const RemoteSample& previous) { return previous.tick == tick; });
    if (existing != history.end())
    {
        *existing = sample;
    }
    else if (history.empty() || tick > history.back().tick)
    {
        history.push_back(sample);
        while (history.size() > kRemoteHistoryCapacity)
        {
            history.pop_front();
        }
    }
    if (simulation_.world().has<Velocity>(found->second.entity))
    {
        simulation_.world().get<Velocity>(found->second.entity).value = entity.velocity;
    }
}

void NetworkClient::remove_remote_entity(std::uint32_t network_id)
{
    const auto found = remote_entities_.find(network_id);
    if (found == remote_entities_.end())
    {
        return;
    }
    const auto entity = found->second.entity;
    auto& world = simulation_.world();
    if (network_id != local_network_id_ && world.valid(entity) &&
        world.has<NetworkEntityId>(entity) &&
        world.get<NetworkEntityId>(entity).value == network_id)
    {
        world.destroy(entity);
    }
    remote_entities_.erase(found);
}

void NetworkClient::remove_all_remote_entities()
{
    std::vector<std::uint32_t> ids;
    ids.reserve(remote_entities_.size());
    for (const auto& [network_id, remote] : remote_entities_)
    {
        static_cast<void>(remote);
        ids.push_back(network_id);
    }
    for (const std::uint32_t network_id : ids)
    {
        remove_remote_entity(network_id);
    }
    visible_static_ids_.clear();
    stats_.interest_count = 0;
}

void NetworkClient::fail(std::string message, bool disconnect_transport)
{
    if (error_.empty())
    {
        error_ = std::move(message);
    }
    const bool was_connected = connected_;
    connected_ = false;
    ready_ = false;
    if (disconnect_transport && was_connected && transport_ != nullptr)
    {
        transport_->disconnect(peer_);
        transport_->flush();
    }
    peer_ = 0;
    remove_all_remote_entities();
}

bool NetworkClient::send_message(const Message& message, db::net::Delivery delivery)
{
    if (transport_ == nullptr || !connected_)
    {
        return false;
    }
    const auto packet = encode(message);
    if (!packet.has_value() || packet->size() > db::net::kMaxPayloadBytes ||
        !transport_->send(peer_, *packet, delivery))
    {
        return false;
    }
    rate_bytes_out_ += static_cast<std::uint64_t>(packet->size());
    transport_->flush();
    return true;
}

std::uint64_t NetworkClient::estimated_server_tick(std::uint64_t now_ms) const noexcept
{
    if (!have_snapshot_sequence_ || now_ms <= last_snapshot_ms_)
    {
        return last_snapshot_tick_;
    }
    const double half_rtt_ticks = stats_.ping_ms * 0.5 / (db::sim::FIXED_DELTA_TIME * 1000.0);
    const double elapsed_ticks =
        static_cast<double>(now_ms - last_snapshot_ms_) / (db::sim::FIXED_DELTA_TIME * 1000.0);
    const double max_increment =
        static_cast<double>(std::numeric_limits<std::uint64_t>::max() - last_snapshot_tick_);
    const double projected = std::min(elapsed_ticks + half_rtt_ticks, max_increment);
    return last_snapshot_tick_ + static_cast<std::uint64_t>(std::max(0.0, projected));
}

void NetworkClient::update_rates(std::uint64_t now_ms) noexcept
{
    if (last_rate_update_ms_ == 0 && now_ms == 0)
    {
        return;
    }
    if (last_rate_update_ms_ == 0)
    {
        last_rate_update_ms_ = now_ms;
        return;
    }
    if (now_ms <= last_rate_update_ms_)
    {
        return;
    }
    const std::uint64_t elapsed = now_ms - last_rate_update_ms_;
    if (elapsed >= 1000)
    {
        const double multiplier = 1000.0 / static_cast<double>(elapsed);
        stats_.bytes_per_second_in = static_cast<double>(rate_bytes_in_) * multiplier;
        stats_.bytes_per_second_out = static_cast<double>(rate_bytes_out_) * multiplier;
        rate_bytes_in_ = 0;
        rate_bytes_out_ = 0;
        last_rate_update_ms_ = now_ms;
    }
}
} // namespace db::game::network
