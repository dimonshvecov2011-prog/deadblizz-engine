#include "renderer/camera_controller.hpp"

#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cmath>

namespace db::renderer
{
void CameraController::update(platform::Input& input,
                              double frame_delta,
                              CameraSettings& camera) const noexcept
{
    constexpr float camera_speed = 5.0F;
    constexpr float wheel_height_speed = 1.5F;
    constexpr float inverse_sqrt_two = 0.70710678F;
    const float forward_axis = static_cast<float>(input.key_down(SDL_SCANCODE_S)) -
                               static_cast<float>(input.key_down(SDL_SCANCODE_W));
    const float right_axis = static_cast<float>(input.key_down(SDL_SCANCODE_D)) -
                             static_cast<float>(input.key_down(SDL_SCANCODE_A));
    const float direction_scale =
        forward_axis != 0.0F && right_axis != 0.0F ? inverse_sqrt_two : 1.0F;
    const float movement = camera_speed * static_cast<float>(frame_delta) * direction_scale;
    camera.target[0] +=
        (std::sin(camera.yaw_radians) * forward_axis + std::cos(camera.yaw_radians) * right_axis) *
        movement;
    camera.target[2] +=
        (std::cos(camera.yaw_radians) * forward_axis - std::sin(camera.yaw_radians) * right_axis) *
        movement;
    camera.height =
        std::clamp(camera.height - input.consume_mouse_wheel_y() * wheel_height_speed, 3.0F, 50.0F);
}
} // namespace db::renderer
