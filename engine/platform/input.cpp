#include "platform/input.hpp"

#include <cstddef>

namespace db::platform
{
void Input::process_event(const Event& event) noexcept
{
    switch (event.native.type)
    {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    {
        const SDL_Scancode scancode = event.native.key.scancode;
        if (scancode > SDL_SCANCODE_UNKNOWN && scancode < SDL_SCANCODE_COUNT)
        {
            const auto index = static_cast<std::size_t>(scancode);
            const bool down = event.native.type == SDL_EVENT_KEY_DOWN;
            if (down && !keys_[index])
            {
                pressed_keys_[index] = true;
            }
            keys_[index] = down;
        }
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
        mouse_x_ = event.native.motion.x;
        mouse_y_ = event.native.motion.y;
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        mouse_wheel_y_ += event.native.wheel.y;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    {
        const std::uint8_t button = event.native.button.button;
        mouse_x_ = event.native.button.x;
        mouse_y_ = event.native.button.y;
        if (button != 0)
        {
            const std::uint32_t mask = SDL_BUTTON_MASK(button);
            if (event.native.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
            {
                mouse_buttons_ |= mask;
            }
            else
            {
                mouse_buttons_ &= ~mask;
            }
        }
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        keys_.fill(false);
        pressed_keys_.fill(false);
        mouse_buttons_ = 0;
        mouse_wheel_y_ = 0.0F;
        break;
    default:
        break;
    }
}

bool Input::key_down(SDL_Scancode scancode) const noexcept
{
    if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_SCANCODE_COUNT)
    {
        return false;
    }
    return keys_[static_cast<std::size_t>(scancode)];
}

bool Input::consume_key_pressed(SDL_Scancode scancode) noexcept
{
    if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_SCANCODE_COUNT)
    {
        return false;
    }
    const auto index = static_cast<std::size_t>(scancode);
    const bool pressed = pressed_keys_[index];
    pressed_keys_[index] = false;
    return pressed;
}

bool Input::mouse_button_down(std::uint8_t button) const noexcept
{
    return button != 0 && (mouse_buttons_ & SDL_BUTTON_MASK(button)) != 0;
}

float Input::mouse_x() const noexcept
{
    return mouse_x_;
}

float Input::mouse_y() const noexcept
{
    return mouse_y_;
}

float Input::consume_mouse_wheel_y() noexcept
{
    const float delta = mouse_wheel_y_;
    mouse_wheel_y_ = 0.0F;
    return delta;
}
} // namespace db::platform
