#include "renderer/camera_controller.hpp"

#include <algorithm>
#include <cmath>

namespace db::renderer
{
void CameraController::update(platform::Input& input,
                              const std::array<float, 3>& player_position,
                              CameraSettings& camera) const noexcept
{
    camera.target = player_position;
    const float wheel_delta = input.consume_mouse_wheel_y();
    if (wheel_delta == 0.0F)
    {
        return;
    }

    const float zoom_factor = std::pow(0.9F, wheel_delta);
    camera.horizontal_distance = std::clamp(camera.horizontal_distance * zoom_factor, 2.0F, 30.0F);
    camera.height = std::clamp(camera.height * zoom_factor, 3.0F, 50.0F);
}
} // namespace db::renderer
