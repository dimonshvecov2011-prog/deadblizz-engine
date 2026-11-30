#pragma once

#include "platform/window.hpp"

#include <array>
#include <cstdint>

namespace db::platform
{
class Input
{
  public:
    void process_event(const Event& event) noexcept;

    [[nodiscard]] bool key_down(SDL_Scancode scancode) const noexcept;
    bool consume_key_pressed(SDL_Scancode scancode) noexcept;
    [[nodiscard]] bool mouse_button_down(std::uint8_t button) const noexcept;
    [[nodiscard]] float mouse_x() const noexcept;
    [[nodiscard]] float mouse_y() const noexcept;
    float consume_mouse_wheel_y() noexcept;

  private:
    std::array<bool, SDL_SCANCODE_COUNT> keys_{};
    std::array<bool, SDL_SCANCODE_COUNT> pressed_keys_{};
    std::uint32_t mouse_buttons_{0};
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    float mouse_wheel_y_{0.0F};
};
} // namespace db::platform
