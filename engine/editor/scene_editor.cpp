#include "editor/scene_editor.hpp"
#include "shared/game_rules.hpp"
#include <algorithm>
#include <cstdint>
#include <imgui.h>
#include <utility>
namespace db::editor
{
bool SceneEditor::initialize(sim::Simulation& simulation,
                             deadblizz::assets::AssetRegistry assets,
                             const std::filesystem::path& initial_scene,
                             std::string* error)
{
    assets_ = std::move(assets);
    if (!initial_scene.empty())
    {
        load_scene(simulation, initial_scene);
        if (!status_message_.empty() && status_message_.starts_with("Could not"))
        {
            if (error != nullptr)
                *error = status_message_;
            return false;
        }
    }
    else
    {
        const auto captured =
            sim::capture_scene(simulation.world(), simulation.directional_light());
        if (captured)
        {
            document_ = captured.value();
        }
        else
        {
            document_ = sim::SceneDocument{};
        }
        if (!simulation.uses_authored_scene() && document_.entities.empty())
        {
            // Keep the current runtime world intact; an empty editable document is valid.
            document_.directional_light = {};
        }
        if (!apply_document(simulation, error))
            return false;
    }
    initialized_ = true;
    dirty_ = false;
    history_ = sim::SceneHistory{};
    return true;
}
bool SceneEditor::apply_document(sim::Simulation& simulation, std::string* error)
{
    std::string message;
    if (!simulation.replace_scene(document_, &message))
    {
        status_message_ = message;
        if (error != nullptr)
            *error = message;
        return false;
    }
    if (selected_entity_id_ != 0 &&
        std::none_of(document_.entities.begin(),
                     document_.entities.end(),
                     [this](const auto& entity) { return entity.id == selected_entity_id_; }))
    {
        selected_entity_id_ = 0;
    }
    if (error != nullptr)
        error->clear();
    return true;
}
void SceneEditor::record_document_edit(sim::Simulation& simulation,
                                       std::string label,
                                       sim::SceneDocument before)
{
    if (before == document_)
        return;
    const auto validation = sim::validate_scene(document_);
    if (!validation)
    {
        document_ = std::move(before);
        static_cast<void>(apply_document(simulation));
        status_message_ = "Edit rejected: " + validation.error();
        return;
    }
    if (!apply_document(simulation))
    {
        const std::string error = status_message_;
        document_ = std::move(before);
        static_cast<void>(apply_document(simulation));
        status_message_ = "Edit rejected: " + error;
        return;
    }
    history_.commit(std::move(label), std::move(before), document_);
    dirty_ = true;
    status_message_ = "Scene modified";
}
void SceneEditor::undo(sim::Simulation& simulation)
{
    if (mode_ != EditorMode::Edit)
        return;
    auto restored = history_.undo();
    if (restored)
    {
        document_ = std::move(*restored);
        dirty_ = true;
        static_cast<void>(apply_document(simulation));
        status_message_ = "Undo";
    }
}
void SceneEditor::redo(sim::Simulation& simulation)
{
    if (mode_ != EditorMode::Edit)
        return;
    auto restored = history_.redo();
    if (restored)
    {
        document_ = std::move(*restored);
        dirty_ = true;
        static_cast<void>(apply_document(simulation));
        status_message_ = "Redo";
    }
}
void SceneEditor::start_play(sim::Simulation& simulation)
{
    if (network_mode_)
    {
        status_message_ = "Local Play is disabled during a network session";
        return;
    }
    if (mode_ == EditorMode::Play)
        return;
    const auto captured = sim::capture_scene(simulation.world(), simulation.directional_light());
    if (!captured)
    {
        status_message_ = "Could not capture scene for Play: " + captured.error();
        return;
    }
    sim::SceneDocument runtime_scene = captured.value();
    const bool has_player =
        std::any_of(runtime_scene.entities.begin(),
                    runtime_scene.entities.end(),
                    [](const auto& entity) { return entity.player_controlled; });
    if (!has_player)
    {
        std::uint64_t player_id = 1;
        while (std::any_of(runtime_scene.entities.begin(),
                           runtime_scene.entities.end(),
                           [player_id](const auto& entity) { return entity.id == player_id; }))
        {
            if (player_id == UINT64_MAX)
            {
                status_message_ = "Could not create a Play character: stable IDs are exhausted";
                return;
            }
            ++player_id;
        }
        sim::SceneEntity player;
        player.id = player_id;
        player.name = "Player";
        player.transform.position = {0.0F, game::PLAYER_CAPSULE_HEIGHT * 0.5F, 4.0F};
        player.mesh = game::MeshRef{"m3_test_scene.gltf", 2};
        player.collider = game::Collider{game::ColliderShape::Capsule,
                                         {},
                                         game::PLAYER_CAPSULE_RADIUS,
                                         game::PLAYER_CAPSULE_HEIGHT};
        player.player_controlled = true;
        runtime_scene.entities.push_back(std::move(player));
    }
    std::string error_message;
    if (!simulation.replace_scene(runtime_scene, &error_message))
    {
        status_message_ = "Could not start Play: " + error_message;
        return;
    }
    play_snapshot_ = captured.value();
    document_ = std::move(runtime_scene);
    mode_ = EditorMode::Play;
    status_message_ = "Play mode";
}
void SceneEditor::stop_play(sim::Simulation& simulation)
{
    if (network_mode_ || mode_ != EditorMode::Play)
        return;
    mode_ = EditorMode::Edit;
    if (play_snapshot_)
    {
        document_ = std::move(*play_snapshot_);
        play_snapshot_.reset();
        static_cast<void>(apply_document(simulation));
    }
    status_message_ = "Play stopped; edit scene restored";
}
void SceneEditor::set_network_mode(bool enabled) noexcept
{
    network_mode_ = enabled;
}
void SceneEditor::create_new_scene(sim::Simulation& simulation)
{
    if (network_mode_ || mode_ != EditorMode::Edit)
        return;
    document_ = sim::SceneDocument{};
    selected_entity_id_ = 0;
    current_scene_path_.clear();
    dirty_ = true;
    history_ = sim::SceneHistory{};
    pending_inspector_before_.reset();
    gizmo_before_.reset();
    static_cast<void>(apply_document(simulation));
    status_message_ = "New scene";
}
void SceneEditor::save_current()
{
    if (network_mode_)
    {
        status_message_ = "Scene editing is disabled during a network session";
        return;
    }
    if (mode_ != EditorMode::Edit)
    {
        status_message_ = "Saving is disabled during Play";
        return;
    }
    if (current_scene_path_.empty())
    {
        dialog_kind_ = "save";
        path_buffer_.clear();
        status_message_ = "Choose a .dbscene path to save";
        return;
    }
    const auto saved = sim::save_scene_file(current_scene_path_, document_);
    if (!saved)
    {
        status_message_ = "Save failed: " + saved.error();
        return;
    }
    dirty_ = false;
    status_message_ = "Saved " + current_scene_path_.string();
}
void SceneEditor::load_scene(sim::Simulation& simulation, const std::filesystem::path& path)
{
    if (network_mode_)
        return;
    const auto loaded = sim::load_scene_file(path);
    if (!loaded)
    {
        status_message_ = "Could not load scene: " + loaded.error();
        return;
    }
    const sim::SceneDocument previous = document_;
    document_ = loaded.value();
    std::string message;
    if (!apply_document(simulation, &message))
    {
        document_ = previous;
        status_message_ = "Could not apply scene: " + message;
        return;
    }
    current_scene_path_ = path;
    history_ = sim::SceneHistory{};
    selected_entity_id_ = 0;
    dirty_ = false;
    status_message_ = "Loaded " + path.string();
}
void SceneEditor::update(platform::Input& input,
                         sim::Simulation& simulation,
                         renderer::FrameSettings& frame,
                         double delta_seconds,
                         SDL_Window* window)
{
    if (!initialized_ || network_mode_)
        return;
    const bool control = input.key_down(SDL_SCANCODE_LCTRL) || input.key_down(SDL_SCANCODE_RCTRL);
    const bool ui_captures_keys =
        ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureKeyboard;
    if (!ui_captures_keys && mode_ == EditorMode::Edit)
    {
        if (input.consume_key_pressed(SDL_SCANCODE_DELETE) && selected_entity_id_ != 0)
        {
            auto found = std::find_if(document_.entities.begin(),
                                      document_.entities.end(),
                                      [this](const auto& entity)
                                      { return entity.id == selected_entity_id_; });
            if (found != document_.entities.end())
            {
                sim::SceneDocument before = document_;
                document_.entities.erase(found);
                selected_entity_id_ = 0;
                record_document_edit(simulation, "Delete entity", std::move(before));
            }
        }
        if (control && input.consume_key_pressed(SDL_SCANCODE_D) && selected_entity_id_ != 0)
        {
            const auto selected = std::find_if(document_.entities.begin(),
                                               document_.entities.end(),
                                               [this](const auto& entity)
                                               { return entity.id == selected_entity_id_; });
            if (selected != document_.entities.end())
            {
                sim::SceneDocument before = document_;
                auto clone = *selected;
                std::uint64_t next_id = 1;
                for (const auto& entity : document_.entities)
                    if (entity.id >= next_id && entity.id != UINT64_MAX)
                        next_id = entity.id + 1;
                if (next_id != 0)
                {
                    clone.id = next_id;
                    clone.name += " Copy";
                    clone.transform.position.x += 1.0F;
                    document_.entities.push_back(std::move(clone));
                    selected_entity_id_ = next_id;
                    record_document_edit(simulation, "Duplicate entity", std::move(before));
                }
            }
        }
        if (control && input.consume_key_pressed(SDL_SCANCODE_S))
            save_current();
        if (control && input.consume_key_pressed(SDL_SCANCODE_Z))
            undo(simulation);
        if (control && input.consume_key_pressed(SDL_SCANCODE_Y))
            redo(simulation);
        if (input.consume_key_pressed(SDL_SCANCODE_F))
        {
            const auto selected = std::find_if(document_.entities.begin(),
                                               document_.entities.end(),
                                               [this](const auto& entity)
                                               { return entity.id == selected_entity_id_; });
            if (selected != document_.entities.end())
            {
                frame.camera.target = {selected->transform.position.x,
                                       selected->transform.position.y,
                                       selected->transform.position.z};
                frame.camera.horizontal_distance =
                    std::clamp(frame.camera.horizontal_distance, 2.0F, 30.0F);
            }
        }
    }
    if (mode_ != EditorMode::Edit)
    {
        if (mouse_look_active_ && window != nullptr)
        {
            static_cast<void>(SDL_SetWindowRelativeMouseMode(window, false));
            mouse_look_active_ = false;
        }
        return;
    }
    if (window == nullptr)
        return;
    const float dt = static_cast<float>(std::clamp(delta_seconds, 0.0, 0.1));
    const float wheel = input.consume_mouse_wheel_y();
    if (viewport_hovered_ && wheel != 0.0F)
        movement_speed_ = std::clamp(movement_speed_ * std::pow(1.2F, wheel), 0.25F, 100.0F);
    const bool right_down = input.mouse_button_down(SDL_BUTTON_RIGHT) && viewport_hovered_;
    if (right_down && !mouse_look_active_)
    {
        mouse_look_active_ = SDL_SetWindowRelativeMouseMode(window, true);
        previous_mouse_x_ = input.mouse_x();
        previous_mouse_y_ = input.mouse_y();
    }
    else if (!right_down && mouse_look_active_)
    {
        static_cast<void>(SDL_SetWindowRelativeMouseMode(window, false));
        mouse_look_active_ = false;
    }
    if (mouse_look_active_)
    {
        float dx = 0.0F, dy = 0.0F;
        static_cast<void>(SDL_GetRelativeMouseState(&dx, &dy));
        frame.camera.yaw_radians -= dx * 0.003F;
        frame.camera.height = std::clamp(frame.camera.height + dy * 0.025F, 0.2F, 100.0F);
    }
    const float forward = (input.key_down(SDL_SCANCODE_W) ? 1.0F : 0.0F) -
                          (input.key_down(SDL_SCANCODE_S) ? 1.0F : 0.0F);
    const float strafe = (input.key_down(SDL_SCANCODE_D) ? 1.0F : 0.0F) -
                         (input.key_down(SDL_SCANCODE_A) ? 1.0F : 0.0F);
    if ((forward != 0.0F || strafe != 0.0F) && mouse_look_active_ && viewport_hovered_ &&
        (!ui_captures_keys || mouse_look_active_))
    {
        const float yaw = frame.camera.yaw_radians;
        const float speed = movement_speed_ * dt;
        frame.camera.target[0] += (std::sin(yaw) * forward + std::cos(yaw) * strafe) * speed;
        frame.camera.target[2] += (std::cos(yaw) * forward - std::sin(yaw) * strafe) * speed;
    }
}
bool SceneEditor::is_playing() const noexcept
{
    return mode_ == EditorMode::Play;
}
const sim::SceneDocument& SceneEditor::document() const noexcept
{
    return document_;
}
deadblizz::assets::AssetRegistry& SceneEditor::assets() noexcept
{
    return assets_;
}
const std::filesystem::path& SceneEditor::current_scene_path() const noexcept
{
    return current_scene_path_;
}
} // namespace db::editor
