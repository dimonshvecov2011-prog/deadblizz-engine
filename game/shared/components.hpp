#pragma once

#include <cstdint>

namespace db::game
{
struct Vec3
{
    float x{0.0F};
    float y{0.0F};
    float z{0.0F};

    friend constexpr bool operator==(const Vec3&, const Vec3&) = default;
};

struct Transform
{
    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{1.0F, 1.0F, 1.0F};
};

struct PreviousTransform
{
    Transform value{};
};

struct MeshRef
{
    std::uint32_t mesh_id{0};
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
};

struct StaticBody
{
};

struct PlayerControlled
{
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
