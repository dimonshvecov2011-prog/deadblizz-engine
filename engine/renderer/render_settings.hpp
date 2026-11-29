#pragma once

#include <array>

namespace db::renderer
{
struct CameraSettings
{
    std::array<float, 3> target{0.0F, 0.0F, 0.0F};
    float horizontal_distance{9.0F};
    float height{15.0F};
    float yaw_radians{0.65F};
    float vertical_fov_degrees{45.0F};
};

struct LightSettings
{
    // Direction from the scene toward the light source.
    std::array<float, 3> direction{0.35F, 1.0F, 0.45F};
    std::array<float, 3> color{1.0F, 0.92F, 0.78F};
    float ambient_strength{0.28F};
};

struct FrameSettings
{
    CameraSettings camera{};
    LightSettings light{};
    double fps{0.0};
    double frame_time_ms{0.0};
};
} // namespace db::renderer
