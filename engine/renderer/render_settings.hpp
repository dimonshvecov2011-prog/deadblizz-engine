#pragma once

#include "present_mode.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace db::renderer
{
struct CameraSettings
{
    std::array<float, 3> target{0.0F, 0.0F, 0.0F};
    float horizontal_distance{9.0F};
    float height{15.0F};
    float yaw_radians{0.65F};
    float vertical_fov_degrees{45.0F};
};

struct LightSettings
{
    // Direction from the scene toward the light source.
    std::array<float, 3> direction{0.35F, 1.0F, 0.45F};
    std::array<float, 3> color{1.0F, 0.92F, 0.78F};
    float ambient_strength{0.28F};
};

struct ShadowSettings
{
    static constexpr unsigned int MAP_SIZE = 2048;
    float bias{0.0015F};
    float normal_offset{0.02F};
    float orthographic_extent{80.0F};
    bool enabled{true};
};

struct RenderInstance
{
    std::uint32_t mesh_id{0};
    std::array<float, 16> model{};
};

struct ChunkDisplay
{
    std::int32_t x{0};
    std::int32_t z{0};
};

struct NetworkDisplay
{
    bool active{false};
    double ping_ms{0.0};
    double snapshot_loss_percent{0.0};
    double bytes_per_second_in{0.0};
    double bytes_per_second_out{0.0};
    double server_tick_offset{0.0};
    std::uint64_t server_tick{0};
    std::uint64_t client_tick{0};
    std::uint64_t prediction_corrections{0};
    std::size_t interest_entity_count{0};
    double poll_ms{0.0};
    double prediction_ms{0.0};
    double reconcile_ms{0.0};
};

struct FrameSettings
{
    CameraSettings camera{};
    LightSettings light{};
    ShadowSettings shadows{};
    double fps{0.0};
    double frame_time_ms{0.0};
    double update_time_ms{0.0};
    double fence_wait_ms{0.0};
    double acquire_ms{0.0};
    double command_record_ms{0.0};
    double present_ms{0.0};
    std::uint32_t ticks_per_frame{0};
    std::uint64_t dropped_ticks{0};
    double network_polls_per_second{0.0};
    PresentModeChoice requested_present_mode{PresentModeChoice::Fifo};
    PresentModeChoice active_present_mode{PresentModeChoice::Fifo};
    int artificial_fps_limit{0};
    NetworkDisplay network{};
    bool use_render_instances{false};
    std::vector<RenderInstance> render_instances;
    std::vector<ChunkDisplay> active_chunks;
    std::function<void()> editor_ui_callback;
};
} // namespace db::renderer
