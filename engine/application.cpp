#include "application.hpp"

#include "core/logger.hpp"

#include <SDL3/SDL.h>

namespace db
{
bool Application::init()
{
    if (initialized_)
    {
        return true;
    }

    if (!window_.create("Deadblizz", 1280, 720))
    {
        return false;
    }

    timer_.reset();
    running_ = true;
    initialized_ = true;
    shutdown_ = false;
    SPDLOG_INFO("Deadblizz Engine started ({} x {})", window_.width(), window_.height());
    return true;
}

void Application::run()
{
    if (!initialized_ || shutdown_)
    {
        return;
    }

    unsigned int frame_count = 0;
    double fps_elapsed = 0.0;
    platform::Event event;

    while (running_ && window_.is_open())
    {
        while (window_.poll_event(event))
        {
            input_.process_event(event);
            if (event.native.type == SDL_EVENT_QUIT ||
                event.native.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
                (event.native.type == SDL_EVENT_KEY_DOWN && event.native.key.key == SDLK_ESCAPE))
            {
                running_ = false;
            }
        }

        if (!running_ || !window_.is_open())
        {
            break;
        }

        const double delta_time = timer_.tick();
        update(delta_time);
        render();

        ++frame_count;
        fps_elapsed += delta_time;
        if (fps_elapsed >= 1.0)
        {
            const double fps = static_cast<double>(frame_count) / fps_elapsed;
            SPDLOG_INFO("FPS: {:.1f}", fps);
            frame_count = 0;
            fps_elapsed = 0.0;
        }

        SDL_Delay(1);
    }
}

void Application::shutdown() noexcept
{
    if (!initialized_ || shutdown_)
    {
        return;
    }

    running_ = false;
    window_.destroy();
    shutdown_ = true;
    SPDLOG_INFO("Deadblizz Engine shutdown complete");
}

const platform::Input& Application::input() const noexcept
{
    return input_;
}

void Application::update(double delta_time)
{
    static_cast<void>(delta_time);
}

void Application::render()
{
    // Rendering is intentionally a stub until the Vulkan milestone.
}
} // namespace db
