#include "sim/simulation.hpp"

#include <cmath>
#include <span>
#include <vector>

namespace db::sim
{
Simulation::Simulation() : chunks_(1, 1, ChunkManager::DEFAULT_CHUNK_SIZE)
{
    reset();
}

void Simulation::spawn_demo_entities()
{
    for (std::uint32_t index = 0; index < 3; ++index)
    {
        const auto entity = world_.create();
        world_.emplace<Transform>(
            entity, Transform{{static_cast<float>(index * 3), 0.0F, 0.0F}, {}, {1.0F, 1.0F, 1.0F}});
        world_.emplace<PreviousTransform>(entity, PreviousTransform{world_.get<Transform>(entity)});
        world_.emplace<MeshRef>(entity, MeshRef{index});
        world_.emplace<Velocity>(entity,
                                 Velocity{{0.5F + static_cast<float>(index) * 0.25F, 0.0F, 0.0F}});
    }
}

void Simulation::reset() noexcept
{
    chunks_.update(std::span<const Vec3>{}, chunk_loader_);
    world_.clear();
    tick_count_ = 0;
    spawn_demo_entities();
}

void Simulation::tick() noexcept
{
    constexpr auto dt = static_cast<float>(FIXED_DELTA_TIME);

    // Fixed deterministic system order:
    // 1. Snapshot previous poses, 2. integrate velocity, 3. apply mesh animation,
    // 4. update chunk tracking from the resulting transforms, 5. advance the tick index.
    for (const auto entity : world_.view<Transform, PreviousTransform>())
        world_.get<PreviousTransform>(entity).value = world_.get<Transform>(entity);

    for (const auto entity : world_.view<Transform, Velocity>())
    {
        auto& transform = world_.get<Transform>(entity);
        const auto& velocity = world_.get<Velocity>(entity);
        transform.position.x += velocity.value.x * dt;
        transform.position.y += velocity.value.y * dt;
        transform.position.z += velocity.value.z * dt;
    }

    for (const auto entity : world_.view<Transform, MeshRef>())
    {
        auto& transform = world_.get<Transform>(entity);
        const auto mesh = world_.get<MeshRef>(entity).mesh_id;
        transform.position.y = std::sin(static_cast<float>(tick_count_ + mesh) * 0.05F) * 0.25F;
    }

    std::vector<Vec3> chunk_interest_positions;
    chunk_interest_positions.reserve(world_.entity_count());
    for (const auto entity : world_.view<Transform>())
    {
        chunk_interest_positions.push_back(world_.get<Transform>(entity).position);
    }
    chunks_.update(chunk_interest_positions, chunk_loader_);

    ++tick_count_;
}
} // namespace db::sim
