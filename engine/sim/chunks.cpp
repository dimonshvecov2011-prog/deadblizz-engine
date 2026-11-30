#include "sim/chunks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <utility>

namespace db::sim
{
namespace
{
std::int32_t clamp_coordinate(double value) noexcept
{
    if (std::isnan(value))
        return 0;
    if (value <= static_cast<double>(std::numeric_limits<std::int32_t>::min()))
        return std::numeric_limits<std::int32_t>::min();
    if (value >= static_cast<double>(std::numeric_limits<std::int32_t>::max()))
        return std::numeric_limits<std::int32_t>::max();
    return static_cast<std::int32_t>(value);
}

bool coordinate_less(ChunkCoord a, ChunkCoord b) noexcept
{
    return a.z == b.z ? a.x < b.x : a.z < b.z;
}
} // namespace

ChunkManager::ChunkManager(std::int32_t active_radius,
                           std::int32_t hysteresis,
                           std::int32_t chunk_size)
    : active_radius_(std::max<std::int32_t>(0, active_radius)),
      hysteresis_(std::max<std::int32_t>(0, hysteresis)),
      chunk_size_(std::max<std::int32_t>(1, chunk_size))
{
}

ChunkCoord ChunkManager::coordinate_for(Vec3 position) const noexcept
{
    const auto size = static_cast<double>(chunk_size_);
    const auto x = std::floor(static_cast<double>(position.x) / size);
    const auto z = std::floor(static_cast<double>(position.z) / size);
    return {clamp_coordinate(x), clamp_coordinate(z)};
}

bool ChunkManager::is_inside(ChunkCoord coordinate,
                             ChunkCoord center,
                             std::int64_t radius) const noexcept
{
    const auto dx = static_cast<std::int64_t>(coordinate.x) - static_cast<std::int64_t>(center.x);
    const auto dz = static_cast<std::int64_t>(coordinate.z) - static_cast<std::int64_t>(center.z);
    return std::abs(dx) <= radius && std::abs(dz) <= radius;
}

void ChunkManager::add_square(std::vector<ChunkCoord>& coordinates,
                              ChunkCoord center,
                              std::int64_t radius) const
{
    constexpr auto min_coordinate =
        static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min());
    constexpr auto max_coordinate =
        static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
    const auto min_x = std::max(min_coordinate, static_cast<std::int64_t>(center.x) - radius);
    const auto max_x = std::min(max_coordinate, static_cast<std::int64_t>(center.x) + radius);
    const auto min_z = std::max(min_coordinate, static_cast<std::int64_t>(center.z) - radius);
    const auto max_z = std::min(max_coordinate, static_cast<std::int64_t>(center.z) + radius);

    for (auto z = min_z; z <= max_z; ++z)
    {
        for (auto x = min_x; x <= max_x; ++x)
            coordinates.push_back({static_cast<std::int32_t>(x), static_cast<std::int32_t>(z)});
    }
}

void ChunkManager::update(Vec3 position, IChunkLoader* loader)
{
    update(std::span<const Vec3>(&position, 1), loader);
}

void ChunkManager::update(std::span<const Vec3> positions, IChunkLoader* loader)
{
    last_loaded_.clear();
    last_unloaded_.clear();

    std::vector<ChunkCoord> centers;
    centers.reserve(positions.size());
    for (const auto position : positions)
        centers.push_back(coordinate_for(position));
    std::sort(centers.begin(), centers.end(), coordinate_less);
    centers.erase(std::unique(centers.begin(), centers.end()), centers.end());

    std::vector<ChunkCoord> active;
    for (const auto center : centers)
        add_square(active, center, active_radius_);
    std::sort(active.begin(), active.end(), coordinate_less);
    active.erase(std::unique(active.begin(), active.end()), active.end());

    auto next_loaded = active;
    const auto retain_radius =
        static_cast<std::int64_t>(active_radius_) + static_cast<std::int64_t>(hysteresis_);
    for (const auto coordinate : loaded_)
    {
        const auto retained = std::any_of(centers.begin(),
                                          centers.end(),
                                          [&](ChunkCoord center)
                                          { return is_inside(coordinate, center, retain_radius); });
        if (retained &&
            !std::binary_search(active.begin(), active.end(), coordinate, coordinate_less))
            next_loaded.push_back(coordinate);
    }
    std::sort(next_loaded.begin(), next_loaded.end(), coordinate_less);
    next_loaded.erase(std::unique(next_loaded.begin(), next_loaded.end()), next_loaded.end());

    std::set_difference(next_loaded.begin(),
                        next_loaded.end(),
                        loaded_.begin(),
                        loaded_.end(),
                        std::back_inserter(last_loaded_),
                        coordinate_less);
    std::set_difference(loaded_.begin(),
                        loaded_.end(),
                        next_loaded.begin(),
                        next_loaded.end(),
                        std::back_inserter(last_unloaded_),
                        coordinate_less);

    if (loader != nullptr)
    {
        for (const auto coordinate : last_loaded_)
            loader->load(coordinate);
        for (const auto coordinate : last_unloaded_)
            loader->unload(coordinate);
    }

    loaded_ = std::move(next_loaded);
}
} // namespace db::sim
