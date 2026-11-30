#include "sim/simulation.hpp"

#include <cmath>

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
        world_.emplace<Transform>(entity, Transform{{static_cast<float>(index * 3), 0.0F, 0.0F}, {}, {1.0F, 1.0F, 1.0F}});
        world_.emplace<PreviousTransform>(entity, PreviousTransform{world_.get<Transform>(entity)});
        world_.emplace<MeshRef>(entity, MeshRef{index});
        world_.emplace<Velocity>(entity, Velocity{{0.5F + static_cast<float>(index) * 0.25F, 0.0F, 0.0F}});
    }
}

void Simulation::reset() noexcept
{
    world_.registry().clear();
    tick_count_ = 0;
    spawn_demo_entities();
}

void Simulation::tick() noexcept
{
    tick(FIXED_DELTA_TIME);
}

void Simulation::tick(double delta_time) noexcept
{
    const auto dt = static_cast<float>(delta_time);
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
    const auto view = world_.view<Transform>();
    if (view.begin() != view.end())
        chunks_.update(world_.get<Transform>(*view.begin()).position);
    for (const auto entity : world_.view<Transform, PreviousTransform>())
        world_.get<PreviousTransform>(entity).value = world_.get<Transform>(entity);
    ++tick_count_;
}
} // namespace db::sim
