#include "sim/chunks.hpp"

#include <algorithm>
#include <unordered_set>

namespace db::sim
{
ChunkManager::ChunkManager(std::int32_t active_radius, std::int32_t hysteresis, std::int32_t chunk_size)
    : active_radius_(std::max<std::int32_t>(0, active_radius)), hysteresis_(std::max<std::int32_t>(0, hysteresis)),
      chunk_size_(std::max<std::int32_t>(1, chunk_size))
{
}

ChunkCoord ChunkManager::coordinate_for(Vec3 position) const noexcept
{
    return {static_cast<std::int32_t>(std::floor(position.x / static_cast<float>(chunk_size_))),
            static_cast<std::int32_t>(std::floor(position.z / static_cast<float>(chunk_size_)))};
}

bool ChunkManager::is_inside(ChunkCoord coordinate, ChunkCoord center, std::int32_t radius) const noexcept
{
    return std::abs(coordinate.x - center.x) <= radius && std::abs(coordinate.z - center.z) <= radius;
}

void ChunkManager::update(Vec3 position, IChunkLoader* loader)
{
    const auto next_center = coordinate_for(position);
    last_loaded_.clear();
    last_unloaded_.clear();
    if (!initialized_ || next_center != center_)
    {
        rebuild(next_center, loader);
    }
}

void ChunkManager::rebuild(ChunkCoord next_center, IChunkLoader* loader)
{
    const auto old_loaded = loaded_;
    const auto load_radius = active_radius_;
    const auto retain_radius = active_radius_ + hysteresis_;
    std::vector<ChunkCoord> next_loaded;
    next_loaded.reserve(static_cast<std::size_t>((load_radius * 2 + 1) * (load_radius * 2 + 1)));
    for (std::int32_t z = next_center.z - retain_radius; z <= next_center.z + retain_radius; ++z)
    {
        for (std::int32_t x = next_center.x - retain_radius; x <= next_center.x + retain_radius; ++x)
        {
            const ChunkCoord candidate{x, z};
            if (is_inside(candidate, next_center, load_radius) ||
                (initialized_ && std::find(old_loaded.begin(), old_loaded.end(), candidate) != old_loaded.end()))
            {
                next_loaded.push_back(candidate);
            }
        }
    }
    std::sort(next_loaded.begin(), next_loaded.end(), [](ChunkCoord a, ChunkCoord b) {
        return a.z == b.z ? a.x < b.x : a.z < b.z;
    });
    for (const auto coordinate : next_loaded)
    {
        if (std::find(old_loaded.begin(), old_loaded.end(), coordinate) == old_loaded.end())
        {
            last_loaded_.push_back(coordinate);
            if (loader != nullptr)
                loader->load(coordinate);
        }
    }
    for (const auto coordinate : old_loaded)
    {
        if (std::find(next_loaded.begin(), next_loaded.end(), coordinate) == next_loaded.end())
        {
            last_unloaded_.push_back(coordinate);
            if (loader != nullptr)
                loader->unload(coordinate);
        }
    }
    loaded_ = std::move(next_loaded);
    center_ = next_center;
    initialized_ = true;
}
} // namespace db::sim
