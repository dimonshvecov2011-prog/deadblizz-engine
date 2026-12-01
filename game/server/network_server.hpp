#pragma once

#include "net/transport.hpp"
#include "sim/chunks.hpp"
#include "sim/simulation.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace db::game::server
{
struct NetworkServerStats
{
    std::uint64_t protocol_violations{0};
    std::uint64_t timeouts{0};
    std::uint64_t snapshots_sent{0};
    std::uint64_t snapshot_parts_sent{0};
    std::uint64_t snapshot_send_failures{0};
    std::uint64_t inputs_received{0};
    std::uint64_t rejected_connections{0};
};

class NetworkServer final
{
  public:
    NetworkServer(db::sim::Simulation& simulation,
                  std::unique_ptr<db::net::ITransport> transport,
                  std::string scene_name,
                  std::size_t max_players = 16,
                  std::int32_t interest_radius_chunks = 3);
    ~NetworkServer();

    NetworkServer(const NetworkServer&) = delete;
    NetworkServer& operator=(const NetworkServer&) = delete;
    NetworkServer(NetworkServer&&) = delete;
    NetworkServer& operator=(NetworkServer&&) = delete;

    [[nodiscard]] bool start(std::uint16_t port);
    void pump(std::uint64_t now_ms);
    [[nodiscard]] bool fixed_tick();
    void flush();

    [[nodiscard]] std::size_t peer_count() const noexcept;
    [[nodiscard]] std::size_t player_count() const noexcept;
    [[nodiscard]] const NetworkServerStats& stats() const noexcept;
    [[nodiscard]] std::uint64_t violation_count() const noexcept;
    [[nodiscard]] std::uint64_t timeout_count() const noexcept;
    [[nodiscard]] std::uint64_t snapshot_count() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace db::game::server
