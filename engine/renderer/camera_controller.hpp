#pragma once

#include "platform/input.hpp"
#include "render_settings.hpp"

namespace db::renderer
{
class CameraController final
{
  public:
    void update(platform::Input& input,
                const std::array<float, 3>& player_position,
                CameraSettings& camera) const noexcept;
};
} // namespace db::renderer
