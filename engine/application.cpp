#include "application.hpp"

#include "assets/asset_registry.hpp"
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
#include <utility>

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

std::array<float, 3> normalize(std::array<float, 3> value, std::array<float, 3> fallback) noexcept
{
    const float length = std::sqrt(value[0] * value[0] + value[1] * value[1] + value[2] * value[2]);
    if (length <= 1.0e-6F)
    {
        return fallback;
    }
    return {value[0] / length, value[1] / length, value[2] / length};
}

std::array<float, 3> cross(std::array<float, 3> left, std::array<float, 3> right) noexcept
{
    return {left[1] * right[2] - left[2] * right[1],
            left[2] * right[0] - left[0] * right[2],
            left[0] * right[1] - left[1] * right[0]};
}

float aim_yaw_from_cursor(const platform::Input& input,
                          const renderer::CameraSettings& camera,
                          const sim::Transform& player,
                          float viewport_width,
                          float viewport_height) noexcept
{
    if (viewport_width <= 0.0F || viewport_height <= 0.0F)
    {
        return player.rotation.y;
    }

    const std::array<float, 3> target = camera.target;
    const std::array<float, 3> camera_position{
        target[0] + std::sin(camera.yaw_radians) * camera.horizontal_distance,
        target[1] + camera.height,
        target[2] + std::cos(camera.yaw_radians) * camera.horizontal_distance};
    const std::array<float, 3> forward = normalize({target[0] - camera_position[0],
                                                    target[1] - camera_position[1],
                                                    target[2] - camera_position[2]},
                                                   {0.0F, -1.0F, 0.0F});
    const std::array<float, 3> right =
        normalize(cross(forward, {0.0F, 1.0F, 0.0F}), {1.0F, 0.0F, 0.0F});
    const std::array<float, 3> up = cross(right, forward);
    const float aspect = viewport_width / viewport_height;
    const float fov = std::clamp(camera.vertical_fov_degrees, 10.0F, 120.0F);
    const float focal = 1.0F / std::tan(fov * 0.00872664626F);
    const float ndc_x = 2.0F * input.mouse_x() / viewport_width - 1.0F;
    const float ndc_y = 2.0F * input.mouse_y() / viewport_height - 1.0F;
    const std::array<float, 3> ray_direction =
        normalize({forward[0] + right[0] * ndc_x * aspect / focal - up[0] * ndc_y / focal,
                   forward[1] + right[1] * ndc_x * aspect / focal - up[1] * ndc_y / focal,
                   forward[2] + right[2] * ndc_x * aspect / focal - up[2] * ndc_y / focal},
                  forward);

    if (ray_direction[1] >= -1.0e-6F)
    {
        return player.rotation.y;
    }
    const float distance = -camera_position[1] / ray_direction[1];
    if (distance <= 0.0F)
    {
        return player.rotation.y;
    }
    const float aim_x = camera_position[0] + ray_direction[0] * distance - player.position.x;
    const float aim_z = camera_position[2] + ray_direction[2] * distance - player.position.z;
    if (aim_x * aim_x + aim_z * aim_z <= 1.0e-6F)
    {
        return player.rotation.y;
    }
    return std::atan2(aim_x, aim_z);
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
    if (raw_base_path == nullptr)
    {
        SPDLOG_ERROR("SDL_GetBasePath failed while locating assets: {}", SDL_GetError());
        renderer_.shutdown();
        window_.destroy();
        return false;
    }
    const std::filesystem::path assets_root = std::filesystem::path(raw_base_path) / "assets";
    std::string asset_error;
    auto asset_registry = deadblizz::assets::AssetRegistry::scan(assets_root, asset_error);
    if (!asset_error.empty())
    {
        SPDLOG_ERROR("Could not scan client assets: {}", asset_error);
        renderer_.shutdown();
        window_.destroy();
        return false;
    }
    std::string scene_error;
    if (!editor_.initialize(simulation_,
                            std::move(asset_registry),
                            assets_root / "scenes" / "test.dbscene",
                            &scene_error))
    {
        SPDLOG_ERROR("Could not initialize scene editor: {}", scene_error);
        renderer_.shutdown();
        window_.destroy();
        return false;
    }

    timer_.reset();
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
    if (!editor_.is_playing())
    {
        return;
    }
    const sim::World& world = simulation_.world();
    const auto player_entity = simulation_.player_entity();
    if (!world.valid(player_entity) || !world.has<sim::Transform>(player_entity))
    {
        return;
    }

    const sim::Transform& player = world.get<sim::Transform>(player_entity);
    const float forward_axis = static_cast<float>(input_.key_down(SDL_SCANCODE_S)) -
                               static_cast<float>(input_.key_down(SDL_SCANCODE_W));
    const float right_axis = static_cast<float>(input_.key_down(SDL_SCANCODE_D)) -
                             static_cast<float>(input_.key_down(SDL_SCANCODE_A));
    sim::InputCommand command{};
    command.tick = simulation_.tick_count();
    command.move_x = std::sin(frame_settings_.camera.yaw_radians) * forward_axis +
                     std::cos(frame_settings_.camera.yaw_radians) * right_axis;
    command.move_z = std::cos(frame_settings_.camera.yaw_radians) * forward_axis -
                     std::sin(frame_settings_.camera.yaw_radians) * right_axis;
    command.aim_yaw = aim_yaw_from_cursor(input_,
                                          frame_settings_.camera,
                                          player,
                                          static_cast<float>(window_.width()),
                                          static_cast<float>(window_.height()));
    if (input_.consume_key_pressed(SDL_SCANCODE_SPACE))
    {
        command.buttons |= static_cast<std::uint8_t>(game::InputButton::Jump);
    }
    if (!simulation_.fixed_update(command))
    {
        SPDLOG_WARN("Simulation rejected input command for tick {}", command.tick);
    }
}

