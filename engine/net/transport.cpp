#include "net/transport.hpp"

#include <enet/enet.h>

#include <mutex>
#include <unordered_map>
#include <utility>

namespace db::net
{
namespace
{
class EnetRuntime
{
  public:
    static bool acquire()
    {
        std::lock_guard lock(mutex());
        if (reference_count() == 0 && enet_initialize() != 0)
        {
            return false;
        }
        ++reference_count();
        return true;
    }

    static void release()
    {
        std::lock_guard lock(mutex());
        if (reference_count() == 0)
        {
            return;
        }
        --reference_count();
        if (reference_count() == 0)
        {
            enet_deinitialize();
        }
    }

  private:
    static std::mutex& mutex()
    {
        static std::mutex value;
        return value;
    }

    static std::size_t& reference_count()
    {
        static std::size_t value = 0;
        return value;
    }
};

class EnetRuntimeLease
{
  public:
    EnetRuntimeLease() : acquired_(EnetRuntime::acquire()) {}

    ~EnetRuntimeLease()
    {
        if (acquired_)
        {
            EnetRuntime::release();
        }
    }

    EnetRuntimeLease(const EnetRuntimeLease&) = delete;
    EnetRuntimeLease& operator=(const EnetRuntimeLease&) = delete;

    bool active() const
    {
        return acquired_;
    }

  private:
    bool acquired_;
};

struct PacketDeleter
{
    void operator()(ENetPacket* packet) const
    {
        if (packet != nullptr)
        {
            enet_packet_destroy(packet);
        }
    }
};
} // namespace

// Calls on a given instance must be serialized; ENet host operations are not synchronized here.
struct EnetTransport::Impl
{
    ~Impl()
    {
        if (host != nullptr)
        {
            enet_host_destroy(host);
        }
    }

    PeerId peer_id(ENetPeer* peer)
    {
        const auto found = peer_ids.find(peer);
        if (found != peer_ids.end())
        {
            return found->second;
        }

        // ID 0 is reserved for an invalid or unmapped peer; wraparound skips it.
        while (true)
        {
            const PeerId candidate = next_peer_id++;
            if (next_peer_id == 0)
            {
                next_peer_id = 1;
            }
            if (candidate == 0 || peers.contains(candidate))
            {
                continue;
            }
            peer_ids.emplace(peer, candidate);
            peers.emplace(candidate, peer);
            return candidate;
        }
    }

    void remove_peer(ENetPeer* peer)
    {
        const auto found = peer_ids.find(peer);
        if (found == peer_ids.end())
        {
            return;
        }
        peers.erase(found->second);
        peer_ids.erase(found);
    }

