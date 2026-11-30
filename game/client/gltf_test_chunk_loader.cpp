#include "client/gltf_test_chunk_loader.hpp"

#include "assets/asset_data.hpp"
#include "core/logger.hpp"

#include <utility>

namespace db::client
{
bool GltfTestChunkLoader::initialize(const std::filesystem::path& scene_path)
{
    auto result = deadblizz::assets::load_gltf_scene(scene_path);
    if (!result)
    {
        SPDLOG_ERROR("Could not initialize the glTF chunk test loader for {}: {}",
                     scene_path.string(),
                     result.error());
        return false;
    }
    scene_template_ = std::move(result).value();
    if (scene_template_.meshes.empty())
    {
        SPDLOG_ERROR("The glTF chunk test scene contains no meshes: {}", scene_path.string());
        return false;
    }
    loaded_chunks_.clear();
    SPDLOG_INFO("glTF chunk test loader ready with {} scene meshes", scene_template_.meshes.size());
    return true;
}

void GltfTestChunkLoader::load(sim::ChunkCoord coordinate)
{
    if (scene_template_.meshes.empty())
    {
        return;
    }
    loaded_chunks_.insert(coordinate);
}

void GltfTestChunkLoader::unload(sim::ChunkCoord coordinate)
{
    loaded_chunks_.erase(coordinate);
}
} // namespace db::client
