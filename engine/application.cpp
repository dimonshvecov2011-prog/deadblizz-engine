#include "application.hpp"

#include "core/logger.hpp"
#include "shared/game_rules.hpp"
#include "sim/tick_rate.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>

namespace db
{
namespace
{
std::array<float, 16> make_model_matrix(const sim::Transform& transform) noexcept
{
    const float cx = std::cos(transform.rotation.x);
    const float sx = std::sin(transform.rotation.x);
    const float cy = std::cos(transform.rotation.y);
    const float sy = std::sin(transform.rotation.y);
    const float cz = std::cos(transform.rotation.z);
    const float sz = std::sin(transform.rotation.z);
    const float r00 = cz * cy;
    const float r01 = cz * sy * sx - sz * cx;
    const float r02 = cz * sy * cx + sz * sx;
    const float r10 = sz * cy;
    const float r11 = sz * sy * sx + cz * cx;
    const float r12 = sz * sy * cx - cz * sx;
    const float r20 = -sy;
    const float r21 = cy * sx;
    const float r22 = cy * cx;

    return {r00 * transform.scale.x,
            r10 * transform.scale.x,
            r20 * transform.scale.x,
            0.0F,
            r01 * transform.scale.y,
            r11 * transform.scale.y,
            r21 * transform.scale.y,
            0.0F,
            r02 * transform.scale.z,
            r12 * transform.scale.z,
            r22 * transform.scale.z,
            0.0F,
            transform.position.x,
            transform.position.y,
            transform.position.z,
            1.0F};
}

bool is_chunk_loaded(const sim::ChunkManager& chunks, sim::ChunkCoord coordinate)
{
    const auto& loaded = chunks.loaded();
    return std::find(loaded.begin(), loaded.end(), coordinate) != loaded.end();
}
} // namespace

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

    const char* raw_base_path = SDL_GetBasePath();
    if (raw_base_path == nullptr || !chunk_loader_.initialize(std::filesystem::path(raw_base_path) /
                                                              "assets" / "m3_test_scene.gltf"))
    {
        renderer_.shutdown();
        window_.destroy();
        return false;
    }
    simulation_.set_chunk_loader(&chunk_loader_);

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
            update();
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
    simulation_.set_chunk_loader(nullptr);
    renderer_.shutdown();
    window_.destroy();
    shutdown_ = true;
    SPDLOG_INFO("Deadblizz Engine shutdown complete");
}

const platform::Input& Application::input() const noexcept
{
    return input_;
}

void Application::update()
{
    simulation_.fixed_update();
}

void Application::render(double alpha, double frame_delta, double fps)
{
    const auto frame_started = std::chrono::steady_clock::now();
    camera_controller_.update(input_, frame_delta, frame_settings_.camera);
    frame_settings_.fps = fps;
    frame_settings_.frame_time_ms = frame_delta * 1000.0;
    frame_settings_.use_render_instances = true;
    frame_settings_.render_instances.clear();
    frame_settings_.active_chunks.clear();

    const auto& chunks = simulation_.chunks();
    frame_settings_.active_chunks.reserve(chunks.loaded().size());
    for (const sim::ChunkCoord coordinate : chunks.loaded())
    {
        frame_settings_.active_chunks.push_back({coordinate.x, coordinate.z});
    }

    const float interpolation = static_cast<float>(alpha);
    const auto& world = simulation_.world();
    for (const auto entity : world.view<sim::Transform, sim::PreviousTransform, sim::MeshRef>())
    {
        const sim::Transform transform = sim::interpolate(world.get<sim::PreviousTransform>(entity),
                                                          world.get<sim::Transform>(entity),
                                                          interpolation);
        if (!is_chunk_loaded(chunks, chunks.coordinate_for(transform.position)))
        {
            continue;
        }
        frame_settings_.render_instances.push_back(
            {world.get<sim::MeshRef>(entity).mesh_id, make_model_matrix(transform)});
    }

    if (renderer_.begin_frame(frame_settings_))
    {
        renderer_.end_frame();
    }

    if (frame_settings_.artificial_fps_limit > 0)
    {
        const auto frame_budget = std::chrono::duration<double>(
            1.0 / static_cast<double>(frame_settings_.artificial_fps_limit));
        const auto render_elapsed = std::chrono::steady_clock::now() - frame_started;
        const auto requested_sleep = frame_budget - render_elapsed;
        if (requested_sleep > std::chrono::duration<double>::zero())
        {
            std::this_thread::sleep_for(requested_sleep);
        }
    }
}
} // namespace db
