#pragma once

#include "shared/components.hpp"
#include "sim/world.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>

namespace db::sim
{
struct EntityInput
{
    World::Entity entity{entt::null};
    game::InputCommand command{};
};

class PhysicsWorld final
{
  public:
    struct CharacterState
    {
        game::Vec3 position{};
        game::Vec3 velocity{};
        bool grounded{false};
    };

    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    PhysicsWorld(PhysicsWorld&&) = delete;
    PhysicsWorld& operator=(PhysicsWorld&&) = delete;

    void step(World& world, const game::InputCommand& command, float delta_time);
    void step(World& world, std::span<const EntityInput> commands, float delta_time);
    [[nodiscard]] std::optional<CharacterState>
    character_state(World::Entity entity) const noexcept;
    // Grounded is consumed as a one-step controller decision override; Jolt recomputes support.
    [[nodiscard]] bool set_character_state(World::Entity entity, const CharacterState& state);
    void clear() noexcept;

    [[nodiscard]] std::size_t static_body_count() const noexcept;
    [[nodiscard]] std::size_t character_count() const noexcept;
    [[nodiscard]] game::Vec3 character_velocity(World::Entity entity) const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace db::sim