    EnetRuntimeLease runtime;
    ENetHost* host = nullptr;
    PeerId next_peer_id = 1;
    std::unordered_map<ENetPeer*, PeerId> peer_ids;
    std::unordered_map<PeerId, ENetPeer*> peers;
};

EnetTransport::EnetTransport() : impl_(std::make_unique<Impl>()) {}

EnetTransport::~EnetTransport() = default;

bool EnetTransport::listen(std::uint16_t port, std::size_t max_peers)
{
    // One instance owns one host; create a new instance to switch client/server modes.
    if (!impl_->runtime.active() || impl_->host != nullptr || max_peers == 0)
    {
        return false;
    }

    ENetAddress address{};
    address.host = ENET_HOST_ANY;
    address.port = port;
    impl_->host = enet_host_create(&address, max_peers, 2, 0, 0);
    return impl_->host != nullptr;
}

bool EnetTransport::connect(const std::string& host, std::uint16_t port)
{
    if (!impl_->runtime.active() || impl_->host != nullptr || host.empty())
    {
        return false;
    }

    ENetAddress address{};
    if (enet_address_set_host(&address, host.c_str()) != 0)
    {
        return false;
    }
    address.port = port;

    ENetHost* client_host = enet_host_create(nullptr, 1, 2, 0, 0);
    if (client_host == nullptr)
    {
        return false;
    }

    ENetPeer* peer = enet_host_connect(client_host, &address, 2, 0);
    if (peer == nullptr)
    {
        enet_host_destroy(client_host);
        return false;
    }

    impl_->host = client_host;
    if (impl_->peer_id(peer) == 0)
    {
        enet_host_destroy(impl_->host);
        impl_->host = nullptr;
        impl_->peer_ids.clear();
        impl_->peers.clear();
        return false;
    }
    return true;
}

bool EnetTransport::send(PeerId peer_id, std::span<const std::uint8_t> payload, Delivery delivery)
{
    if (!impl_->runtime.active() || impl_->host == nullptr || payload.size() > kMaxPayloadBytes)
    {
        return false;
    }

    const auto peer = impl_->peers.find(peer_id);
    if (peer == impl_->peers.end())
    {
        return false;
    }

    std::uint8_t channel = 0;
    enet_uint32 flags = 0;
    switch (delivery)
    {
    case Delivery::Reliable:
        channel = kReliableChannel;
        flags = ENET_PACKET_FLAG_RELIABLE;
        break;
    case Delivery::Unreliable:
        channel = kUnreliableChannel;
        flags = 0;
        break;
    default:
        return false;
    }

    ENetPacket* packet = enet_packet_create(payload.data(), payload.size(), flags);
    if (packet == nullptr)
    {
        return false;
    }
    if (enet_peer_send(peer->second, channel, packet) < 0)
    {
        enet_packet_destroy(packet);
        return false;
    }
    return true;
}

std::vector<TransportEvent> EnetTransport::poll()
{
    std::vector<TransportEvent> events;
    if (!impl_->runtime.active() || impl_->host == nullptr)
    {
        return events;
    }

    ENetEvent event{};
    int result = enet_host_service(impl_->host, &event, 0);
    while (result > 0)
    {
        switch (event.type)
        {
        case ENET_EVENT_TYPE_CONNECT:
        {
            const PeerId peer = impl_->peer_id(event.peer);
            if (peer != 0)
            {
                events.push_back({EventType::Connected, peer, kReliableChannel, {}});
            }
            break;
        }
        case ENET_EVENT_TYPE_DISCONNECT:
        {
            const PeerId peer = impl_->peer_id(event.peer);
            if (peer != 0)
            {
                events.push_back({EventType::Disconnected, peer, kReliableChannel, {}});
            }
            impl_->remove_peer(event.peer);
            break;
        }
        case ENET_EVENT_TYPE_RECEIVE:
        {
            std::unique_ptr<ENetPacket, PacketDeleter> packet(event.packet);
            const PeerId peer = impl_->peer_id(event.peer);
            if (peer != 0 && packet != nullptr)
            {
                std::vector<std::uint8_t> payload;
                if (packet->dataLength > 0)
                {
                    payload.assign(packet->data, packet->data + packet->dataLength);
                }
                events.push_back({EventType::Received, peer, event.channelID, std::move(payload)});
            }
            break;
        }
        case ENET_EVENT_TYPE_NONE:
            break;
        }
        result = enet_host_service(impl_->host, &event, 0);
    }
    return events;
}

void EnetTransport::disconnect(PeerId peer_id)
{
    if (!impl_->runtime.active() || impl_->host == nullptr)
    {
        return;
    }
    const auto peer = impl_->peers.find(peer_id);
    if (peer != impl_->peers.end())
    {
        // Request a graceful disconnect; the Disconnected event arrives through poll().
        enet_peer_disconnect(peer->second, 0);
    }
}

void EnetTransport::disconnect_all()
{
    if (!impl_->runtime.active() || impl_->host == nullptr)
    {
        return;
    }
    for (const auto& [peer_id, peer] : impl_->peers)
    {
        static_cast<void>(peer_id);
        enet_peer_disconnect(peer, 0);
    }
}

void EnetTransport::flush()
{
    if (impl_->runtime.active() && impl_->host != nullptr)
    {
        enet_host_flush(impl_->host);
    }
}
} // namespace db::net
