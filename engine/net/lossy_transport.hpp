#pragma once

#include "net/transport.hpp"

#include <cstdint>
#include <functional>
#include <memory>

namespace db::net
{
struct LossyTransportConfig
{
    std::uint32_t seed = 1;
    // Integer percentages in the inclusive range [0, 100].
    std::uint8_t loss_percent = 0;
    std::uint8_t duplicate_percent = 0;
    std::uint8_t reorder_percent = 0;
    // Preserve reliable delivery while still applying configured propagation delay.
    bool preserve_reliable_delivery = false;
    // Each accepted copy receives a uniform delay in [min_delay_ms, max_delay_ms].
    std::uint64_t min_delay_ms = 0;
    std::uint64_t max_delay_ms = 0;
    // A selected reordered copy gets at least this much additional delay. If this
    // is zero, equal-time reordered copies are emitted newest-first.
    std::uint64_t reorder_delay_ms = 0;
    // If supplied, this is the simulation clock. Otherwise poll() advances an
    // internal clock by poll_step_ms after each poll; neither mode sleeps.
    std::function<std::uint64_t()> now_ms;
    std::uint64_t poll_step_ms = 1;
};

class LossyTransport final : public ITransport
{
  public:
    LossyTransport(std::unique_ptr<ITransport> inner, LossyTransportConfig config = {});
    ~LossyTransport() override;
    LossyTransport(const LossyTransport&) = delete;
    LossyTransport& operator=(const LossyTransport&) = delete;
    LossyTransport(LossyTransport&&) = delete;
    LossyTransport& operator=(LossyTransport&&) = delete;

    bool listen(std::uint16_t port, std::size_t max_peers) override;
    bool connect(const std::string& host, std::uint16_t port) override;
    bool send(PeerId peer, std::span<const std::uint8_t> payload, Delivery delivery) override;
    std::vector<TransportEvent> poll() override;
    void disconnect(PeerId peer) override;
    void disconnect_all() override;
    void flush() override;

    [[nodiscard]] std::uint64_t simulation_time_ms() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace db::net
