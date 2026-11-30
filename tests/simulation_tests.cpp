#include "sim/simulation.hpp"
#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace
{
struct TestLoader final : db::sim::IChunkLoader
{
    std::vector<db::sim::ChunkCoord> loaded;
    std::vector<db::sim::ChunkCoord> unloaded;
    void load(db::sim::ChunkCoord coordinate) override { loaded.push_back(coordinate); }
    void unload(db::sim::ChunkCoord coordinate) override { unloaded.push_back(coordinate); }
};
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
    const auto first_view = first.world().view<db::sim::Transform>();
    const auto second_view = second.world().view<db::sim::Transform>();
    auto first_it = first_view.begin();
    auto second_it = second_view.begin();
    for (; first_it != first_view.end(); ++first_it, ++second_it)
        REQUIRE(first.world().get<db::sim::Transform>(*first_it).position ==
                second.world().get<db::sim::Transform>(*second_it).position);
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
    REQUIRE(manager.active_count() == 1);
    REQUIRE(manager.last_unloaded().size() == 1);
}

TEST_CASE("transform interpolation uses previous and current snapshots")
{
    const db::sim::PreviousTransform previous{{{0.0F, 2.0F, 4.0F}, {}, {1.0F, 1.0F, 1.0F}}};
    const db::sim::Transform current{{10.0F, 4.0F, 8.0F}, {}, {2.0F, 2.0F, 2.0F}};
    const auto result = db::sim::interpolate(previous, current, 0.5F);
    REQUIRE((result.position == db::sim::Vec3{5.0F, 3.0F, 6.0F}));
    REQUIRE((result.scale == db::sim::Vec3{1.5F, 1.5F, 1.5F}));
}
