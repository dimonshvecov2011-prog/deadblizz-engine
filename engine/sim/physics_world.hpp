#pragma once

#include "shared/components.hpp"
#include "sim/world.hpp"

#include <cstddef>
#include <memory>

namespace db::sim
{
class PhysicsWorld final
{
  public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    PhysicsWorld(PhysicsWorld&&) = delete;
    PhysicsWorld& operator=(PhysicsWorld&&) = delete;

    void step(World& world, const game::InputCommand& command, float delta_time);
    void clear() noexcept;

    [[nodiscard]] std::size_t static_body_count() const noexcept;
    [[nodiscard]] std::size_t character_count() const noexcept;
    [[nodiscard]] game::Vec3 character_velocity(World::Entity entity) const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace db::sim
