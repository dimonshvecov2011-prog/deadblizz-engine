#pragma once

#include "sim/chunks.hpp"
#include "sim/tick_rate.hpp"
#include "sim/world.hpp"
#include <algorithm>
#include <cstdint>

namespace db::sim
{
[[nodiscard]] inline Transform
interpolate(const PreviousTransform& previous, const Transform& current, float alpha) noexcept
{
    alpha = std::clamp(alpha, 0.0F, 1.0F);
    const auto blend = [alpha](float before, float after)
    { return before + (after - before) * alpha; };
    return {{blend(previous.value.position.x, current.position.x),
             blend(previous.value.position.y, current.position.y),
             blend(previous.value.position.z, current.position.z)},
            {blend(previous.value.rotation.x, current.rotation.x),
             blend(previous.value.rotation.y, current.rotation.y),
             blend(previous.value.rotation.z, current.rotation.z)},
            {blend(previous.value.scale.x, current.scale.x),
             blend(previous.value.scale.y, current.scale.y),
             blend(previous.value.scale.z, current.scale.z)}};
}

class Simulation
{
  public:
    Simulation();
    void reset() noexcept;
    void tick() noexcept;
    void set_chunk_loader(IChunkLoader* loader) noexcept
    {
        chunk_loader_ = loader;
    }
    void fixed_update() noexcept
    {
        tick();
    }
    [[nodiscard]] std::uint64_t tick_count() const noexcept
    {
        return tick_count_;
    }
    [[nodiscard]] World& world() noexcept
    {
        return world_;
    }
    [[nodiscard]] const World& world() const noexcept
    {
        return world_;
    }
    [[nodiscard]] ChunkManager& chunks() noexcept
    {
        return chunks_;
    }
    [[nodiscard]] const ChunkManager& chunks() const noexcept
    {
        return chunks_;
    }

  private:
    void spawn_demo_entities();

    World world_;
    ChunkManager chunks_;
    IChunkLoader* chunk_loader_{nullptr};
    std::uint64_t tick_count_{0};
};
} // namespace db::sim