void Application::render(double alpha, double frame_delta, double fps)
{
    const auto frame_started = std::chrono::steady_clock::now();
    editor_.update(input_, simulation_, frame_settings_, frame_delta, window_.native_handle());
    const auto player_entity = simulation_.player_entity();
    if (editor_.is_playing() && simulation_.world().valid(player_entity) &&
        simulation_.world().has<sim::Transform>(player_entity) &&
        simulation_.world().has<sim::PreviousTransform>(player_entity))
    {
        const sim::Transform interpolated_player =
            sim::interpolate(simulation_.world().get<sim::PreviousTransform>(player_entity),
                             simulation_.world().get<sim::Transform>(player_entity),
                             static_cast<float>(alpha));
        camera_controller_.update(input_,
                                  {interpolated_player.position.x,
                                   interpolated_player.position.y,
                                   interpolated_player.position.z},
                                  frame_settings_.camera);
    }
    const auto& light = editor_.document().directional_light;
    frame_settings_.light.direction = {light.direction.x, light.direction.y, light.direction.z};
    frame_settings_.light.color = {light.color.x, light.color.y, light.color.z};
    frame_settings_.light.ambient_strength = light.ambient_strength;
    frame_settings_.fps = fps;
    frame_settings_.frame_time_ms = frame_delta * 1000.0;
    frame_settings_.use_render_instances = true;
    frame_settings_.render_instances.clear();
    frame_settings_.active_chunks.clear();

    const float interpolation = static_cast<float>(alpha);
    const auto& world = simulation_.world();
    for (const auto entity : world.view<sim::Transform, sim::PreviousTransform, sim::MeshRef>())
    {
        const sim::Transform transform = sim::interpolate(world.get<sim::PreviousTransform>(entity),
                                                          world.get<sim::Transform>(entity),
                                                          interpolation);
        const sim::MeshRef& mesh_ref = world.get<sim::MeshRef>(entity);
        auto scene = editor_.assets().load(mesh_ref.asset_path);
        if (!scene)
        {
            if (logged_asset_errors_.insert(mesh_ref.asset_path).second)
            {
                SPDLOG_ERROR(
                    "Could not load scene asset '{}': {}", mesh_ref.asset_path, scene.error());
            }
            continue;
        }
        const auto mesh_id =
            renderer_.resolve_mesh(mesh_ref.asset_path, *scene.value(), mesh_ref.mesh_index);
        if (!mesh_id)
        {
            if (logged_asset_errors_.insert(mesh_ref.asset_path).second)
            {
                SPDLOG_ERROR("Could not resolve mesh {} from asset '{}'",
                             mesh_ref.mesh_index,
                             mesh_ref.asset_path);
            }
            continue;
        }
        frame_settings_.render_instances.push_back({*mesh_id, make_model_matrix(transform)});
    }

    const float viewport_width = static_cast<float>(window_.width());
    const float viewport_height = static_cast<float>(window_.height());
    frame_settings_.editor_ui_callback = [this, viewport_width, viewport_height]
    { editor_.build_ui(simulation_, frame_settings_, viewport_width, viewport_height); };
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
