#include "shared/components.hpp"
#include "sim/scene.hpp"
#include "sim/scene_history.hpp"
#include "sim/simulation.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
std::filesystem::path temporary_scene_path()
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() /
           ("deadblizz_scene_test_" + std::to_string(stamp) + ".dbscene");
}

void write_text(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    REQUIRE(file.good());
    file << text;
    REQUIRE(file.good());
}

std::filesystem::path fixture_path()
{
    return std::filesystem::current_path() / "assets" / "scenes" / "test.dbscene";
}
} // namespace

TEST_CASE(".dbscene round-trip preserves stable IDs and canonical state hash")
{
    auto loaded = db::sim::load_scene_file(fixture_path());
    REQUIRE(loaded);
    const auto original = loaded.value();
    REQUIRE(original.entities.size() == 7);

    const auto path = temporary_scene_path();
    const auto saved = db::sim::save_scene_file(path, original);
    REQUIRE(saved);
    auto round_trip = db::sim::load_scene_file(path);
    std::filesystem::remove(path);
    REQUIRE(round_trip);
    REQUIRE(db::sim::scene_hash(round_trip.value()) == db::sim::scene_hash(original));
    REQUIRE(round_trip.value().entities == original.entities);
    REQUIRE(round_trip.value().entities.front().id == 1);
    REQUIRE(round_trip.value().entities.back().id == 7);
    REQUIRE(round_trip.value().entities[0].mesh->asset_path == "m3_test_scene.gltf");
}

TEST_CASE(".dbscene rejects unknown versions, corrupt JSON, invalid IDs and unknown components")
{
    const auto path = temporary_scene_path();
    const std::string valid =
        R"({"format":"deadblizz_scene","version":1,"directional_light":{"direction":[0,1,0],"color":[1,1,1],"ambient_strength":0.2},"entities":[{"id":1,"name":"One","components":{"Transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]}}}]})";

    write_text(path, "{");
    const auto corrupt = db::sim::load_scene_file(path);
    REQUIRE_FALSE(corrupt);
    REQUIRE(corrupt.error().find("invalid .dbscene JSON") != std::string::npos);

    std::string bad_version = valid;
    bad_version.replace(bad_version.find("\"version\":1"), 11, "\"version\":99");
    write_text(path, bad_version);
    const auto version = db::sim::load_scene_file(path);
    REQUIRE_FALSE(version);
    REQUIRE(version.error().find("unsupported .dbscene version") != std::string::npos);

    std::string bad_id = valid;
    bad_id.replace(bad_id.find("\"id\":1"), 6, "\"id\":0");
    write_text(path, bad_id);
    const auto id = db::sim::load_scene_file(path);
    REQUIRE_FALSE(id);
    REQUIRE(id.error().find("stable id") != std::string::npos);

    std::string unknown_component = valid;
    unknown_component.replace(
        unknown_component.find("\"Transform\":"), 12, "\"UnknownThing\":{},\"Transform\":");
    write_text(path, unknown_component);
    const auto component = db::sim::load_scene_file(path);
    REQUIRE_FALSE(component);
    REQUIRE(component.error().find("unknown component") != std::string::npos);
    std::filesystem::remove(path);
}

TEST_CASE("World resolves persistent IDs independently of EnTT handles")
{
    db::sim::World world;
    const auto first = world.create_with_id(9001, "Persistent");
    const auto second = world.create();
    REQUIRE(first != entt::null);
    REQUIRE(second != entt::null);
    REQUIRE(world.stable_id(first) == 9001);
    REQUIRE(world.find(9001) == first);
    REQUIRE(world.stable_id(second) == 9002);
    REQUIRE(world.find(9002) == second);
    REQUIRE(world.create_with_id(9001, "Duplicate") == entt::null);
}

TEST_CASE("scene command history supports at least 100 undo and redo steps")
{
    auto loaded = db::sim::load_scene_file(fixture_path());
    REQUIRE(loaded);
    db::sim::SceneDocument current = loaded.value();
    db::sim::SceneHistory history;
    for (int index = 0; index < 120; ++index)
    {
        auto before = current;
        current.entities.front().transform.position.x += 1.0F;
        history.commit("Move entity", std::move(before), current);
    }
    REQUIRE(history.size() == 120);
    REQUIRE(history.can_undo());
    REQUIRE(history.can_redo() == false);
    for (int index = 0; index < 120; ++index)
    {
        auto previous = history.undo();
        REQUIRE(previous);
        current = std::move(*previous);
    }
    REQUIRE_FALSE(history.can_undo());
    REQUIRE(db::sim::scene_hash(current) == db::sim::scene_hash(loaded.value()));
    for (int index = 0; index < 120; ++index)
    {
        auto next = history.redo();
        REQUIRE(next);
        current = std::move(*next);
    }
    REQUIRE_FALSE(history.can_redo());
    REQUIRE(current.entities.front().transform.position.x ==
            loaded.value().entities.front().transform.position.x + 120.0F);
}

TEST_CASE("Play/Stop scene restore returns the exact headless simulation state")
{
    auto loaded = db::sim::load_scene_file(fixture_path());
    REQUIRE(loaded);
    const auto saved_scene = loaded.value();
    db::sim::Simulation simulation;
    std::string error;
    REQUIRE(simulation.replace_scene(saved_scene, &error));
    const auto before_hash = simulation.state_hash();

    for (std::uint64_t tick = 0; tick < 20; ++tick)
    {
        db::game::InputCommand command{};
        command.tick = simulation.tick_count();
        command.move_x = 1.0F;
        command.aim_yaw = 1.5707963F;
        REQUIRE(simulation.tick(command));
    }
    REQUIRE(simulation.state_hash() != before_hash);
    REQUIRE(simulation.replace_scene(saved_scene, &error));
    REQUIRE(simulation.state_hash() == before_hash);
    auto restored = db::sim::capture_scene(simulation.world(), simulation.directional_light());
    REQUIRE(restored);
    REQUIRE(db::sim::scene_hash(restored.value()) == db::sim::scene_hash(saved_scene));
    REQUIRE(simulation.uses_authored_scene());
    REQUIRE(simulation.chunks().active_count() == 0);
}
