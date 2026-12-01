#pragma once

#include "assets/asset_registry.hpp"
#include "platform/input.hpp"
#include "renderer/render_settings.hpp"
#include "sim/scene_history.hpp"
#include "sim/simulation.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace db::editor
{
enum class EditorMode
{
    Edit,
    Play
};

class SceneEditor final
{
  public:
    bool initialize(sim::Simulation& simulation,
                    deadblizz::assets::AssetRegistry assets,
                    const std::filesystem::path& initial_scene,
                    std::string* error = nullptr);
    void update(platform::Input& input,
                sim::Simulation& simulation,
                renderer::FrameSettings& frame,
                double delta_seconds,
                SDL_Window* window);
    void build_ui(sim::Simulation& simulation,
                  renderer::FrameSettings& frame,
                  float viewport_width,
                  float viewport_height);

    [[nodiscard]] bool is_playing() const noexcept;
    [[nodiscard]] const sim::SceneDocument& document() const noexcept;
    [[nodiscard]] deadblizz::assets::AssetRegistry& assets() noexcept;
    [[nodiscard]] const std::filesystem::path& current_scene_path() const noexcept;
    void start_play(sim::Simulation& simulation);
    void stop_play(sim::Simulation& simulation);
    void set_network_mode(bool enabled) noexcept;

  private:
    bool apply_document(sim::Simulation& simulation, std::string* error = nullptr);
    void
    record_document_edit(sim::Simulation& simulation, std::string label, sim::SceneDocument before);
    void undo(sim::Simulation& simulation);
    void redo(sim::Simulation& simulation);
    void create_new_scene(sim::Simulation& simulation);
    void save_current();
    void load_scene(sim::Simulation& simulation, const std::filesystem::path& path);

    deadblizz::assets::AssetRegistry assets_;
    sim::SceneDocument document_{};
    sim::SceneHistory history_{};
    std::filesystem::path current_scene_path_;
    std::string status_message_;
    std::uint64_t selected_entity_id_{0};
    EditorMode mode_{EditorMode::Edit};
    bool dirty_{false};
    bool initialized_{false};
    bool network_mode_{false};
    bool snap_enabled_{true};
    std::string hierarchy_filter_;
    std::string path_buffer_;
    std::string asset_filter_;
    std::string selected_asset_path_;
    std::string dialog_kind_;
    std::optional<sim::SceneDocument> play_snapshot_;
    std::optional<sim::SceneDocument> pending_inspector_before_;
    std::optional<sim::SceneDocument> gizmo_before_;
    std::array<float, 3> gizmo_snap_{0.5F, 0.5F, 0.5F};
    int gizmo_operation_{0};
    float viewport_x_{0.0F};
    float viewport_y_{0.0F};
    float viewport_width_{1.0F};
    float viewport_height_{1.0F};
    float movement_speed_{6.0F};
    float previous_mouse_x_{0.0F};
    float previous_mouse_y_{0.0F};
    bool mouse_look_active_{false};
    bool viewport_hovered_{false};
    bool gizmo_using_{false};
    bool inspector_item_active_{false};
};
} // namespace db::editor
