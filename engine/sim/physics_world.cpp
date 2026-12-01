#include "sim/physics_world.hpp"

#include "core/logger.hpp"
#include "shared/game_rules.hpp"

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
// clang-format on

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace db::sim
{
namespace
{
constexpr JPH::ObjectLayer NON_MOVING_LAYER = 0;
constexpr JPH::uint MAX_BODIES = 4096;
constexpr JPH::uint MAX_BODY_PAIRS = 16384;
constexpr JPH::uint MAX_CONTACT_CONSTRAINTS = 4096;
constexpr JPH::uint TEMP_ALLOCATOR_BYTES = 8U * 1024U * 1024U;
constexpr float DEGREES_TO_RADIANS = 0.01745329251994329577F;

class JoltRuntime final
{
  public:
    JoltRuntime()
    {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }

    ~JoltRuntime()
    {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
};

void ensure_jolt_runtime()
{
    static JoltRuntime runtime;
    static_cast<void>(runtime);
}

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface
{
  public:
    [[nodiscard]] JPH::uint GetNumBroadPhaseLayers() const override
    {
        return 1;
    }

    [[nodiscard]] JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer) const override
    {
        return JPH::BroadPhaseLayer{0};
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    [[nodiscard]] const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override
    {
        return "static";
    }
#endif
};

class ObjectVsBroadPhaseLayers final : public JPH::ObjectVsBroadPhaseLayerFilter
{
  public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer, JPH::BroadPhaseLayer) const override
    {
        return true;
    }
};

class ObjectLayerPairs final : public JPH::ObjectLayerPairFilter
{
  public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer, JPH::ObjectLayer) const override
    {
        return true;
    }
};

[[nodiscard]] std::uint32_t entity_key(World::Entity entity) noexcept
{
    return static_cast<std::uint32_t>(entity);
}

[[nodiscard]] float nonzero_scale(float value) noexcept
{
    return std::max(std::fabs(value), 0.001F);
}

[[nodiscard]] JPH::Quat yaw_rotation(float yaw) noexcept
{
    return JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
}

[[nodiscard]] JPH::RVec3 to_jolt(const game::Vec3& position) noexcept
{
    return {position.x, position.y, position.z};
}

[[nodiscard]] float move_towards(float current, float target, float max_delta) noexcept
{
    return current < target ? std::min(current + max_delta, target)
                            : std::max(current - max_delta, target);
}
} // namespace

struct PhysicsWorld::Impl
{
    struct StaticRecord
    {
        JPH::BodyID body_id;
        game::Transform transform;
        game::Collider collider;
    };

    struct CharacterRecord
    {
        JPH::RefConst<JPH::Shape> shape;
        std::unique_ptr<JPH::CharacterVirtual> character;
        std::optional<bool> grounded_override;
    };

    Impl() : temp_allocator(TEMP_ALLOCATOR_BYTES)
    {
        physics_system.Init(MAX_BODIES,
                            0,
                            MAX_BODY_PAIRS,
                            MAX_CONTACT_CONSTRAINTS,
                            broad_phase_layers,
                            object_vs_broad_phase_layers,
                            object_layer_pairs);
        physics_system.SetGravity(JPH::Vec3(0.0F, -game::PLAYER_GRAVITY, 0.0F));
    }

    [[nodiscard]] JPH::RefConst<JPH::Shape> make_shape(const game::Collider& collider,
                                                       const game::Transform& transform)
    {
        const float sx = nonzero_scale(transform.scale.x);
        const float sy = nonzero_scale(transform.scale.y);
        const float sz = nonzero_scale(transform.scale.z);
        JPH::Shape::ShapeResult result;
        switch (collider.shape)
        {
        case game::ColliderShape::Box:
            result = JPH::BoxShapeSettings(JPH::Vec3(std::max(0.01F, collider.half_extents.x * sx),
                                                     std::max(0.01F, collider.half_extents.y * sy),
                                                     std::max(0.01F, collider.half_extents.z * sz)))
                         .Create();
            break;
        case game::ColliderShape::Sphere:
            result =
                JPH::SphereShapeSettings(std::max(0.01F, collider.radius * std::max({sx, sy, sz})))
                    .Create();
            break;
        case game::ColliderShape::Capsule:
        {
            const float radius = std::max(0.01F, collider.radius * std::max(sx, sz));
            const float scaled_height = std::max(2.0F * radius, collider.height * sy);
            const float half_cylinder = std::max(0.0F, scaled_height * 0.5F - radius);
            result = JPH::CapsuleShapeSettings(half_cylinder, radius).Create();
            break;
        }
        }
        if (result.HasError())
        {
            SPDLOG_ERROR("Jolt could not create a collider shape: {}", result.GetError().c_str());
            return {};
        }
        return result.Get();
    }

