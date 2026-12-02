#include "platform/window.hpp"

#include "core/logger.hpp"

namespace db::platform
{
Window::~Window()
{
    destroy();
}

bool Window::create(const char* title, int width, int height)
{
    if (window_ != nullptr)
    {
        return true;
    }

    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        SPDLOG_ERROR("SDL_Init failed: {}", SDL_GetError());
        return false;
    }
    sdl_initialized_ = true;

    window_ = SDL_CreateWindow(title, width, height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN);
    if (window_ == nullptr)
    {
        SPDLOG_ERROR("SDL_CreateWindow failed: {}", SDL_GetError());
        destroy();
        return false;
    }

    width_ = width;
    height_ = height;
    open_ = true;
    return true;
}

void Window::destroy() noexcept
{
    if (window_ != nullptr)
    {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }

    if (sdl_initialized_)
    {
        SDL_Quit();
        sdl_initialized_ = false;
    }

    open_ = false;
}

bool Window::poll_event(Event& event)
{
    if (!SDL_PollEvent(&event.native))
    {
        return false;
    }

    process_event(event);
    return true;
}

void Window::process_event(const Event& event)
{
    switch (event.native.type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        open_ = false;
        break;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        width_ = event.native.window.data1;
        height_ = event.native.window.data2;
        SPDLOG_INFO("Window size changed to {} x {}", width_, height_);
        break;
    default:
        break;
    }
}

bool Window::is_open() const noexcept
{
    return open_;
}

int Window::width() const noexcept
{
    return width_;
}

int Window::height() const noexcept
{
    return height_;
}

SDL_Window* Window::native_handle() const noexcept
{
    return window_;
}
} // namespace db::platform
