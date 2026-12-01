#pragma once

#include "sim/chunks.hpp"
#include "sim/physics_world.hpp"
#include "sim/scene.hpp"
#include "sim/tick_rate.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace db::sim
{
[[nodiscard]] inline Transform
interpolate(const PreviousTransform& previous, const Transform& current, float alpha) noexcept
{
    alpha = std::clamp(alpha, 0.0F, 1.0F);
    const auto blend = [alpha](float before, float after)
    { return before + (after - before) * alpha; };
    return {{blend(previous.value.position.x, current.position.x),
             blend(previous.value.position.y, current.position.y),
             blend(previous.value.position.z, current.position.z)},
            {blend(previous.value.rotation.x, current.rotation.x),
             blend(previous.value.rotation.y, current.rotation.y),
             blend(previous.value.rotation.z, current.rotation.z)},
            {blend(previous.value.scale.x, current.scale.x),
             blend(previous.value.scale.y, current.scale.y),
             blend(previous.value.scale.z, current.scale.z)}};
}

class Simulation final
{
  public:
    Simulation();
    void reset();
    [[nodiscard]] bool replace_scene(const SceneDocument& scene, std::string* error = nullptr);
    void tick();
    [[nodiscard]] bool tick(const InputCommand& command);
    [[nodiscard]] bool tick(std::span<const EntityInput> inputs);
    [[nodiscard]] World::Entity
    add_network_player(std::uint32_t id, game::Vec3 spawn, std::string name);
    [[nodiscard]] bool remove_network_player(std::uint32_t id);
    [[nodiscard]] World::Entity network_player(std::uint32_t id) const noexcept;
    void fixed_update()
    {
        tick();
    }
    [[nodiscard]] bool fixed_update(const InputCommand& command)
    {
        return tick(command);
    }
    void set_chunk_loader(IChunkLoader* loader) noexcept
    {
        chunk_loader_ = loader;
    }

    [[nodiscard]] std::uint64_t tick_count() const noexcept
    {
        return tick_count_;
    }
    [[nodiscard]] std::uint64_t state_hash() const noexcept;
    [[nodiscard]] World& world() noexcept
    {
        return world_;
    }
    [[nodiscard]] const World& world() const noexcept
    {
        return world_;
    }
    [[nodiscard]] ChunkManager& chunks() noexcept
    {
        return chunks_;
    }
    [[nodiscard]] const ChunkManager& chunks() const noexcept
    {
        return chunks_;
    }
    [[nodiscard]] PhysicsWorld& physics() noexcept
    {
        return physics_;
    }
    [[nodiscard]] const PhysicsWorld& physics() const noexcept
    {
        return physics_;
    }
    [[nodiscard]] World::Entity player_entity() const noexcept
    {
        return player_entity_;
    }
    [[nodiscard]] std::size_t chunk_entity_count(ChunkCoord coordinate) const noexcept;
    [[nodiscard]] const game::DirectionalLight& directional_light() const noexcept
    {
        return directional_light_;
    }
    [[nodiscard]] bool uses_authored_scene() const noexcept
    {
        return authored_scene_;
    }

  private:
    void spawn_player();
    void load_chunk_content(ChunkCoord coordinate);
    void unload_chunk_content(ChunkCoord coordinate);
    void update_chunk_lifecycle();

    World world_;
    PhysicsWorld physics_;
    ChunkManager chunks_;
    IChunkLoader* chunk_loader_{nullptr};
    World::Entity player_entity_{};
    std::unordered_map<ChunkCoord, std::vector<World::Entity>, ChunkCoordHash> chunk_entities_;
    std::unordered_map<std::uint32_t, World::Entity> network_players_;
    InputCommand last_command_{};
    game::DirectionalLight directional_light_{};
    std::uint64_t tick_count_{0};
    bool authored_scene_{false};
};
} // namespace db::sim
