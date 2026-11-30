#pragma once

#include "platform/input.hpp"
#include "render_settings.hpp"

namespace db::renderer
{
class CameraController final
{
  public:
    void update(platform::Input& input, double frame_delta, CameraSettings& camera) const noexcept;
};
} // namespace db::renderer
