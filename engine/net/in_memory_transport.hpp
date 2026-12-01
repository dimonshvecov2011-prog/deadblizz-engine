#pragma once

#include "net/transport.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace db::net
{
class InMemoryTransport;

// A process-local broker shared by InMemoryTransport endpoints. It has no socket
// or graphics dependencies and is safe to use from serialized or concurrent calls.
class InMemoryNetwork final
{
  public:
    InMemoryNetwork();
    ~InMemoryNetwork();
    InMemoryNetwork(const InMemoryNetwork&) = delete;
    InMemoryNetwork& operator=(const InMemoryNetwork&) = delete;
    InMemoryNetwork(InMemoryNetwork&&) = delete;
    InMemoryNetwork& operator=(InMemoryNetwork&&) = delete;

  private:
    friend class InMemoryTransport;
    struct Impl;
    std::unique_ptr<Impl> impl_;

    std::uint64_t add_endpoint();
    void remove_endpoint(std::uint64_t endpoint);
    bool listen(std::uint64_t endpoint, std::uint16_t port, std::size_t max_peers);
    bool connect(std::uint64_t endpoint, const std::string& host, std::uint16_t port);
    bool send(std::uint64_t endpoint,
              PeerId peer,
              std::span<const std::uint8_t> payload,
              Delivery delivery);
    std::vector<TransportEvent> poll(std::uint64_t endpoint);
    void disconnect(std::uint64_t endpoint, PeerId peer);
    void disconnect_all(std::uint64_t endpoint);
};

class InMemoryTransport final : public ITransport
{
  public:
    explicit InMemoryTransport(std::shared_ptr<InMemoryNetwork> network);
    ~InMemoryTransport() override;
    InMemoryTransport(const InMemoryTransport&) = delete;
    InMemoryTransport& operator=(const InMemoryTransport&) = delete;
    InMemoryTransport(InMemoryTransport&&) = delete;
    InMemoryTransport& operator=(InMemoryTransport&&) = delete;

    bool listen(std::uint16_t port, std::size_t max_peers) override;
    bool connect(const std::string& host, std::uint16_t port) override;
    bool send(PeerId peer, std::span<const std::uint8_t> payload, Delivery delivery) override;
    std::vector<TransportEvent> poll() override;
    void disconnect(PeerId peer) override;
    void disconnect_all() override;
    void flush() override;

  private:
    std::shared_ptr<InMemoryNetwork> network_;
    std::uint64_t endpoint_ = 0;
};
} // namespace db::net
