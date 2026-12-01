#include "assets/asset_registry.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

TEST_CASE("AssetRegistry discovers glTF files and caches loaded scenes")
{
    std::string error;
    auto registry = deadblizz::assets::AssetRegistry::scan("assets", error);
    REQUIRE(error.empty());
    REQUIRE_FALSE(registry.paths().empty());
    REQUIRE(std::find(registry.paths().begin(), registry.paths().end(), "m3_test_scene.gltf") !=
            registry.paths().end());

    auto first = registry.load("m3_test_scene.gltf");
    REQUIRE(first);
    REQUIRE(first.value() != nullptr);
    CHECK(first.value()->meshes.size() >= 3U);
    CHECK_FALSE(first.value()->images.empty());

    const deadblizz::assets::SceneData* cached_scene = first.value();
    auto second = registry.load("m3_test_scene.gltf");
    REQUIRE(second);
    CHECK(second.value() == cached_scene);

    const auto ground_bounds = deadblizz::assets::bounds(first.value()->meshes.front());
    REQUIRE(ground_bounds.has_value());
    CHECK(ground_bounds->minimum[0] <= ground_bounds->maximum[0]);
    CHECK(ground_bounds->minimum[1] <= ground_bounds->maximum[1]);
    CHECK(ground_bounds->minimum[2] <= ground_bounds->maximum[2]);
}

TEST_CASE("AssetRegistry rejects paths outside the discovered assets")
{
    std::string error;
    auto registry = deadblizz::assets::AssetRegistry::scan("assets", error);
    REQUIRE(error.empty());
    CHECK_FALSE(registry.load("../README.md"));
    CHECK_FALSE(registry.load("missing.gltf"));
}
