#include "shared/components.hpp"
#include "shared/game_rules.hpp"
#include "sim/simulation.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace
{
struct TestLoader final : db::sim::IChunkLoader
{
    std::vector<db::sim::ChunkCoord> loaded;
    std::vector<db::sim::ChunkCoord> unloaded;

    void load(db::sim::ChunkCoord coordinate) override
    {
        loaded.push_back(coordinate);
    }
    void unload(db::sim::ChunkCoord coordinate) override
    {
        unloaded.push_back(coordinate);
    }
};

std::uint64_t run_replay()
{
    db::sim::Simulation simulation;
    constexpr std::uint64_t REPLAY_TICKS = 360;
    for (std::uint64_t tick = 0; tick < REPLAY_TICKS; ++tick)
    {
        db::game::InputCommand command{};
        command.tick = tick;
        const auto phase = tick % 180;
        command.move_x = phase < 60 ? 1.0F : (phase < 120 ? 0.0F : -1.0F);
        command.move_z = phase < 60 ? 0.0F : (phase < 120 ? 1.0F : 0.0F);
        command.aim_yaw = static_cast<float>(tick) * 0.013F;
        if (tick % 120 == 1)
        {
            command.buttons = static_cast<std::uint8_t>(db::game::InputButton::Jump);
        }
        REQUIRE(simulation.tick(command));
    }
    REQUIRE(simulation.tick_count() == REPLAY_TICKS);
    return simulation.state_hash();
}

bool contains_chunk(const std::vector<db::sim::ChunkCoord>& chunks, db::sim::ChunkCoord target)
{
    for (const auto coordinate : chunks)
    {
        if (coordinate == target)
        {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_CASE("shared game components are available through the simulation API")
{
    STATIC_REQUIRE((std::is_same_v<db::game::Transform, db::sim::Transform>));
    STATIC_REQUIRE((std::is_same_v<db::game::PreviousTransform, db::sim::PreviousTransform>));
    STATIC_REQUIRE((std::is_same_v<db::game::MeshRef, db::sim::MeshRef>));
    STATIC_REQUIRE((std::is_same_v<db::game::Velocity, db::sim::Velocity>));
    STATIC_REQUIRE((std::is_same_v<db::game::Collider, db::sim::Collider>));
    STATIC_REQUIRE((std::is_same_v<db::game::InputCommand, db::sim::InputCommand>));
}

TEST_CASE("World tracks live entities and supports empty tag components")
{
    db::sim::World world;
    REQUIRE(world.entity_count() == 0);

    const auto entity = world.create();
    REQUIRE(world.entity_count() == 1);
    auto& transform = world.emplace<db::game::Transform>(
        entity, db::game::Transform{{1.0F, 2.0F, 3.0F}, {}, {1.0F, 1.0F, 1.0F}});
    world.emplace<db::game::StaticBody>(entity);
    REQUIRE((transform.position == db::game::Vec3{1.0F, 2.0F, 3.0F}));
    REQUIRE((world.get<db::sim::Transform>(entity).position == db::sim::Vec3{1.0F, 2.0F, 3.0F}));
    REQUIRE(world.has<db::game::StaticBody>(entity));

    world.destroy(entity);
    REQUIRE(world.entity_count() == 0);
}

TEST_CASE("identical tick-stamped commands replay to the same hash in one process")
{
    db::sim::Simulation invalid_command_simulation;
    db::game::InputCommand out_of_order{};
    out_of_order.tick = 1;
    const auto initial_hash = invalid_command_simulation.state_hash();
    REQUIRE_FALSE(invalid_command_simulation.tick(out_of_order));
    REQUIRE(invalid_command_simulation.tick_count() == 0);
    REQUIRE(invalid_command_simulation.state_hash() == initial_hash);

    db::game::InputCommand non_finite_command{};
    non_finite_command.move_z = std::numeric_limits<float>::quiet_NaN();
    REQUIRE_FALSE(invalid_command_simulation.tick(non_finite_command));
    REQUIRE(invalid_command_simulation.tick_count() == 0);
    REQUIRE(invalid_command_simulation.state_hash() == initial_hash);

    const auto first_hash = run_replay();
    const auto second_hash = run_replay();
    REQUIRE(first_hash == second_hash);
}

TEST_CASE("CharacterVirtual stops at a static scene crate")
{
    db::sim::Simulation simulation;
    const auto player = simulation.player_entity();
    auto& transform = simulation.world().get<db::game::Transform>(player);
    transform.position = {2.4F, db::game::PLAYER_CAPSULE_HEIGHT * 0.5F, 4.0F};
    simulation.world().get<db::game::PreviousTransform>(player).value = transform;

    constexpr std::uint64_t TEST_TICKS = 180;
    for (std::uint64_t tick = 0; tick < TEST_TICKS; ++tick)
    {
        db::game::InputCommand command{};
        command.tick = tick;
        command.move_z = -1.0F;
        command.aim_yaw = 3.14159265F;
        REQUIRE(simulation.tick(command));
    }

    const auto& position = simulation.world().get<db::game::Transform>(player).position;
    REQUIRE(position.y > 0.65F);
    REQUIRE(position.z > -0.8F);
    REQUIRE(position.z < -0.2F);
    REQUIRE(simulation.physics().character_count() == 1);
}

TEST_CASE("network players receive independent validated tick inputs")
{
    db::sim::Simulation simulation;
    const auto first = simulation.add_network_player(11, {}, "First");
    const auto second = simulation.add_network_player(22, {12.0F, 0.9F, 12.0F}, "Second");
    REQUIRE(first == simulation.player_entity());
    REQUIRE(second != entt::null);
    REQUIRE(second != first);

    db::game::InputCommand first_command{};
    first_command.move_x = 1.0F;
    db::game::InputCommand second_command{};
    second_command.tick = 0;
    second_command.move_z = -1.0F;
    const std::array inputs{db::sim::EntityInput{first, first_command},
                            db::sim::EntityInput{second, second_command}};
    REQUIRE(simulation.tick(inputs));
    REQUIRE(simulation.physics().character_velocity(first).x > 0.0F);
    REQUIRE(simulation.physics().character_velocity(second).z < 0.0F);

    const auto hash = simulation.state_hash();
    auto duplicate_inputs = inputs;
    duplicate_inputs[0].command.tick = 1;
    duplicate_inputs[1].command.tick = 1;
    duplicate_inputs[1].entity = first;
    REQUIRE_FALSE(simulation.tick(duplicate_inputs));
    REQUIRE(simulation.tick_count() == 1);
    REQUIRE(simulation.state_hash() == hash);
}

TEST_CASE("network player IDs create and remove entities without stale physics state")
{
    db::sim::Simulation simulation;
    REQUIRE(simulation.add_network_player(0, {}, "Invalid") == entt::null);
    const auto primary = simulation.player_entity();
    REQUIRE(simulation.add_network_player(31, {}, "Primary") == primary);
    REQUIRE(simulation.add_network_player(31, {}, "Duplicate") == entt::null);
    REQUIRE(simulation.network_player(31) == primary);

    const auto secondary = simulation.add_network_player(32, {20.0F, 0.9F, 20.0F}, "Secondary");
    REQUIRE(secondary != entt::null);
    REQUIRE(simulation.world().get<db::game::NetworkEntityId>(secondary).value == 32);
    REQUIRE(simulation.world().get<db::game::MeshRef>(secondary).mesh_index == 2);
    simulation.tick();
    REQUIRE(simulation.physics().character_count() == 2);

    REQUIRE(simulation.remove_network_player(31));
    REQUIRE(simulation.player_entity() == entt::null);
    REQUIRE(simulation.network_player(31) == entt::null);
    REQUIRE_FALSE(simulation.remove_network_player(31));
    simulation.tick();
    REQUIRE(simulation.physics().character_count() == 1);

    REQUIRE(simulation.remove_network_player(32));
    simulation.tick();
    REQUIRE(simulation.physics().character_count() == 0);
    const auto replacement = simulation.add_network_player(31, {1.0F, 1.0F, 1.0F}, "Replacement");
    REQUIRE(replacement != entt::null);
    REQUIRE(simulation.network_player(31) == replacement);
}

TEST_CASE("CharacterVirtual state can be read and restored")
{
    db::sim::Simulation simulation;
    const auto player = simulation.player_entity();
    REQUIRE_FALSE(simulation.physics().character_state(player).has_value());
    simulation.tick();
    REQUIRE(simulation.physics().character_state(player).has_value());

    const db::sim::PhysicsWorld::CharacterState restored{
        {2.0F, 3.0F, -4.0F}, {0.5F, 0.0F, 0.25F}, true};
    REQUIRE(simulation.physics().set_character_state(player, restored));
    const auto state = simulation.physics().character_state(player);
    REQUIRE(state.has_value());
    REQUIRE(state->position == restored.position);
    REQUIRE(state->velocity == restored.velocity);

    auto invalid = restored;
    invalid.position.x = std::numeric_limits<float>::infinity();
    REQUIRE_FALSE(simulation.physics().set_character_state(player, invalid));

    db::game::InputCommand jump{};
    jump.tick = simulation.tick_count();
    jump.buttons = static_cast<std::uint8_t>(db::game::InputButton::Jump);
    REQUIRE(simulation.tick(jump));
    REQUIRE(simulation.physics().character_velocity(player).y > 0.0F);
}

TEST_CASE("Jolt refreshes a static body after its ECS transform changes")
{
    db::sim::World world;
    db::sim::PhysicsWorld physics;

    const auto ground = world.create();
    world.emplace<db::game::Transform>(
        ground, db::game::Transform{{0.0F, -0.1F, 0.0F}, {}, {1.0F, 1.0F, 1.0F}});
    world.emplace<db::game::Collider>(
        ground, db::game::Collider{db::game::ColliderShape::Box, {50.0F, 0.1F, 50.0F}, 0.0F, 0.0F});
    world.emplace<db::game::StaticBody>(ground);

    const auto crate = world.create();
    world.emplace<db::game::Transform>(
        crate, db::game::Transform{{20.0F, 0.5F, 0.0F}, {}, {1.0F, 1.0F, 1.0F}});
    world.emplace<db::game::Collider>(
        crate, db::game::Collider{db::game::ColliderShape::Box, {0.5F, 0.5F, 0.5F}, 0.0F, 0.0F});
    world.emplace<db::game::StaticBody>(crate);

    const auto player = world.create();
    world.emplace<db::game::Transform>(
        player, db::game::Transform{{0.0F, 0.9F, 0.0F}, {}, {1.0F, 1.0F, 1.0F}});
    world.emplace<db::game::Collider>(player,
                                      db::game::Collider{db::game::ColliderShape::Capsule,
                                                         {},
                                                         db::game::PLAYER_CAPSULE_RADIUS,
                                                         db::game::PLAYER_CAPSULE_HEIGHT});
    world.emplace<db::game::PlayerControlled>(player);

    db::game::InputCommand command{};
    physics.step(world, command, static_cast<float>(db::sim::FIXED_DELTA_TIME));
    REQUIRE(physics.static_body_count() == 2);
    world.get<db::game::Transform>(crate).position.x = 3.0F;

    for (std::uint64_t tick = 1; tick <= 120; ++tick)
    {
        command.tick = tick;
        command.move_x = 1.0F;
        physics.step(world, command, static_cast<float>(db::sim::FIXED_DELTA_TIME));
    }

    const auto& position = world.get<db::game::Transform>(player).position;
    REQUIRE(position.x > 1.0F);
    REQUIRE(position.x < 2.4F);
    REQUIRE(position.y > 0.65F);
}

TEST_CASE("unloading a chunk removes its ECS colliders and Jolt static bodies")
{
    db::sim::Simulation simulation;
    simulation.tick();
    constexpr std::size_t COLLIDERS_PER_CHUNK = 6;
    REQUIRE(simulation.chunk_entity_count({0, 0}) == COLLIDERS_PER_CHUNK);
    REQUIRE(simulation.physics().static_body_count() ==
            simulation.chunks().active_count() * COLLIDERS_PER_CHUNK);

    constexpr std::uint64_t TRAVEL_TICKS = 3000;
    for (std::uint64_t tick = 1; tick <= TRAVEL_TICKS; ++tick)
    {
        db::game::InputCommand command{};
        command.tick = tick;
        command.move_x = 1.0F;
        command.aim_yaw = 1.57079633F;
        REQUIRE(simulation.tick(command));
    }

    REQUIRE_FALSE(contains_chunk(simulation.chunks().loaded(), {0, 0}));
    REQUIRE(simulation.chunk_entity_count({0, 0}) == 0);
    REQUIRE(simulation.physics().static_body_count() ==
            simulation.chunks().active_count() * COLLIDERS_PER_CHUNK);
}

TEST_CASE("simulation snapshots player transforms before each fixed tick")
{
    db::sim::Simulation simulation;
    const auto entity = simulation.player_entity();
    const auto initial = simulation.world().get<db::game::Transform>(entity);
    db::game::InputCommand command{};
    command.tick = 0;
    command.move_x = 1.0F;
    REQUIRE(simulation.tick(command));

    const auto& previous = simulation.world().get<db::game::PreviousTransform>(entity);
    const auto& current = simulation.world().get<db::game::Transform>(entity);
    REQUIRE(previous.value.position == initial.position);
    REQUIRE(db::sim::interpolate(previous, current, 0.0F).position == previous.value.position);
    REQUIRE(db::sim::interpolate(previous, current, 1.0F).position == current.position);
    REQUIRE(db::sim::interpolate(previous, current, -1.0F).position == previous.value.position);
    REQUIRE(db::sim::interpolate(previous, current, 2.0F).position == current.position);
}

TEST_CASE("chunk manager retains boundary chunks during hysteresis")
{
    db::sim::ChunkManager manager(0, 1, 10);
    TestLoader loader;
    manager.update({1.0F, 0.0F, 1.0F}, &loader);
    REQUIRE(manager.active_count() == 1);
    manager.update({10.1F, 0.0F, 1.0F}, &loader);
    REQUIRE(manager.active_count() == 2);
    REQUIRE(manager.last_unloaded().empty());
    manager.update({20.1F, 0.0F, 1.0F}, &loader);
    REQUIRE(manager.active_count() == 2);
    REQUIRE(manager.last_unloaded().size() == 1);
    REQUIRE((manager.loaded()[0] == db::sim::ChunkCoord{1, 0}));
    REQUIRE((manager.loaded()[1] == db::sim::ChunkCoord{2, 0}));
}

TEST_CASE("chunk manager unions multiple interest positions deterministically")
{
    db::sim::ChunkManager manager(0, 0, 64);
    TestLoader loader;
    const std::array positions{db::sim::Vec3{1.0F, 0.0F, 1.0F},
                               db::sim::Vec3{129.0F, 0.0F, 1.0F},
                               db::sim::Vec3{-1.0F, 0.0F, -1.0F}};
    manager.update(positions, &loader);

    REQUIRE(manager.active_count() == 3);
    REQUIRE((manager.loaded()[0] == db::sim::ChunkCoord{-1, -1}));
    REQUIRE((manager.loaded()[1] == db::sim::ChunkCoord{0, 0}));
    REQUIRE((manager.loaded()[2] == db::sim::ChunkCoord{2, 0}));
    REQUIRE(loader.loaded == manager.loaded());
    REQUIRE(manager.coordinate_for({-64.01F, 0.0F, -0.01F}) == db::sim::ChunkCoord{-2, -1});

    const std::array reordered{positions[2], positions[0], positions[1]};
    manager.update(reordered, &loader);
    REQUIRE(manager.last_loaded().empty());
    REQUIRE(manager.last_unloaded().empty());

    manager.update(std::span<const db::sim::Vec3>{}, &loader);
    REQUIRE(manager.active_count() == 0);
    REQUIRE(manager.last_unloaded().size() == 3);
    REQUIRE(loader.unloaded == manager.last_unloaded());
}
