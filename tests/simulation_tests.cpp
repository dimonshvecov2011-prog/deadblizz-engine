#include "shared/components.hpp"
#include "sim/simulation.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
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
} // namespace

TEST_CASE("shared game components are available through the simulation API")
{
    STATIC_REQUIRE((std::is_same_v<db::game::Transform, db::sim::Transform>));
    STATIC_REQUIRE((std::is_same_v<db::game::PreviousTransform, db::sim::PreviousTransform>));
    STATIC_REQUIRE((std::is_same_v<db::game::MeshRef, db::sim::MeshRef>));
    STATIC_REQUIRE((std::is_same_v<db::game::Velocity, db::sim::Velocity>));
}

TEST_CASE("simulation demo is deterministic")
{
    db::sim::Simulation first;
    db::sim::Simulation second;
    for (int i = 0; i < 120; ++i)
    {
        first.tick();
        second.tick();
    }

    REQUIRE(first.tick_count() == 120);
    REQUIRE(first.world().entity_count() == 3);
    REQUIRE(second.world().entity_count() == first.world().entity_count());
    const auto first_view = first.world().view<db::game::Transform, db::game::PreviousTransform>();
    const auto second_view =
        second.world().view<db::game::Transform, db::game::PreviousTransform>();
    auto first_it = first_view.begin();
    auto second_it = second_view.begin();
    for (; first_it != first_view.end(); ++first_it, ++second_it)
    {
        const auto& first_transform = first.world().get<db::game::Transform>(*first_it);
        const auto& second_transform = second.world().get<db::game::Transform>(*second_it);
        const auto& first_previous = first.world().get<db::game::PreviousTransform>(*first_it);
        const auto& second_previous = second.world().get<db::game::PreviousTransform>(*second_it);
        REQUIRE(first_transform.position == second_transform.position);
        REQUIRE(first_previous.value.position == second_previous.value.position);
    }
    REQUIRE(second_it == second_view.end());
}

TEST_CASE("World tracks live entities and exposes shared component access")
{
    db::sim::World world;
    REQUIRE(world.entity_count() == 0);

    const auto entity = world.create();
    REQUIRE(world.entity_count() == 1);
    auto& transform = world.emplace<db::game::Transform>(
        entity, db::game::Transform{{1.0F, 2.0F, 3.0F}, {}, {1.0F, 1.0F, 1.0F}});
    REQUIRE((transform.position == db::game::Vec3{1.0F, 2.0F, 3.0F}));
    REQUIRE((world.get<db::sim::Transform>(entity).position == db::sim::Vec3{1.0F, 2.0F, 3.0F}));

    world.destroy(entity);
    REQUIRE(world.entity_count() == 0);
}

TEST_CASE("simulation snapshots transforms before each update for interpolation")
{
    db::sim::Simulation simulation;
    db::sim::World::Entity entity{};
    for (const auto candidate : simulation.world().view<db::game::Transform, db::game::MeshRef>())
    {
        if (simulation.world().get<db::game::MeshRef>(candidate).mesh_id == 0)
        {
            entity = candidate;
            break;
        }
    }

    const float one_tick_distance = 0.5F * static_cast<float>(db::sim::FIXED_DELTA_TIME);
    simulation.tick();
    const auto& previous_after_first_tick =
        simulation.world().get<db::game::PreviousTransform>(entity);
    const auto& current_after_first_tick = simulation.world().get<db::game::Transform>(entity);
    REQUIRE((previous_after_first_tick.value.position == db::game::Vec3{0.0F, 0.0F, 0.0F}));
    REQUIRE((current_after_first_tick.position == db::game::Vec3{one_tick_distance, 0.0F, 0.0F}));
    REQUIRE(
        (db::sim::interpolate(previous_after_first_tick, current_after_first_tick, 0.5F).position ==
         db::game::Vec3{one_tick_distance * 0.5F, 0.0F, 0.0F}));

    simulation.tick();
    const auto& previous = simulation.world().get<db::game::PreviousTransform>(entity);
    const auto& current = simulation.world().get<db::game::Transform>(entity);
    REQUIRE((previous.value.position == db::game::Vec3{one_tick_distance, 0.0F, 0.0F}));
    REQUIRE((current.position ==
             db::game::Vec3{one_tick_distance * 2.0F, std::sin(0.05F) * 0.25F, 0.0F}));

    const auto at_previous = db::sim::interpolate(previous, current, 0.0F);
    const auto at_current = db::sim::interpolate(previous, current, 1.0F);
    const auto before_previous = db::sim::interpolate(previous, current, -1.0F);
    const auto after_current = db::sim::interpolate(previous, current, 2.0F);
    REQUIRE(at_previous.position == previous.value.position);
    REQUIRE(at_current.position == current.position);
    REQUIRE(before_previous.position == previous.value.position);
    REQUIRE(after_current.position == current.position);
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
