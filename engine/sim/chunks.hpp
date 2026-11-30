#pragma once

#include "sim/components.hpp"
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace db::sim
{
struct ChunkCoord
{
    std::int32_t x{0};
    std::int32_t z{0};

    friend constexpr bool operator==(const ChunkCoord&, const ChunkCoord&) = default;
    friend constexpr bool operator!=(const ChunkCoord&, const ChunkCoord&) = default;
};

struct ChunkCoordHash
{
    std::size_t operator()(ChunkCoord coordinate) const noexcept
    {
        const auto x = static_cast<std::uint32_t>(coordinate.x);
        const auto z = static_cast<std::uint32_t>(coordinate.z);
        const auto combined = (static_cast<std::uint64_t>(x) << 32U) | z;
        return static_cast<std::size_t>(combined);
    }
};

class IChunkLoader
{
  public:
    virtual ~IChunkLoader() = default;
    virtual void load(ChunkCoord coordinate) = 0;
    virtual void unload(ChunkCoord coordinate) = 0;
};

class ChunkManager
{
  public:
    static constexpr std::int32_t DEFAULT_CHUNK_SIZE = 64;

    explicit ChunkManager(std::int32_t active_radius = 1,
                          std::int32_t hysteresis = 1,
                          std::int32_t chunk_size = DEFAULT_CHUNK_SIZE);

    void update(Vec3 position, IChunkLoader* loader = nullptr);
    void update(std::span<const Vec3> positions, IChunkLoader* loader = nullptr);
    [[nodiscard]] ChunkCoord coordinate_for(Vec3 position) const noexcept;
    [[nodiscard]] const std::vector<ChunkCoord>& loaded() const noexcept
    {
        return loaded_;
    }
    [[nodiscard]] const std::vector<ChunkCoord>& last_loaded() const noexcept
    {
        return last_loaded_;
    }
    [[nodiscard]] const std::vector<ChunkCoord>& last_unloaded() const noexcept
    {
        return last_unloaded_;
    }
    [[nodiscard]] std::size_t active_count() const noexcept
    {
        return loaded_.size();
    }
    [[nodiscard]] std::int32_t chunk_size() const noexcept
    {
        return chunk_size_;
    }

  private:
    [[nodiscard]] bool
    is_inside(ChunkCoord coordinate, ChunkCoord center, std::int64_t radius) const noexcept;
    void
    add_square(std::vector<ChunkCoord>& coordinates, ChunkCoord center, std::int64_t radius) const;

    std::int32_t active_radius_;
    std::int32_t hysteresis_;
    std::int32_t chunk_size_;
    std::vector<ChunkCoord> loaded_;
    std::vector<ChunkCoord> last_loaded_;
    std::vector<ChunkCoord> last_unloaded_;
};
} // namespace db::sim
