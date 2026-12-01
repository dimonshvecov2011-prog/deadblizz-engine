#include "sim/simulation.hpp"

#include "shared/game_rules.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>

namespace db::sim
{
namespace
{
struct CrateDefinition
{
    Vec3 offset;
    Vec3 scale;
};

constexpr std::array<CrateDefinition, 5> CRATES{{
    {{-3.2F, 0.45F, -1.7F}, {1.2F, 0.9F, 1.0F}},
    {{-1.1F, 0.55F, -2.0F}, {1.15F, 1.1F, 1.05F}},
    {{-1.1F, 1.62F, -2.0F}, {0.88F, 1.0F, 0.9F}},
    {{2.4F, 0.65F, -1.5F}, {1.35F, 1.3F, 1.25F}},
    {{3.7F, 0.4F, 2.4F}, {0.95F, 0.8F, 0.95F}},
}};

void hash_u64(std::uint64_t& hash, std::uint64_t value) noexcept
{
    for (unsigned int byte = 0; byte < 8; ++byte)
    {
        hash ^= (value >> (byte * 8U)) & 0xffU;
        hash *= 1099511628211ULL;
    }
}

void hash_float(std::uint64_t& hash, float value) noexcept
{
    hash_u64(hash, std::bit_cast<std::uint32_t>(value));
}
} // namespace

Simulation::Simulation() : chunks_(1, 1, ChunkManager::DEFAULT_CHUNK_SIZE)
{
    reset();
}

void Simulation::spawn_player()
{
    player_entity_ = world_.create();
    world_.get<Name>(player_entity_).value = "Player";
    const Transform transform{
        {0.0F, game::PLAYER_CAPSULE_HEIGHT * 0.5F, 4.0F}, {}, {1.0F, 1.0F, 1.0F}};
    world_.emplace<Transform>(player_entity_, transform);
    world_.emplace<PreviousTransform>(player_entity_, PreviousTransform{transform});
    world_.emplace<MeshRef>(player_entity_, MeshRef{"m3_test_scene.gltf", 2});
    world_.emplace<Collider>(
        player_entity_,
        Collider{
            ColliderShape::Capsule, {}, game::PLAYER_CAPSULE_RADIUS, game::PLAYER_CAPSULE_HEIGHT});
    world_.emplace<PlayerControlled>(player_entity_);
}

void Simulation::reset()
{
    authored_scene_ = false;
    physics_.clear();
    chunks_.update(std::span<const Vec3>{}, nullptr);
    for (const auto coordinate : chunks_.last_unloaded())
    {
        unload_chunk_content(coordinate);
        if (chunk_loader_ != nullptr)
        {
            chunk_loader_->unload(coordinate);
        }
    }
    world_.clear();
    chunk_entities_.clear();
    network_players_.clear();
    tick_count_ = 0;
    last_command_ = {};
    spawn_player();
}

bool Simulation::replace_scene(const SceneDocument& scene, std::string* error)
{
    const auto validation = validate_scene(scene);
    if (!validation)
    {
        if (error != nullptr)
        {
            *error = validation.error();
        }
        return false;
    }

    physics_.clear();
    chunks_.update(std::span<const Vec3>{}, nullptr);
    for (const auto coordinate : chunks_.last_unloaded())
    {
        if (chunk_loader_ != nullptr)
        {
            chunk_loader_->unload(coordinate);
        }
    }
    chunk_entities_.clear();
    network_players_.clear();
    player_entity_ = entt::null;
    if (const auto applied = apply_scene(world_, scene); !applied)
    {
        if (error != nullptr)
        {
            *error = applied.error();
        }
        return false;
    }
    for (const auto entity : world_.view<PlayerControlled>())
    {
        if (player_entity_ != entt::null)
        {
            if (error != nullptr)
            {
                *error = "a scene may contain at most one PlayerControlled entity";
            }
            world_.clear();
            return false;
        }
        player_entity_ = entity;
    }
    directional_light_ = scene.directional_light;
    tick_count_ = 0;
    last_command_ = {};
    authored_scene_ = true;
    if (error != nullptr)
    {
        error->clear();
    }
    return true;
}

void Simulation::tick()
{
    InputCommand neutral{};
    neutral.tick = tick_count_;
    static_cast<void>(tick(neutral));
}

bool Simulation::tick(const InputCommand& command)
{
    if (command.tick != tick_count_ || !std::isfinite(command.move_x) ||
        !std::isfinite(command.move_z) || !std::isfinite(command.aim_yaw))
    {
        return false;
    }

    if (world_.valid(player_entity_) && world_.has<PlayerControlled>(player_entity_))
    {
        const EntityInput input{player_entity_, command};
        return tick(std::span<const EntityInput>(&input, 1));
    }
    return tick(std::span<const EntityInput>{});
}

bool Simulation::tick(std::span<const EntityInput> inputs)
{
    std::unordered_set<std::uint32_t> seen_entities;
    for (const auto& input : inputs)
    {
        if (input.command.tick != tick_count_ || !std::isfinite(input.command.move_x) ||
            !std::isfinite(input.command.move_z) || !std::isfinite(input.command.aim_yaw) ||
            !world_.valid(input.entity) || !world_.has<PlayerControlled>(input.entity) ||
            !seen_entities.insert(static_cast<std::uint32_t>(input.entity)).second)
        {
            return false;
        }
    }

    last_command_ = {};
    last_command_.tick = tick_count_;
    for (const auto& input : inputs)
    {
        if (input.entity == player_entity_)
        {
            last_command_ = input.command;
            break;
        }
    }
    for (const auto entity : world_.view<Transform, PreviousTransform>())
    {
        world_.get<PreviousTransform>(entity).value = world_.get<Transform>(entity);
    }

    update_chunk_lifecycle();
    physics_.step(world_, inputs, static_cast<float>(FIXED_DELTA_TIME));
    ++tick_count_;
    return true;
}

World::Entity Simulation::add_network_player(std::uint32_t id, game::Vec3 spawn, std::string name)
{
    if (id == 0 || network_players_.contains(id))
    {
        return entt::null;
    }
    for (const auto entity : world_.view<game::NetworkEntityId>())
    {
        if (world_.get<game::NetworkEntityId>(entity).value == id)
        {
            return entt::null;
        }
    }

    World::Entity entity = entt::null;
    if (world_.valid(player_entity_) && world_.has<PlayerControlled>(player_entity_) &&
        !world_.has<game::NetworkEntityId>(player_entity_))
    {
        entity = player_entity_;
    }
    else
    {
        for (const auto candidate : world_.view<PlayerControlled>())
        {
            if (!world_.has<game::NetworkEntityId>(candidate))
            {
                entity = candidate;
                break;
            }
        }
    }

    if (entity == entt::null)
    {
        entity = world_.create();
        if (entity == entt::null)
        {
            return entt::null;
        }
        const Transform transform{spawn, {}, {1.0F, 1.0F, 1.0F}};
        world_.emplace<Transform>(entity, transform);
        world_.emplace<PreviousTransform>(entity, PreviousTransform{transform});
        world_.emplace<MeshRef>(entity, MeshRef{"m3_test_scene.gltf", 2});
        world_.emplace<Collider>(entity,
                                 Collider{ColliderShape::Capsule,
                                          {},
                                          game::PLAYER_CAPSULE_RADIUS,
                                          game::PLAYER_CAPSULE_HEIGHT});
        world_.emplace<PlayerControlled>(entity);
    }
    if (world_.has<game::NetworkEntityId>(entity))
    {
        return entt::null;
    }
    world_.get<Name>(entity).value = std::move(name);
    world_.emplace<game::NetworkEntityId>(entity, game::NetworkEntityId{id});
    network_players_.emplace(id, entity);
    if (player_entity_ == entt::null)
    {
        player_entity_ = entity;
    }
    return entity;
}

bool Simulation::remove_network_player(std::uint32_t id)
{
    const auto found = network_players_.find(id);
    if (found == network_players_.end())
    {
        return false;
    }
    const World::Entity entity = found->second;
    network_players_.erase(found);
    if (world_.valid(entity) && world_.has<game::NetworkEntityId>(entity) &&
        world_.get<game::NetworkEntityId>(entity).value == id)
    {
        if (player_entity_ == entity)
        {
            player_entity_ = entt::null;
        }
        world_.destroy(entity);
    }
    return true;
}

World::Entity Simulation::network_player(std::uint32_t id) const noexcept
{
    const auto found = network_players_.find(id);
    if (found == network_players_.end() || !world_.valid(found->second) ||
        !world_.has<game::NetworkEntityId>(found->second) ||
        world_.get<game::NetworkEntityId>(found->second).value != id)
    {
        return entt::null;
    }
    return found->second;
}

void Simulation::load_chunk_content(ChunkCoord coordinate)
{
    if (chunk_entities_.contains(coordinate))
    {
        return;
    }

    auto& entities = chunk_entities_[coordinate];
    const float center_x =
        static_cast<float>(coordinate.x) * static_cast<float>(chunks_.chunk_size());
    const float center_z =
        static_cast<float>(coordinate.z) * static_cast<float>(chunks_.chunk_size());

    const auto create_static_mesh =
        [&](std::uint32_t mesh_index, Transform transform, Collider collider, std::string name)
    {
        const auto entity = world_.create();
        world_.get<Name>(entity).value = std::move(name);
        world_.emplace<Transform>(entity, transform);
        world_.emplace<PreviousTransform>(entity, PreviousTransform{transform});
        world_.emplace<MeshRef>(entity, MeshRef{"m3_test_scene.gltf", mesh_index});
        world_.emplace<Collider>(entity, collider);
        world_.emplace<StaticBody>(entity);
        entities.push_back(entity);
    };

    const Transform ground_transform{
        {center_x, -game::SCENE_GROUND_THICKNESS * 0.5F, center_z}, {}, {3.2F, 1.0F, 3.2F}};
    const Collider ground_collider{
        ColliderShape::Box, {10.0F, game::SCENE_GROUND_THICKNESS * 0.5F, 10.0F}, 0.0F, 0.0F};
    create_static_mesh(0, ground_transform, ground_collider, "Ground");

    std::size_t crate_index = 0;
    for (const auto& crate : CRATES)
    {
        const Transform transform{
            {center_x + crate.offset.x, crate.offset.y, center_z + crate.offset.z},
            {},
            crate.scale};
        const Collider collider{ColliderShape::Box, {0.5F, 0.5F, 0.5F}, 0.0F, 0.0F};
        create_static_mesh(1, transform, collider, "Crate " + std::to_string(++crate_index));
    }
}

void Simulation::unload_chunk_content(ChunkCoord coordinate)
{
    const auto found = chunk_entities_.find(coordinate);
    if (found == chunk_entities_.end())
    {
        return;
    }
    for (const auto entity : found->second)
    {
        if (world_.valid(entity))
        {
            world_.destroy(entity);
        }
    }
    chunk_entities_.erase(found);
}

void Simulation::update_chunk_lifecycle()
{
    if (authored_scene_)
    {
        return;
    }
    std::array<Vec3, 1> interests{};
    std::span<const Vec3> positions;
    if (world_.valid(player_entity_) && world_.has<Transform>(player_entity_))
    {
        interests[0] = world_.get<Transform>(player_entity_).position;
        positions = std::span<const Vec3>(interests);
    }
    chunks_.update(positions, nullptr);

    for (const auto coordinate : chunks_.last_loaded())
    {
        load_chunk_content(coordinate);
        if (chunk_loader_ != nullptr)
        {
            chunk_loader_->load(coordinate);
        }
    }
    for (const auto coordinate : chunks_.last_unloaded())
    {
        unload_chunk_content(coordinate);
        if (chunk_loader_ != nullptr)
        {
            chunk_loader_->unload(coordinate);
        }
    }
}

std::size_t Simulation::chunk_entity_count(ChunkCoord coordinate) const noexcept
{
    const auto found = chunk_entities_.find(coordinate);
    return found == chunk_entities_.end() ? 0U : found->second.size();
}

std::uint64_t Simulation::state_hash() const noexcept
{
    std::uint64_t hash = 14695981039346656037ULL;
    hash_u64(hash, static_cast<std::uint64_t>(world_.entity_count()));
    hash_u64(hash, static_cast<std::uint64_t>(physics_.static_body_count()));
    hash_u64(hash, static_cast<std::uint64_t>(physics_.character_count()));
    hash_u64(hash, tick_count_);
    hash_u64(hash, last_command_.tick);
    hash_float(hash, last_command_.move_x);
    hash_float(hash, last_command_.move_z);
    hash_float(hash, last_command_.aim_yaw);
    hash_u64(hash, last_command_.buttons);

    for (const auto entity : world_.view<Transform, PreviousTransform>())
    {
        const auto& current = world_.get<Transform>(entity);
        const auto& previous = world_.get<PreviousTransform>(entity).value;
        hash_u64(hash, world_.stable_id(entity));
        for (const float value : {current.position.x,
                                  current.position.y,
                                  current.position.z,
                                  current.rotation.x,
                                  current.rotation.y,
                                  current.rotation.z,
                                  current.scale.x,
                                  current.scale.y,
                                  current.scale.z,
                                  previous.position.x,
                                  previous.position.y,
                                  previous.position.z,
                                  previous.rotation.x,
                                  previous.rotation.y,
                                  previous.rotation.z,
                                  previous.scale.x,
                                  previous.scale.y,
                                  previous.scale.z})
        {
            hash_float(hash, value);
        }
    }
    for (const auto entity : world_.view<Transform, PlayerControlled>())
    {
        const game::Vec3 velocity = physics_.character_velocity(entity);
        hash_u64(hash, world_.stable_id(entity));
        hash_float(hash, velocity.x);
        hash_float(hash, velocity.y);
        hash_float(hash, velocity.z);
    }
    for (const auto entity : world_.view<Transform, PlayerControlled, game::NetworkEntityId>())
    {
        hash_u64(hash, world_.get<game::NetworkEntityId>(entity).value);
        const auto state = physics_.character_state(entity);
        hash_u64(hash, state.has_value() ? 1U : 0U);
        if (state.has_value())
        {
            hash_float(hash, state->position.x);
            hash_float(hash, state->position.y);
            hash_float(hash, state->position.z);
            hash_float(hash, state->velocity.x);
            hash_float(hash, state->velocity.y);
            hash_float(hash, state->velocity.z);
            hash_u64(hash, state->grounded ? 1U : 0U);
        }
    }
    hash_u64(hash, static_cast<std::uint64_t>(chunks_.loaded().size()));
    for (const ChunkCoord coordinate : chunks_.loaded())
    {
        hash_u64(hash, static_cast<std::uint32_t>(coordinate.x));
        hash_u64(hash, static_cast<std::uint32_t>(coordinate.z));
    }
    return hash;
}
} // namespace db::sim
