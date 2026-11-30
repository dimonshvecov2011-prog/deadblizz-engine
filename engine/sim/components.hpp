#pragma once

#include <cstdint>
#include <string>

namespace db::sim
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
} // namespace db::sim
