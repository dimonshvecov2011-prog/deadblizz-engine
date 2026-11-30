#include "editor/scene_editor.hpp"
#include "sim/scene.hpp"
#include "sim/simulation.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

TEST_CASE("Editor Play and Stop restore the exact authored scene and simulation state")
{
    const auto root = std::filesystem::current_path() / "assets";
    std::string asset_error;
    auto assets = deadblizz::assets::AssetRegistry::scan(root, asset_error);
    REQUIRE(asset_error.empty());

    const auto scene_path = root / "scenes" / "test.dbscene";
    const auto scene = db::sim::load_scene_file(scene_path);
    REQUIRE(scene);

    db::sim::Simulation simulation;
    db::editor::SceneEditor editor;
    std::string editor_error;
    REQUIRE(editor.initialize(simulation, std::move(assets), scene_path, &editor_error));
    REQUIRE(editor_error.empty());
    const auto before_hash = simulation.state_hash();
    const auto before_scene =
        db::sim::capture_scene(simulation.world(), simulation.directional_light());
    REQUIRE(before_scene);

    editor.start_play(simulation);
    REQUIRE(editor.is_playing());
    REQUIRE(simulation.player_entity() != entt::null);
    for (int index = 0; index < 20; ++index)
    {
        db::game::InputCommand command{};
        command.tick = simulation.tick_count();
        command.move_x = 1.0F;
        command.aim_yaw = 1.5707963F;
        REQUIRE(simulation.tick(command));
    }
    REQUIRE(simulation.state_hash() != before_hash);

    editor.stop_play(simulation);
    REQUIRE_FALSE(editor.is_playing());
    REQUIRE(simulation.state_hash() == before_hash);
    const auto after_scene =
        db::sim::capture_scene(simulation.world(), simulation.directional_light());
    REQUIRE(after_scene);
    REQUIRE(db::sim::scene_hash(after_scene.value()) == db::sim::scene_hash(before_scene.value()));
}
