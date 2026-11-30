#pragma once

#include "asset_data.hpp"

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace deadblizz::assets
{
struct MeshBounds
{
    std::array<float, 3> minimum{};
    std::array<float, 3> maximum{};
};

// Returns no bounds for an empty mesh or one containing non-finite positions.
[[nodiscard]] std::optional<MeshBounds> bounds(const MeshData& mesh) noexcept;

class AssetRegistry
{
  public:
    // Scans root recursively. On failure, returns an empty registry and sets error.
    [[nodiscard]] static AssetRegistry scan(const std::filesystem::path& root, std::string& error);

    // Loads a discovered, normalized generic .gltf path once and caches its scene.
    [[nodiscard]] Result<const SceneData*> load(std::string_view relative_path);

    [[nodiscard]] const std::vector<std::string>& paths() const noexcept;
    [[nodiscard]] const std::filesystem::path& asset_root() const noexcept;

  private:
    std::filesystem::path root_;
    std::vector<std::string> paths_;
    std::map<std::string, SceneData, std::less<>> cache_;
};
} // namespace deadblizz::assets