    [[nodiscard]] static bool unchanged_static_body(const StaticRecord& record,
                                                    const game::Transform& transform,
                                                    const game::Collider& collider) noexcept
    {
        return record.transform.position == transform.position &&
               record.transform.rotation.y == transform.rotation.y &&
               record.transform.scale == transform.scale &&
               record.collider.shape == collider.shape &&
               record.collider.half_extents == collider.half_extents &&
               record.collider.radius == collider.radius &&
               record.collider.height == collider.height;
    }

    void reconcile_static_bodies(World& world)
    {
        std::unordered_set<std::uint32_t> current;
        for (const auto entity : world.view<game::Transform, game::Collider, game::StaticBody>())
        {
            const auto key = entity_key(entity);
            current.insert(key);
            const auto& transform = world.get<game::Transform>(entity);
            const auto& collider = world.get<game::Collider>(entity);
            const auto existing = static_bodies.find(key);
            if (existing != static_bodies.end() &&
                unchanged_static_body(existing->second, transform, collider))
            {
                continue;
            }
            if (existing != static_bodies.end())
            {
                JPH::BodyInterface& body_interface = physics_system.GetBodyInterface();
                body_interface.RemoveBody(existing->second.body_id);
                body_interface.DestroyBody(existing->second.body_id);
                static_bodies.erase(existing);
            }
            const auto shape = make_shape(collider, transform);
            if (shape == nullptr)
            {
                continue;
            }

            JPH::BodyCreationSettings settings(shape,
                                               to_jolt(transform.position),
                                               yaw_rotation(transform.rotation.y),
                                               JPH::EMotionType::Static,
                                               NON_MOVING_LAYER);
            settings.mFriction = 0.85F;
            settings.mRestitution = 0.0F;
            JPH::BodyInterface& body_interface = physics_system.GetBodyInterface();
            const JPH::BodyID body_id =
                body_interface.CreateAndAddBody(settings, JPH::EActivation::DontActivate);
            if (body_id.IsInvalid())
            {
                SPDLOG_ERROR("Jolt could not create a static body for ECS entity {}", key);
                continue;
            }
            static_bodies.emplace(key, StaticRecord{body_id, transform, collider});
        }

        JPH::BodyInterface& body_interface = physics_system.GetBodyInterface();
        for (auto iterator = static_bodies.begin(); iterator != static_bodies.end();)
        {
            if (current.contains(iterator->first))
            {
                ++iterator;
                continue;
            }
            body_interface.RemoveBody(iterator->second.body_id);
            body_interface.DestroyBody(iterator->second.body_id);
            iterator = static_bodies.erase(iterator);
        }
    }

    [[nodiscard]] CharacterRecord make_character(const game::Transform& transform,
                                                 const game::Collider& collider)
    {
        const float sx = nonzero_scale(transform.scale.x);
        const float sy = nonzero_scale(transform.scale.y);
        const float sz = nonzero_scale(transform.scale.z);
        const float radius = std::max(0.01F, collider.radius * std::max(sx, sz));
        const float scaled_height = std::max(2.0F * radius, collider.height * sy);
        const float half_cylinder = std::max(0.0F, scaled_height * 0.5F - radius);
        auto shape_result = JPH::CapsuleShapeSettings(half_cylinder, radius).Create();
        if (shape_result.HasError())
        {
            SPDLOG_ERROR("Jolt could not create the player capsule: {}",
                         shape_result.GetError().c_str());
            return {};
        }

        CharacterRecord record;
        record.shape = shape_result.Get();
        JPH::CharacterVirtualSettings settings;
        settings.mShape = record.shape;
        settings.mMaxSlopeAngle = game::PLAYER_MAX_SLOPE_DEGREES * DEGREES_TO_RADIANS;
        settings.mMass = 80.0F;
        settings.mMaxStrength = 1000.0F;
        settings.mCharacterPadding = 0.02F;
        record.character =
            std::make_unique<JPH::CharacterVirtual>(&settings,
                                                    to_jolt(transform.position),
                                                    yaw_rotation(transform.rotation.y),
                                                    &physics_system);
        return record;
    }

