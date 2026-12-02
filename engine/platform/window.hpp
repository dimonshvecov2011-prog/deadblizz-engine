#pragma once

#include <SDL3/SDL.h>

namespace db::platform
{
struct Event
{
    SDL_Event native{};
};

class Window
{
  public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool create(const char* title, int width, int height);
    void destroy() noexcept;
    bool poll_event(Event& event);
    void process_event(const Event& event);

    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] int width() const noexcept;
    [[nodiscard]] int height() const noexcept;
    [[nodiscard]] SDL_Window* native_handle() const noexcept;

  private:
    SDL_Window* window_{nullptr};
    int width_{0};
    int height_{0};
    bool open_{false};
    bool sdl_initialized_{false};
};
} // namespace db::platform
