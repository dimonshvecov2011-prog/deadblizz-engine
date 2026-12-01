#pragma once

#include <cstdint>
#include <string>

namespace db::game
{
struct Vec3
{
    float x{0.0F};
    float y{0.0F};
    float z{0.0F};

    friend constexpr bool operator==(const Vec3&, const Vec3&) = default;
};

struct StableEntityId
{
    std::uint64_t value{0};
    friend constexpr bool operator==(const StableEntityId&, const StableEntityId&) = default;
};

struct NetworkEntityId
{
    std::uint32_t value{0};
    friend constexpr bool operator==(const NetworkEntityId&, const NetworkEntityId&) = default;
};

struct Name
{
    std::string value;
    friend bool operator==(const Name&, const Name&) = default;
};

struct Transform
{
    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{1.0F, 1.0F, 1.0F};
    friend constexpr bool operator==(const Transform&, const Transform&) = default;
};

struct PreviousTransform
{
    Transform value{};
};

struct MeshRef
{
    // Normalized path relative to assets/ plus the flattened mesh index in that glTF scene.
    std::string asset_path{"m3_test_scene.gltf"};
    std::uint32_t mesh_index{0};
    friend bool operator==(const MeshRef&, const MeshRef&) = default;
};

struct Velocity
{
    Vec3 value{};
};

enum class ColliderShape : std::uint8_t
{
    Box,
    Sphere,
    Capsule
};

struct Collider
{
    ColliderShape shape{ColliderShape::Box};
    Vec3 half_extents{0.5F, 0.5F, 0.5F};
    float radius{0.5F};
    float height{1.0F};
    friend constexpr bool operator==(const Collider&, const Collider&) = default;
};

struct StaticBody
{
};

struct PlayerControlled
{
};

struct DirectionalLight
{
    // Direction from the scene toward the light source.
    Vec3 direction{0.35F, 1.0F, 0.45F};
    Vec3 color{1.0F, 0.92F, 0.78F};
    float ambient_strength{0.28F};
    friend constexpr bool operator==(const DirectionalLight&, const DirectionalLight&) = default;
};

enum class InputButton : std::uint8_t
{
    Jump = 1U << 0U
};

struct InputCommand
{
    std::uint64_t tick{0};
    float move_x{0.0F};
    float move_z{0.0F};
    float aim_yaw{0.0F};
    std::uint8_t buttons{0};

    [[nodiscard]] constexpr bool pressed(InputButton button) const noexcept
    {
        return (buttons & static_cast<std::uint8_t>(button)) != 0;
    }
};
} // namespace db::game