    void reconcile_characters(World& world)
    {
        std::unordered_set<std::uint32_t> current;
        for (const auto entity :
             world.view<game::Transform, game::Collider, game::PlayerControlled>())
        {
            const auto key = entity_key(entity);
            current.insert(key);
            if (!characters.contains(key))
            {
                auto record = make_character(world.get<game::Transform>(entity),
                                             world.get<game::Collider>(entity));
                if (record.character != nullptr)
                {
                    characters.emplace(key, std::move(record));
                }
            }
        }
        for (auto iterator = characters.begin(); iterator != characters.end();)
        {
            if (current.contains(iterator->first))
            {
                ++iterator;
            }
            else
            {
                iterator = characters.erase(iterator);
            }
        }
    }

    void update_characters(World& world, std::span<const EntityInput> commands, float delta_time)
    {
        for (const auto entity : world.view<game::Transform, game::PlayerControlled>())
        {
            const auto found = characters.find(entity_key(entity));
            if (found == characters.end() || found->second.character == nullptr)
            {
                continue;
            }

            auto& character = *found->second.character;
            auto& transform = world.get<game::Transform>(entity);
            const auto command_entry =
                std::find_if(commands.begin(),
                             commands.end(),
                             [entity](const EntityInput& input) { return input.entity == entity; });
            const game::InputCommand command =
                command_entry == commands.end() ? game::InputCommand{} : command_entry->command;
            const float x = std::clamp(command.move_x, -1.0F, 1.0F);
            const float z = std::clamp(command.move_z, -1.0F, 1.0F);
            const float input_length = std::sqrt(x * x + z * z);
            const float input_scale = input_length > 1.0F ? 1.0F / input_length : 1.0F;
            const float target_x = x * input_scale * game::PLAYER_MOVE_SPEED;
            const float target_z = z * input_scale * game::PLAYER_MOVE_SPEED;
            JPH::Vec3 velocity = character.GetLinearVelocity();
            const float acceleration = game::PLAYER_MOVE_ACCELERATION * delta_time;
            velocity.SetX(move_towards(velocity.GetX(), target_x, acceleration));
            velocity.SetZ(move_towards(velocity.GetZ(), target_z, acceleration));

            // CharacterVirtual has no grounded setter; consume a one-update controller override.
            const bool on_ground =
                found->second.grounded_override.value_or(character.IsSupported());
            found->second.grounded_override.reset();
            if (command.pressed(game::InputButton::Jump) && on_ground)
            {
                velocity.SetY(game::PLAYER_JUMP_SPEED);
            }
            else if (on_ground && velocity.GetY() < 0.0F)
            {
                velocity.SetY(-0.5F);
            }
            else
            {
                velocity.SetY(velocity.GetY() - game::PLAYER_GRAVITY * delta_time);
            }

            character.SetLinearVelocity(velocity);
            character.SetRotation(yaw_rotation(command.aim_yaw));
            character.Update(delta_time,
                             JPH::Vec3(0.0F, -game::PLAYER_GRAVITY, 0.0F),
                             physics_system.GetDefaultBroadPhaseLayerFilter(NON_MOVING_LAYER),
                             physics_system.GetDefaultLayerFilter(NON_MOVING_LAYER),
                             JPH::BodyFilter{},
                             JPH::ShapeFilter{},
                             temp_allocator);

            const JPH::RVec3 position = character.GetPosition();
            transform.position = {static_cast<float>(position.GetX()),
                                  static_cast<float>(position.GetY()),
                                  static_cast<float>(position.GetZ())};
            transform.rotation.y = command.aim_yaw;
        }
    }

    void clear() noexcept
    {
        characters.clear();
        JPH::BodyInterface& body_interface = physics_system.GetBodyInterface();
        for (const auto& [key, record] : static_bodies)
        {
            static_cast<void>(key);
            body_interface.RemoveBody(record.body_id);
            body_interface.DestroyBody(record.body_id);
        }
        static_bodies.clear();
    }

