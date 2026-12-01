#include "net/in_memory_transport.hpp"

#include <deque>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace db::net
{
struct InMemoryNetwork::Impl
{
    struct Link
    {
        std::uint64_t endpoint = 0;
        PeerId peer = 0;
    };
    struct Endpoint
    {
        std::uint64_t id = 0;
        std::uint16_t listening_port = 0;
        std::size_t max_peers = 0;
        bool initialized = false;
        PeerId next_peer = 1;
        std::unordered_map<PeerId, Link> peers;
        std::deque<TransportEvent> events;
    };

    std::mutex mutex;
    std::uint64_t next_endpoint = 1;
    std::unordered_map<std::uint64_t, Endpoint> endpoints;
    std::unordered_map<std::uint16_t, std::uint64_t> listeners;

    static PeerId allocate_peer(Endpoint& endpoint)
    {
        for (std::uint64_t attempt = 0; attempt < UINT32_MAX; ++attempt)
        {
            PeerId candidate = endpoint.next_peer++;
            if (endpoint.next_peer == 0)
            {
                endpoint.next_peer = 1;
            }
            if (candidate != 0 && !endpoint.peers.contains(candidate))
            {
                return candidate;
            }
        }
        return 0;
    }

    void disconnect_locked(std::uint64_t endpoint_id, PeerId peer_id)
    {
        const auto endpoint_it = endpoints.find(endpoint_id);
        if (endpoint_it == endpoints.end())
        {
            return;
        }
        auto link_it = endpoint_it->second.peers.find(peer_id);
        if (link_it == endpoint_it->second.peers.end())
        {
            return;
        }
        const Link remote = link_it->second;
        endpoint_it->second.peers.erase(link_it);
        endpoint_it->second.events.push_back(
            {EventType::Disconnected, peer_id, kReliableChannel, {}});

        const auto remote_it = endpoints.find(remote.endpoint);
        if (remote_it != endpoints.end())
        {
            const auto reciprocal = remote_it->second.peers.find(remote.peer);
            if (reciprocal != remote_it->second.peers.end() &&
                reciprocal->second.endpoint == endpoint_id && reciprocal->second.peer == peer_id)
            {
                remote_it->second.peers.erase(reciprocal);
                remote_it->second.events.push_back(
                    {EventType::Disconnected, remote.peer, kReliableChannel, {}});
            }
        }
    }
};

InMemoryNetwork::InMemoryNetwork() : impl_(std::make_unique<Impl>()) {}
InMemoryNetwork::~InMemoryNetwork() = default;

std::uint64_t InMemoryNetwork::add_endpoint()
{
    std::lock_guard lock(impl_->mutex);
    std::uint64_t id = impl_->next_endpoint++;
    if (id == 0)
    {
        id = impl_->next_endpoint++;
    }
    Impl::Endpoint endpoint;
    endpoint.id = id;
    impl_->endpoints.emplace(id, std::move(endpoint));
    return id;
}

void InMemoryNetwork::remove_endpoint(std::uint64_t endpoint_id)
{
    std::lock_guard lock(impl_->mutex);
    const auto endpoint_it = impl_->endpoints.find(endpoint_id);
    if (endpoint_it == impl_->endpoints.end())
    {
        return;
    }
    std::vector<PeerId> peers;
    peers.reserve(endpoint_it->second.peers.size());
    for (const auto& [peer, unused] : endpoint_it->second.peers)
    {
        static_cast<void>(unused);
        peers.push_back(peer);
    }
    for (PeerId peer : peers)
    {
        impl_->disconnect_locked(endpoint_id, peer);
    }
    if (endpoint_it->second.listening_port != 0)
    {
        const auto listener = impl_->listeners.find(endpoint_it->second.listening_port);
        if (listener != impl_->listeners.end() && listener->second == endpoint_id)
        {
            impl_->listeners.erase(listener);
        }
    }
    impl_->endpoints.erase(endpoint_id);
}

bool InMemoryNetwork::listen(std::uint64_t endpoint_id, std::uint16_t port, std::size_t max_peers)
{
    if (port == 0 || max_peers == 0)
    {
        return false;
    }
    std::lock_guard lock(impl_->mutex);
    const auto endpoint_it = impl_->endpoints.find(endpoint_id);
    if (endpoint_it == impl_->endpoints.end() || endpoint_it->second.initialized ||
        impl_->listeners.contains(port))
    {
        return false;
    }
    endpoint_it->second.initialized = true;
    endpoint_it->second.listening_port = port;
    endpoint_it->second.max_peers = max_peers;
    impl_->listeners.emplace(port, endpoint_id);
    return true;
}

bool InMemoryNetwork::connect(std::uint64_t endpoint_id,
                              const std::string& host,
                              std::uint16_t port)
{
    if (host.empty() || port == 0)
    {
        return false;
    }
    std::lock_guard lock(impl_->mutex);
    const auto client_it = impl_->endpoints.find(endpoint_id);
    const auto listener_it = impl_->listeners.find(port);
    if (client_it == impl_->endpoints.end() || client_it->second.initialized ||
        listener_it == impl_->listeners.end())
    {
        return false;
    }
    const auto server_it = impl_->endpoints.find(listener_it->second);
    if (server_it == impl_->endpoints.end() ||
        server_it->second.peers.size() >= server_it->second.max_peers)
    {
        return false;
    }

    const PeerId server_peer = Impl::allocate_peer(server_it->second);
    if (server_peer == 0)
    {
        return false;
    }
    const PeerId client_peer = Impl::allocate_peer(client_it->second);
    if (client_peer == 0)
    {
        return false;
    }
    client_it->second.initialized = true;
    client_it->second.peers.emplace(client_peer, Impl::Link{server_it->first, server_peer});
    server_it->second.peers.emplace(server_peer, Impl::Link{client_it->first, client_peer});
    client_it->second.events.push_back({EventType::Connected, client_peer, kReliableChannel, {}});
    server_it->second.events.push_back({EventType::Connected, server_peer, kReliableChannel, {}});
    return true;
}

bool InMemoryNetwork::send(std::uint64_t endpoint_id,
                           PeerId peer,
                           std::span<const std::uint8_t> payload,
                           Delivery delivery)
{
    if (payload.size() > kMaxPayloadBytes ||
        (delivery != Delivery::Reliable && delivery != Delivery::Unreliable))
    {
        return false;
    }
    std::lock_guard lock(impl_->mutex);
    const auto source_it = impl_->endpoints.find(endpoint_id);
    if (source_it == impl_->endpoints.end())
    {
        return false;
    }
    const auto link_it = source_it->second.peers.find(peer);
    if (link_it == source_it->second.peers.end())
    {
        return false;
    }
    const auto destination_it = impl_->endpoints.find(link_it->second.endpoint);
    if (destination_it == impl_->endpoints.end())
    {
        return false;
    }
    const auto reciprocal = destination_it->second.peers.find(link_it->second.peer);
    if (reciprocal == destination_it->second.peers.end() ||
        reciprocal->second.endpoint != endpoint_id || reciprocal->second.peer != peer)
    {
        return false;
    }
    const std::uint8_t channel =
        delivery == Delivery::Reliable ? kReliableChannel : kUnreliableChannel;
    destination_it->second.events.push_back(
        {EventType::Received,
         link_it->second.peer,
         channel,
         std::vector<std::uint8_t>(payload.begin(), payload.end())});
    return true;
}

std::vector<TransportEvent> InMemoryNetwork::poll(std::uint64_t endpoint_id)
{
    std::vector<TransportEvent> result;
    std::lock_guard lock(impl_->mutex);
    const auto endpoint_it = impl_->endpoints.find(endpoint_id);
    if (endpoint_it == impl_->endpoints.end())
    {
        return result;
    }
    result.reserve(endpoint_it->second.events.size());
    while (!endpoint_it->second.events.empty())
    {
        result.push_back(std::move(endpoint_it->second.events.front()));
        endpoint_it->second.events.pop_front();
    }
    return result;
}

void InMemoryNetwork::disconnect(std::uint64_t endpoint_id, PeerId peer)
{
    std::lock_guard lock(impl_->mutex);
    impl_->disconnect_locked(endpoint_id, peer);
}

void InMemoryNetwork::disconnect_all(std::uint64_t endpoint_id)
{
    std::lock_guard lock(impl_->mutex);
    const auto endpoint_it = impl_->endpoints.find(endpoint_id);
    if (endpoint_it == impl_->endpoints.end())
    {
        return;
    }
    std::vector<PeerId> peers;
    peers.reserve(endpoint_it->second.peers.size());
    for (const auto& [peer, unused] : endpoint_it->second.peers)
    {
        static_cast<void>(unused);
        peers.push_back(peer);
    }
    for (PeerId peer : peers)
    {
        impl_->disconnect_locked(endpoint_id, peer);
    }
}

InMemoryTransport::InMemoryTransport(std::shared_ptr<InMemoryNetwork> network)
    : network_(std::move(network))
{
    if (network_ == nullptr)
    {
        throw std::invalid_argument("InMemoryTransport requires a network broker");
    }
    endpoint_ = network_->add_endpoint();
}

InMemoryTransport::~InMemoryTransport()
{
    if (network_ != nullptr && endpoint_ != 0)
    {
        network_->remove_endpoint(endpoint_);
    }
}

bool InMemoryTransport::listen(std::uint16_t port, std::size_t max_peers)
{
    return network_->listen(endpoint_, port, max_peers);
}

bool InMemoryTransport::connect(const std::string& host, std::uint16_t port)
{
    return network_->connect(endpoint_, host, port);
}

bool InMemoryTransport::send(PeerId peer, std::span<const std::uint8_t> payload, Delivery delivery)
{
    return network_->send(endpoint_, peer, payload, delivery);
}

std::vector<TransportEvent> InMemoryTransport::poll()
{
    return network_->poll(endpoint_);
}

void InMemoryTransport::disconnect(PeerId peer)
{
    network_->disconnect(endpoint_, peer);
}

void InMemoryTransport::disconnect_all()
{
    network_->disconnect_all(endpoint_);
}

void InMemoryTransport::flush() {}
} // namespace db::net
