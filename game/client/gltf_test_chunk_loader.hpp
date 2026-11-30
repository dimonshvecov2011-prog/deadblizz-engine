#pragma once

#include "assets/asset_data.hpp"
#include "sim/chunks.hpp"

#include <cstddef>
#include <filesystem>
#include <unordered_set>

namespace db::client
{
class GltfTestChunkLoader final : public sim::IChunkLoader
{
  public:
    bool initialize(const std::filesystem::path& scene_path);
    void load(sim::ChunkCoord coordinate) override;
    void unload(sim::ChunkCoord coordinate) override;

    [[nodiscard]] std::size_t loaded_chunk_count() const noexcept
    {
        return loaded_chunks_.size();
    }
    [[nodiscard]] std::size_t template_mesh_count() const noexcept
    {
        return scene_template_.meshes.size();
    }

  private:
    deadblizz::assets::SceneData scene_template_;
    std::unordered_set<sim::ChunkCoord, sim::ChunkCoordHash> loaded_chunks_;
};
} // namespace db::client