    BroadPhaseLayers broad_phase_layers;
    ObjectVsBroadPhaseLayers object_vs_broad_phase_layers;
    ObjectLayerPairs object_layer_pairs;
    JPH::PhysicsSystem physics_system;
    JPH::TempAllocatorImpl temp_allocator;
    JPH::JobSystemSingleThreaded job_system;
    std::unordered_map<std::uint32_t, StaticRecord> static_bodies;
    std::unordered_map<std::uint32_t, CharacterRecord> characters;
};

PhysicsWorld::PhysicsWorld()
{
    ensure_jolt_runtime();
    impl_ = std::make_unique<Impl>();
}

PhysicsWorld::~PhysicsWorld() = default;

void PhysicsWorld::step(World& world, const game::InputCommand& command, float delta_time)
{
    std::vector<EntityInput> commands;
    for (const auto entity : world.view<game::Transform, game::PlayerControlled>())
    {
        commands.push_back({entity, command});
    }
    step(world, commands, delta_time);
}

void PhysicsWorld::step(World& world, std::span<const EntityInput> commands, float delta_time)
{
    if (!std::isfinite(delta_time) || delta_time <= 0.0F)
    {
        SPDLOG_ERROR("Jolt physics requires a positive finite fixed timestep, received {}",
                     delta_time);
        return;
    }
    impl_->reconcile_static_bodies(world);
    impl_->reconcile_characters(world);
    const JPH::EPhysicsUpdateError result =
        impl_->physics_system.Update(delta_time, 1, &impl_->temp_allocator, &impl_->job_system);
    if (result != JPH::EPhysicsUpdateError::None)
    {
        SPDLOG_ERROR("Jolt physics update reported error flags {}",
                     static_cast<unsigned int>(result));
    }
    impl_->update_characters(world, commands, delta_time);
}

void PhysicsWorld::clear() noexcept
{
    if (impl_ != nullptr)
    {
        impl_->clear();
    }
}

std::size_t PhysicsWorld::static_body_count() const noexcept
{
    return impl_ == nullptr ? 0U : impl_->static_bodies.size();
}

std::size_t PhysicsWorld::character_count() const noexcept
{
    return impl_ == nullptr ? 0U : impl_->characters.size();
}

game::Vec3 PhysicsWorld::character_velocity(World::Entity entity) const noexcept
{
    if (impl_ == nullptr)
    {
        return {};
    }
    const auto found = impl_->characters.find(entity_key(entity));
    if (found == impl_->characters.end() || found->second.character == nullptr)
    {
        return {};
    }
    const JPH::Vec3 velocity = found->second.character->GetLinearVelocity();
    return {velocity.GetX(), velocity.GetY(), velocity.GetZ()};
}

std::optional<PhysicsWorld::CharacterState>
PhysicsWorld::character_state(World::Entity entity) const noexcept
{
    if (impl_ == nullptr)
    {
        return std::nullopt;
    }
    const auto found = impl_->characters.find(entity_key(entity));
    if (found == impl_->characters.end() || found->second.character == nullptr)
    {
        return std::nullopt;
    }
    const JPH::RVec3 position = found->second.character->GetPosition();
    const JPH::Vec3 velocity = found->second.character->GetLinearVelocity();
    return CharacterState{{static_cast<float>(position.GetX()),
                           static_cast<float>(position.GetY()),
                           static_cast<float>(position.GetZ())},
                          {velocity.GetX(), velocity.GetY(), velocity.GetZ()},
                          found->second.character->IsSupported()};
}

bool PhysicsWorld::set_character_state(World::Entity entity, const CharacterState& state)
{
    const auto finite = [](const game::Vec3& value)
    { return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z); };
    if (impl_ == nullptr || !finite(state.position) || !finite(state.velocity))
    {
        return false;
    }
    const auto found = impl_->characters.find(entity_key(entity));
    if (found == impl_->characters.end() || found->second.character == nullptr)
    {
        return false;
    }
    found->second.character->SetPosition(to_jolt(state.position));
    found->second.character->SetLinearVelocity(
        JPH::Vec3(state.velocity.x, state.velocity.y, state.velocity.z));
    found->second.grounded_override = state.grounded;
    return true;
}
} // namespace db::sim
