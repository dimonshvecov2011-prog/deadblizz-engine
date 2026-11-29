#include "application.hpp"

#include "core/logger.hpp"
#include "shared/game_rules.hpp"
#include "sim/tick_rate.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace db
{
bool Application::init()
{
    if (initialized_)
    {
        return true;
    }

    if (!window_.create(game::GAME_TITLE, game::INITIAL_WINDOW_WIDTH, game::INITIAL_WINDOW_HEIGHT))
    {
        return false;
    }
    if (!renderer_.initialize(window_.native_handle()))
    {
        renderer_.shutdown();
        window_.destroy();
        return false;
    }

    timer_.reset();
    simulation_.reset();
    accumulator_ = 0.0;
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

    constexpr double fixed_delta_time = sim::FIXED_DELTA_TIME;
    constexpr double max_frame_delta = 0.25;
    unsigned int frame_count = 0;
    double fps_elapsed = 0.0;
    double fps = 0.0;
    platform::Event event;
    const auto handle_event = [this](const platform::Event& incoming)
    {
        input_.process_event(incoming);
        renderer_.process_event(incoming.native);
        if (incoming.native.type == SDL_EVENT_QUIT ||
            incoming.native.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
            (incoming.native.type == SDL_EVENT_KEY_DOWN && incoming.native.key.key == SDLK_ESCAPE))
        {
            running_ = false;
        }
    };

    while (running_ && window_.is_open())
    {
        if (renderer_.is_suspended())
        {
            SDL_Event waited_event{};
            if (SDL_WaitEventTimeout(&waited_event, 100))
            {
                const platform::Event incoming{waited_event};
                handle_event(incoming);
            }
        }

        while (window_.poll_event(event))
        {
            handle_event(event);
        }

        if (!running_ || !window_.is_open())
        {
            break;
        }

        const double frame_delta = std::min(timer_.tick(), max_frame_delta);
        accumulator_ += frame_delta;
        while (accumulator_ >= fixed_delta_time)
        {
            update(fixed_delta_time);
            accumulator_ -= fixed_delta_time;
        }

        ++frame_count;
        fps_elapsed += frame_delta;
        if (fps_elapsed >= 1.0)
        {
            fps = static_cast<double>(frame_count) / fps_elapsed;
            SPDLOG_INFO("FPS: {:.1f}", fps);
            frame_count = 0;
            fps_elapsed = 0.0;
        }

        render(accumulator_ / fixed_delta_time, frame_delta, fps);
    }
}

void Application::shutdown() noexcept
{
    if (!initialized_ || shutdown_)
    {
        return;
    }

    running_ = false;
    renderer_.shutdown();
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
    simulation_.fixed_update(delta_time);
}

void Application::render(double alpha, double frame_delta, double fps)
{
    static_cast<void>(alpha);

    constexpr float camera_speed = 5.0F;
    constexpr float wheel_height_speed = 1.5F;
    constexpr float inverse_sqrt_two = 0.70710678F;
    const float forward_axis = static_cast<float>(input_.key_down(SDL_SCANCODE_S)) -
                               static_cast<float>(input_.key_down(SDL_SCANCODE_W));
    const float right_axis = static_cast<float>(input_.key_down(SDL_SCANCODE_D)) -
                             static_cast<float>(input_.key_down(SDL_SCANCODE_A));
    const float direction_scale =
        forward_axis != 0.0F && right_axis != 0.0F ? inverse_sqrt_two : 1.0F;
    const float yaw = frame_settings_.camera.yaw_radians;
    const float movement = camera_speed * static_cast<float>(frame_delta) * direction_scale;
    frame_settings_.camera.target[0] +=
        (std::sin(yaw) * forward_axis + std::cos(yaw) * right_axis) * movement;
    frame_settings_.camera.target[2] +=
        (std::cos(yaw) * forward_axis - std::sin(yaw) * right_axis) * movement;

    const float wheel_delta = input_.consume_mouse_wheel_y();
    frame_settings_.camera.height =
        std::clamp(frame_settings_.camera.height - wheel_delta * wheel_height_speed, 3.0F, 50.0F);
    frame_settings_.fps = fps;
    frame_settings_.frame_time_ms = frame_delta * 1000.0;

    if (renderer_.begin_frame(frame_settings_))
    {
        renderer_.end_frame();
    }
}
} // namespace db
