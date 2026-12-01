#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace db::net
{
using PeerId = std::uint32_t;

inline constexpr std::uint8_t kReliableChannel = 0;
inline constexpr std::uint8_t kUnreliableChannel = 1;
inline constexpr std::size_t kMaxPayloadBytes = 1200;

enum class Delivery
{
    Reliable,
    Unreliable
};

enum class EventType
{
    Connected,
    Disconnected,
    Received
};

struct TransportEvent
{
    EventType type;
    PeerId peer;
    std::uint8_t channel;
    std::vector<std::uint8_t> payload;
};

class ITransport
{
  public:
    virtual ~ITransport() = default;

    virtual bool listen(std::uint16_t port, std::size_t max_peers) = 0;
    virtual bool connect(const std::string& host, std::uint16_t port) = 0;
    virtual bool send(PeerId peer, std::span<const std::uint8_t> payload, Delivery delivery) = 0;
    virtual std::vector<TransportEvent> poll() = 0;
    virtual void disconnect(PeerId peer) = 0;
    virtual void disconnect_all() = 0;
    virtual void flush() = 0;
};

class EnetTransport final : public ITransport
{
  public:
    EnetTransport();
    ~EnetTransport() override;

    EnetTransport(const EnetTransport&) = delete;
    EnetTransport& operator=(const EnetTransport&) = delete;
    EnetTransport(EnetTransport&&) = delete;
    EnetTransport& operator=(EnetTransport&&) = delete;

    bool listen(std::uint16_t port, std::size_t max_peers) override;
    bool connect(const std::string& host, std::uint16_t port) override;
    bool send(PeerId peer, std::span<const std::uint8_t> payload, Delivery delivery) override;
    std::vector<TransportEvent> poll() override;
    void disconnect(PeerId peer) override;
    void disconnect_all() override;
    void flush() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace db::net
