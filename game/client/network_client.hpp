#pragma once

#include "net/transport.hpp"
#include "shared/network_protocol.hpp"
#include "sim/simulation.hpp"

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace db::game::network
{
struct NetworkStats
{
    double ping_ms{0.0};
    double bytes_per_second_in{0.0};
    double bytes_per_second_out{0.0};
    double snapshot_loss{0.0};
    double server_tick_offset{0.0};
    std::uint64_t server_tick{0};
    std::uint64_t client_tick{0};
    std::uint64_t prediction_corrections{0};
    std::size_t interest_count{0};
    double polls_per_second{0.0};
    double poll_ms{0.0};
    double prediction_ms{0.0};
    double reconcile_ms{0.0};
};

class NetworkClient final
{
  public:
    NetworkClient(db::sim::Simulation& simulation,
                  std::unique_ptr<db::net::ITransport> transport,
                  std::string player_name,
                  std::string scene_name);
    ~NetworkClient();

    NetworkClient(const NetworkClient&) = delete;
    NetworkClient& operator=(const NetworkClient&) = delete;
    NetworkClient(NetworkClient&&) = delete;
    NetworkClient& operator=(NetworkClient&&) = delete;

    [[nodiscard]] bool connect(const std::string& host, std::uint16_t port);
    void pump(std::uint64_t now_ms);
    [[nodiscard]] bool fixed_tick(const db::game::InputCommand& command);
    void resynchronize_prediction();
    void update_remote_render(std::uint64_t now_ms);
    void shutdown();

    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] bool ready() const noexcept;
    [[nodiscard]] db::sim::World::Entity local_player() const noexcept;
    [[nodiscard]] std::optional<db::game::Vec3> authoritative_local_position() const noexcept;
    [[nodiscard]] db::game::Vec3 render_correction() const noexcept;
    [[nodiscard]] const std::string& error() const noexcept;
    [[nodiscard]] const NetworkStats& stats() const noexcept;

  private:
    struct SentCommand
    {
        db::game::InputCommand command{};
        std::uint64_t sent_ms{0};
        bool has_sent{false};
    };

    struct RemoteSample
    {
        std::uint64_t tick{0};
        db::game::Transform transform{};
        db::game::Vec3 velocity{};
    };

    struct RemoteEntity
    {
        db::sim::World::Entity entity{entt::null};
        std::deque<RemoteSample> history;
    };

    void handle_event(const db::net::TransportEvent& event, std::uint64_t now_ms);
    void handle_message(const db::net::TransportEvent& event,
                        const Message& message,
                        std::uint64_t now_ms);
    void handle_welcome(const Welcome& welcome, std::uint64_t now_ms);
    void handle_scene_chunk(const SceneChunk& chunk, std::uint64_t now_ms);
    void apply_authoritative_scene(std::uint64_t now_ms);
    void handle_snapshot(const Snapshot& snapshot, std::uint64_t now_ms);
    void reconcile_local(const SnapshotEntity& entity,
                         std::uint64_t acknowledged_tick,
                         std::uint64_t now_ms);
    void update_remote_entity(const SnapshotEntity& entity, std::uint64_t tick);
    void remove_remote_entity(std::uint32_t network_id);
    void remove_all_remote_entities();
    void fail(std::string message, bool disconnect_transport = true);
    [[nodiscard]] bool send_message(const Message& message, db::net::Delivery delivery);
    [[nodiscard]] std::uint64_t estimated_server_tick(std::uint64_t now_ms) const noexcept;
    void update_rates(std::uint64_t now_ms) noexcept;

    db::sim::Simulation& simulation_;
    std::unique_ptr<db::net::ITransport> transport_;
    std::string player_name_;
    std::string scene_name_;
    std::string error_;
    NetworkStats stats_{};
    db::net::PeerId peer_{0};
    db::sim::World::Entity local_player_{entt::null};
    std::uint32_t local_network_id_{0};
    std::optional<db::game::Vec3> authoritative_local_position_;
    std::uint64_t next_network_tick_{0};
    std::uint64_t last_receive_ms_{0};
    std::uint64_t connect_started_ms_{0};
    std::uint64_t last_snapshot_ms_{0};
    std::uint64_t last_snapshot_tick_{0};
    std::uint64_t last_acknowledged_tick_{0};
    std::uint64_t last_rate_update_ms_{0};
    std::uint64_t last_poll_rate_ms_{0};
    std::uint64_t polls_in_window_{0};
    std::uint64_t current_time_ms_{0};
    std::uint64_t welcome_server_tick_{0};
    std::uint64_t scene_hash_{0};
    std::uint64_t rate_bytes_in_{0};
    std::uint64_t rate_bytes_out_{0};
    std::uint64_t received_snapshots_{0};
    std::uint64_t lost_snapshots_{0};
    std::uint32_t last_snapshot_sequence_{0};
    std::uint32_t scene_transfer_id_{0};
    std::uint32_t scene_byte_count_{0};
    std::uint16_t scene_chunk_count_{0};
    std::size_t scene_received_bytes_{0};
    std::vector<std::uint8_t> scene_data_;
    std::vector<bool> scene_received_chunks_;
    bool have_snapshot_sequence_{false};
    bool have_tick_offset_{false};
    bool have_welcome_{false};
    bool connected_{false};
    bool ready_{false};
    bool shutting_down_{false};
    bool connect_clock_started_{false};
    std::deque<SentCommand> command_history_;
    std::unordered_map<std::uint32_t, RemoteEntity> remote_entities_;
    std::unordered_set<std::uint64_t> visible_static_ids_;
    db::game::Vec3 render_correction_{};
    db::game::Vec3 correction_start_{};
    std::uint64_t correction_started_ms_{0};
    bool correction_active_{false};
};
} // namespace db::game::network
