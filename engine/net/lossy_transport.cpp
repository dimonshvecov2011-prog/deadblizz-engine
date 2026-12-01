#include "net/lossy_transport.hpp"

#include <algorithm>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace db::net
{
struct LossyTransport::Impl
{
    struct PendingPacket
    {
        std::uint64_t due_ms = 0;
        std::uint64_t sequence = 0;
        PeerId peer = 0;
        Delivery delivery = Delivery::Reliable;
        bool reordered = false;
        std::vector<std::uint8_t> payload;
    };

    Impl(std::unique_ptr<ITransport> transport, LossyTransportConfig value)
        : inner(std::move(transport)), config(std::move(value)), random(config.seed)
    {
        if (inner == nullptr)
        {
            throw std::invalid_argument("LossyTransport requires an inner transport");
        }
        if (config.loss_percent > 100 || config.duplicate_percent > 100 ||
            config.reorder_percent > 100)
        {
            throw std::invalid_argument("LossyTransport percentages must be in [0, 100]");
        }
        if (config.min_delay_ms > config.max_delay_ms)
        {
            throw std::invalid_argument("LossyTransport min_delay_ms exceeds max_delay_ms");
        }
    }

    std::uint64_t now() const
    {
        return config.now_ms ? config.now_ms() : clock_ms;
    }

    bool chance(std::uint8_t percent)
    {
        if (percent == 0)
        {
            return false;
        }
        if (percent == 100)
        {
            return true;
        }
        return std::uniform_int_distribution<unsigned>(0, 99)(random) < percent;
    }

    std::uint64_t random_delay()
    {
        return std::uniform_int_distribution<std::uint64_t>(config.min_delay_ms,
                                                            config.max_delay_ms)(random);
    }

    static std::uint64_t add_saturating(std::uint64_t left, std::uint64_t right)
    {
        if (right > std::numeric_limits<std::uint64_t>::max() - left)
        {
            return std::numeric_limits<std::uint64_t>::max();
        }
        return left + right;
    }

    void enqueue(PeerId peer,
                 std::span<const std::uint8_t> payload,
                 Delivery delivery,
                 std::uint64_t now_ms,
                 bool reordered)
    {
        std::uint64_t delay = random_delay();
        if (reordered)
        {
            delay = add_saturating(delay, config.reorder_delay_ms);
        }
        PendingPacket packet;
        packet.due_ms = add_saturating(now_ms, delay);
        packet.sequence = next_sequence++;
        packet.peer = peer;
        packet.delivery = delivery;
        packet.reordered = reordered;
        packet.payload.assign(payload.begin(), payload.end());
        pending.push_back(std::move(packet));
    }

    void pump_due()
    {
        const std::uint64_t current_time = now();
        std::stable_sort(pending.begin(),
                         pending.end(),
                         [](const PendingPacket& left, const PendingPacket& right)
                         {
                             if (left.due_ms != right.due_ms)
                             {
                                 return left.due_ms < right.due_ms;
                             }
                             if (left.reordered != right.reordered)
                             {
                                 return left.reordered;
                             }
                             return left.reordered ? left.sequence > right.sequence
                                                   : left.sequence < right.sequence;
                         });
        auto first_future = std::find_if(pending.begin(),
                                         pending.end(),
                                         [current_time](const auto& packet)
                                         { return packet.due_ms > current_time; });
        for (auto it = pending.begin(); it != first_future; ++it)
        {
            static_cast<void>(inner->send(it->peer, it->payload, it->delivery));
        }
        pending.erase(pending.begin(), first_future);
    }

    std::unique_ptr<ITransport> inner;
    LossyTransportConfig config;
    std::mt19937_64 random;
    std::uint64_t clock_ms = 0;
    std::uint64_t next_sequence = 0;
    std::vector<PendingPacket> pending;
};

LossyTransport::LossyTransport(std::unique_ptr<ITransport> inner, LossyTransportConfig config)
    : impl_(std::make_unique<Impl>(std::move(inner), std::move(config)))
{
}

LossyTransport::~LossyTransport() = default;

bool LossyTransport::listen(std::uint16_t port, std::size_t max_peers)
{
    return impl_->inner->listen(port, max_peers);
}

bool LossyTransport::connect(const std::string& host, std::uint16_t port)
{
    return impl_->inner->connect(host, port);
}

bool LossyTransport::send(PeerId peer, std::span<const std::uint8_t> payload, Delivery delivery)
{
    if (payload.size() > kMaxPayloadBytes ||
        (delivery != Delivery::Reliable && delivery != Delivery::Unreliable))
    {
        return false;
    }
    const std::uint64_t current_time = impl_->now();
    const bool preserve_reliable =
        impl_->config.preserve_reliable_delivery && delivery == Delivery::Reliable;
    if (!preserve_reliable && impl_->chance(impl_->config.loss_percent))
    {
        return true;
    }
    const bool duplicate = !preserve_reliable && impl_->chance(impl_->config.duplicate_percent);
    const bool reordered = !preserve_reliable && impl_->chance(impl_->config.reorder_percent);
    impl_->enqueue(peer, payload, delivery, current_time, reordered);
    if (duplicate)
    {
        const bool duplicate_reordered = impl_->chance(impl_->config.reorder_percent);
        impl_->enqueue(peer, payload, delivery, current_time, duplicate_reordered);
    }
    return true;
}

std::vector<TransportEvent> LossyTransport::poll()
{
    impl_->pump_due();
    auto events = impl_->inner->poll();
    if (!impl_->config.now_ms)
    {
        impl_->clock_ms = Impl::add_saturating(impl_->clock_ms, impl_->config.poll_step_ms);
    }
    return events;
}

void LossyTransport::disconnect(PeerId peer)
{
    std::erase_if(impl_->pending, [peer](const auto& packet) { return packet.peer == peer; });
    impl_->inner->disconnect(peer);
}

void LossyTransport::disconnect_all()
{
    impl_->pending.clear();
    impl_->inner->disconnect_all();
}

void LossyTransport::flush()
{
    impl_->pump_due();
    impl_->inner->flush();
}

std::uint64_t LossyTransport::simulation_time_ms() const
{
    return impl_->now();
}
} // namespace db::net
