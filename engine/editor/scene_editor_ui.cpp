#include "assets/asset_data.hpp"
#include "editor/editor_math.hpp"
#include "editor/scene_editor.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <imgui.h>
#include <imgui_stdlib.h>
#include <limits>
#include <utility>

#include <ImGuizmo.h>
namespace db::editor
{
namespace
{
constexpr float PI = 3.14159265358979323846F;
constexpr float DEG_TO_RAD = PI / 180.0F;
constexpr float RAD_TO_DEG = 180.0F / PI;
constexpr ImGuiWindowFlags FIXED_WINDOW = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                          ImGuiWindowFlags_NoCollapse |
                                          ImGuiWindowFlags_NoSavedSettings;
using Vec = math::Vector;
float dot(Vec a, Vec b) noexcept
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
Vec subtract(Vec a, Vec b) noexcept
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
float length(Vec value) noexcept
{
    return std::sqrt(dot(value, value));
}
Vec normalize(Vec value) noexcept
{
    const float magnitude = length(value);
    return magnitude > 1.0e-7F
               ? Vec{value[0] / magnitude, value[1] / magnitude, value[2] / magnitude}
               : Vec{0.0F, 0.0F, -1.0F};
}
game::Vec3 as_vec3(const float value[3]) noexcept
{
    return {value[0], value[1], value[2]};
}
bool ray_box(Vec origin,
             Vec direction,
             const deadblizz::assets::MeshBounds& bounds,
             float& distance) noexcept
{
    float near_value = 0.0F;
    float far_value = std::numeric_limits<float>::max();
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        if (std::fabs(direction[axis]) < 1.0e-7F)
        {
            if (origin[axis] < bounds.minimum[axis] || origin[axis] > bounds.maximum[axis])
                return false;
            continue;
        }
        float first = (bounds.minimum[axis] - origin[axis]) / direction[axis];
        float second = (bounds.maximum[axis] - origin[axis]) / direction[axis];
        if (first > second)
            std::swap(first, second);
        near_value = std::max(near_value, first);
        far_value = std::min(far_value, second);
        if (near_value > far_value)
            return false;
    }
    distance = near_value;
    return far_value >= 0.0F;
}
std::optional<Vec> ground_point(const math::Matrix& vp, float x, float y, float width, float height)
{
    const auto points = math::ray(vp, x, y, width, height);
    if (!points)
        return std::nullopt;
    const Vec direction = normalize(subtract((*points)[1], (*points)[0]));
    if (std::fabs(direction[1]) < 1.0e-6F)
        return std::nullopt;
    const float distance = -(*points)[0][1] / direction[1];
    if (distance < 0.0F)
        return std::nullopt;
    return Vec{
        (*points)[0][0] + direction[0] * distance, 0.0F, (*points)[0][2] + direction[2] * distance};
}
void copy_to_buffer(char* buffer, std::size_t capacity, const std::string& value)
{
    if (capacity == 0)
        return;
    const std::size_t copied = std::min(capacity - 1, value.size());
    std::memcpy(buffer, value.data(), copied);
    buffer[copied] = '\0';
}
} // namespace
void SceneEditor::build_ui(sim::Simulation& simulation,
                           renderer::FrameSettings& frame,
                           float viewport_width,
                           float viewport_height)
{
    if (!initialized_ || ImGui::GetCurrentContext() == nullptr || viewport_width <= 0.0F ||
        viewport_height <= 0.0F)
        return;
    if (network_mode_)
    {
        ImGui::SetNextWindowPos(ImVec2(230.0F, 26.0F), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.78F);
        ImGui::Begin("Network session",
                     nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::TextUnformatted("Online: local Play and scene editing are disabled.");
        ImGui::End();
    }
    ImGui::BeginDisabled(network_mode_);
    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            const bool can_edit = mode_ == EditorMode::Edit;
            if (ImGui::MenuItem("New", nullptr, false, can_edit))
                create_new_scene(simulation);
            if (ImGui::MenuItem("Open...", nullptr, false, can_edit))
            {
                dialog_kind_ = "open";
                path_buffer_.clear();
            }
            if (ImGui::MenuItem("Save", "Ctrl+S", false, can_edit))
                save_current();
            if (ImGui::MenuItem("Save As...", nullptr, false, can_edit))
            {
                dialog_kind_ = "save";
                path_buffer_ = current_scene_path_.string();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit"))
        {
            if (ImGui::MenuItem(
                    "Undo", "Ctrl+Z", false, history_.can_undo() && mode_ == EditorMode::Edit))
                undo(simulation);
            if (ImGui::MenuItem(
                    "Redo", "Ctrl+Y", false, history_.can_redo() && mode_ == EditorMode::Edit))
                redo(simulation);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Scene"))
        {
            if (mode_ == EditorMode::Edit)
            {
                if (ImGui::MenuItem("Play"))
                    start_play(simulation);
            }
            else if (ImGui::MenuItem("Stop"))
                stop_play(simulation);
            ImGui::EndMenu();
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(mode_ == EditorMode::Play ? "PLAYING" : (dirty_ ? "EDIT*" : "EDIT"));
        ImGui::EndMainMenuBar();
    }
    const float width = viewport_width;
    const float height = viewport_height;
    const float left_width = 230.0F;
    const float right_width = 300.0F;
    const float asset_height = 185.0F;
    ImGui::SetNextWindowPos(ImVec2(0.0F, 22.0F), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(left_width, std::max(80.0F, height - asset_height - 22.0F)),
                             ImGuiCond_Always);
    ImGui::Begin("Hierarchy", nullptr, FIXED_WINDOW);
    ImGui::InputTextWithHint("##hierarchy-search", "Search entities", &hierarchy_filter_);
    ImGui::Separator();
    for (const auto& entity : document_.entities)
    {
        if (!hierarchy_filter_.empty() && entity.name.find(hierarchy_filter_) == std::string::npos)
            continue;
        const bool selected = entity.id == selected_entity_id_;
        const std::string label = entity.name + "##" + std::to_string(entity.id);
        if (ImGui::Selectable(label.c_str(), selected))
            selected_entity_id_ = entity.id;
    }
    ImGui::End();
    ImGui::SetNextWindowPos(ImVec2(std::max(left_width, width - right_width), 22.0F),
                            ImGuiCond_Always);
    ImGui::SetNextWindowSize(
        ImVec2(std::max(180.0F, right_width), std::max(80.0F, height - asset_height - 22.0F)),
        ImGuiCond_Always);
    ImGui::Begin("Inspector",
                 nullptr,
                 FIXED_WINDOW | (mode_ == EditorMode::Play ? ImGuiWindowFlags_NoInputs : 0));
    inspector_item_active_ = false;
    if (mode_ == EditorMode::Play)
    {
        ImGui::TextUnformatted("Inspector is locked during Play.");
    }
    else
    {
        const auto apply_live_edit = [&](sim::SceneDocument before)
        {
            if (!pending_inspector_before_)
                pending_inspector_before_ = std::move(before);
            const auto validation = sim::validate_scene(document_);
            if (!validation)
            {
                document_ = *pending_inspector_before_;
                pending_inspector_before_.reset();
                static_cast<void>(apply_document(simulation));
                status_message_ = "Edit rejected: " + validation.error();
                return;
            }
            dirty_ = true;
            if (!apply_document(simulation))
            {
                const std::string error = status_message_;
                document_ = *pending_inspector_before_;
                pending_inspector_before_.reset();
                static_cast<void>(apply_document(simulation));
                status_message_ = "Edit rejected: " + error;
            }
        };
        auto selected =
            std::find_if(document_.entities.begin(),
                         document_.entities.end(),
                         [this](const auto& entity) { return entity.id == selected_entity_id_; });
        if (selected == document_.entities.end())
        {
            ImGui::TextUnformatted("No entity selected");
        }
        else
        {
            sim::SceneDocument before_widgets;
            bool changed = false;
            auto note_change = [&]
            {
                if (!changed)
                {
                    before_widgets = document_;
                    changed = true;
                }
            };
            char name[256]{};
            copy_to_buffer(name, sizeof(name), selected->name);
            if (ImGui::InputText("Name", name, sizeof(name)))
            {
                note_change();
                selected->name = name;
            }
            float position[3]{selected->transform.position.x,
                              selected->transform.position.y,
                              selected->transform.position.z};
            if (ImGui::DragFloat3("Position", position, 0.05F))
            {
                note_change();
                selected->transform.position = as_vec3(position);
            }
            float rotation[3]{selected->transform.rotation.x * RAD_TO_DEG,
                              selected->transform.rotation.y * RAD_TO_DEG,
                              selected->transform.rotation.z * RAD_TO_DEG};
            if (ImGui::DragFloat3("Rotation (deg)", rotation, 1.0F))
            {
                note_change();
                selected->transform.rotation = {
                    rotation[0] * DEG_TO_RAD, rotation[1] * DEG_TO_RAD, rotation[2] * DEG_TO_RAD};
            }
            float scale[3]{selected->transform.scale.x,
                           selected->transform.scale.y,
                           selected->transform.scale.z};
            if (ImGui::DragFloat3("Scale", scale, 0.02F, 0.001F, 1000.0F))
            {
                note_change();
                selected->transform.scale = as_vec3(scale);
            }
            bool has_mesh = selected->mesh.has_value();
            if (ImGui::Checkbox("Mesh", &has_mesh))
            {
                note_change();
                if (has_mesh)
                    selected->mesh = game::MeshRef{};
                else
                    selected->mesh.reset();
            }
            if (selected->mesh)
            {
                char asset_path[512]{};
                copy_to_buffer(asset_path, sizeof(asset_path), selected->mesh->asset_path);
                if (ImGui::InputText("Asset path", asset_path, sizeof(asset_path)))
                {
                    note_change();
                    selected->mesh->asset_path = asset_path;
                }
                int mesh_index = static_cast<int>(selected->mesh->mesh_index);
                if (ImGui::InputInt("Mesh index", &mesh_index))
                {
                    note_change();
                    selected->mesh->mesh_index =
                        static_cast<std::uint32_t>(std::max(mesh_index, 0));
                }
                if (ImGui::BeginCombo("Choose asset", selected->mesh->asset_path.c_str()))
                {
                    for (const auto& asset_path_item : assets_.paths())
                    {
                        const bool is_selected = selected->mesh->asset_path == asset_path_item;
                        if (ImGui::Selectable(asset_path_item.c_str(), is_selected))
                        {
                            note_change();
                            selected->mesh->asset_path = asset_path_item;
                            selected->mesh->mesh_index = 0;
                        }
                        if (is_selected)
                            ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            }
            bool has_collider = selected->collider.has_value();
            if (ImGui::Checkbox("Collider", &has_collider))
            {
                note_change();
                if (has_collider)
                    selected->collider = game::Collider{};
                else
                    selected->collider.reset();
            }
            if (selected->collider)
            {
                int shape = static_cast<int>(selected->collider->shape);
                constexpr const char* shapes[] = {"Box", "Sphere", "Capsule"};
                if (ImGui::Combo("Shape", &shape, shapes, 3))
                {
                    note_change();
                    selected->collider->shape =
                        static_cast<game::ColliderShape>(std::clamp(shape, 0, 2));
                }
                if (selected->collider->shape == game::ColliderShape::Box)
                {
                    float extents[3]{selected->collider->half_extents.x,
                                     selected->collider->half_extents.y,
                                     selected->collider->half_extents.z};
                    if (ImGui::DragFloat3("Half extents", extents, 0.02F, 0.001F, 1000.0F))
                    {
                        note_change();
                        selected->collider->half_extents = as_vec3(extents);
                    }
                }
                if (selected->collider->shape != game::ColliderShape::Box)
                {
                    float radius = selected->collider->radius;
                    if (ImGui::DragFloat("Radius", &radius, 0.02F, 0.001F, 1000.0F))
                    {
                        note_change();
                        selected->collider->radius = radius;
                    }
                }
                if (selected->collider->shape == game::ColliderShape::Capsule)
                {
                    float collider_height = selected->collider->height;
                    if (ImGui::DragFloat("Height", &collider_height, 0.02F, 0.001F, 1000.0F))
                    {
                        note_change();
                        selected->collider->height = collider_height;
                    }
                }
            }
            bool is_static = selected->static_body;
            if (ImGui::Checkbox("Static body", &is_static))
            {
                note_change();
                selected->static_body = is_static;
            }
            bool player_controlled = selected->player_controlled;
            const bool other_player =
                std::any_of(document_.entities.begin(),
                            document_.entities.end(),
                            [id = selected->id](const auto& entity)
                            { return entity.id != id && entity.player_controlled; });
            ImGui::BeginDisabled(other_player && !player_controlled);
            if (ImGui::Checkbox("Player controlled", &player_controlled))
            {
                note_change();
                selected->player_controlled = player_controlled;
            }
            ImGui::EndDisabled();
            if (changed)
            {
                apply_live_edit(std::move(before_widgets));
            }
        }
        ImGui::SeparatorText("Directional Light");
        float direction[3]{document_.directional_light.direction.x,
                           document_.directional_light.direction.y,
                           document_.directional_light.direction.z};
        if (ImGui::DragFloat3("Direction", direction, 0.02F, -100.0F, 100.0F))
        {
            sim::SceneDocument before = document_;
            if (direction[0] * direction[0] + direction[1] * direction[1] +
                    direction[2] * direction[2] <
                1.0e-6F)
                direction[1] = 1.0F;
            document_.directional_light.direction = as_vec3(direction);
            apply_live_edit(std::move(before));
        }
        float light_color[3]{document_.directional_light.color.x,
                             document_.directional_light.color.y,
                             document_.directional_light.color.z};
        if (ImGui::ColorEdit3("Color", light_color))
        {
            sim::SceneDocument before = document_;
            document_.directional_light.color = as_vec3(light_color);
            apply_live_edit(std::move(before));
        }
        float ambient = document_.directional_light.ambient_strength;
        if (ImGui::SliderFloat("Ambient", &ambient, 0.0F, 1.0F))
        {
            sim::SceneDocument before = document_;
            document_.directional_light.ambient_strength = ambient;
            apply_live_edit(std::move(before));
        }
        frame.light.direction = {document_.directional_light.direction.x,
                                 document_.directional_light.direction.y,
                                 document_.directional_light.direction.z};
        frame.light.color = {document_.directional_light.color.x,
                             document_.directional_light.color.y,
                             document_.directional_light.color.z};
        frame.light.ambient_strength = document_.directional_light.ambient_strength;
    }
    inspector_item_active_ = ImGui::IsAnyItemActive();
    if (pending_inspector_before_ && !inspector_item_active_)
    {
        auto before = std::move(*pending_inspector_before_);
        pending_inspector_before_.reset();
        record_document_edit(simulation, "Edit scene properties", std::move(before));
    }
    ImGui::End();
    ImGui::SetNextWindowPos(ImVec2(0.0F, std::max(22.0F, height - asset_height)), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, asset_height), ImGuiCond_Always);
    ImGui::Begin("Assets",
                 nullptr,
                 FIXED_WINDOW | (mode_ == EditorMode::Play ? ImGuiWindowFlags_NoInputs : 0));
    ImGui::SetNextItemWidth(250.0F);
    ImGui::InputTextWithHint("##asset-search", "Filter .gltf assets", &asset_filter_);
    ImGui::SameLine();
    ImGui::Text("Root: %s", assets_.asset_root().string().c_str());
    ImGui::BeginChild("asset-list",
                      ImVec2(0.0F, 0.0F),
                      ImGuiChildFlags_None,
                      ImGuiWindowFlags_HorizontalScrollbar);
    for (const auto& path : assets_.paths())
    {
        if (!asset_filter_.empty() && path.find(asset_filter_) == std::string::npos)
            continue;
        ImGui::PushID(path.c_str());
        if (ImGui::Selectable(
                path.c_str(), selected_asset_path_ == path, ImGuiSelectableFlags_AllowDoubleClick))
        {
            selected_asset_path_ = path;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && mode_ == EditorMode::Edit)
            {
                auto loaded = assets_.load(path);
                if (loaded && loaded.value() != nullptr && !loaded.value()->meshes.empty())
                {
                    Vec where{frame.camera.target[0], 0.0F, frame.camera.target[2]};
                    const ImVec2 mouse = ImGui::GetIO().MousePos;
                    if (viewport_hovered_)
                    {
                        const ImVec2 origin = ImGui::GetMainViewport()->Pos;
                        const math::Matrix vp = math::view_projection(frame.camera, width / height);
                        const auto ground =
                            ground_point(vp, mouse.x - origin.x, mouse.y - origin.y, width, height);
                        if (ground)
                            where = *ground;
                    }
                    sim::SceneDocument before = document_;
                    std::uint64_t new_id = 1;
                    for (const auto& entity : document_.entities)
                        if (entity.id >= new_id && entity.id != UINT64_MAX)
                            new_id = entity.id + 1;
                    if (new_id != 0)
                    {
                        sim::SceneEntity entity;
                        entity.id = new_id;
                        entity.name = std::filesystem::path(path).stem().string();
                        entity.transform.position = {where[0], where[1], where[2]};
                        entity.mesh = game::MeshRef{path, 0};
                        document_.entities.push_back(std::move(entity));
                        selected_entity_id_ = new_id;
                        record_document_edit(simulation, "Spawn mesh", std::move(before));
                    }
                }
                else
                    status_message_ =
                        loaded ? "Asset has no meshes" : "Asset load failed: " + loaded.error();
            }
        }
        if (ImGui::BeginDragDropSource())
        {
            ImGui::SetDragDropPayload("DB_GLTF_ASSET", path.c_str(), path.size() + 1);
            ImGui::TextUnformatted(path.c_str());
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::End();
    const float view_x = left_width;
    const float view_y = 22.0F;
    const float view_w = std::max(1.0F, width - left_width - right_width);
    const float view_h = std::max(1.0F, height - asset_height - 22.0F);
    ImGui::SetNextWindowPos(ImVec2(view_x, view_y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(view_w, view_h), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.02F, 0.025F, 0.035F, 0.12F));
    ImGui::Begin("Scene Viewport",
                 nullptr,
                 FIXED_WINDOW | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    const ImVec2 screen_pos = ImGui::GetWindowPos();
    const ImVec2 content_min = ImGui::GetWindowContentRegionMin();
    viewport_x_ = screen_pos.x + content_min.x;
    const ImVec2 content_max = ImGui::GetWindowContentRegionMax();
    ImGui::TextDisabled(
        "W/E/R transform  |  Shift toggles snap  |  RMB camera  |  WASD move  |  Wheel speed");
    ImGui::SameLine();
    ImGui::Checkbox("Snap", &snap_enabled_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(85.0F);
    ImGui::DragFloat("##snap", &gizmo_snap_[0], 0.02F, 0.01F, 100.0F, "%.2f m");
    const ImVec2 viewport_content_pos = ImGui::GetCursorScreenPos();
    viewport_y_ = viewport_content_pos.y;
    viewport_width_ = std::max(1.0F, content_max.x - content_min.x);
    viewport_height_ = std::max(1.0F, screen_pos.y + content_max.y - viewport_y_);
    const ImVec2 mouse_position = ImGui::GetIO().MousePos;
    viewport_hovered_ =
        ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        mouse_position.x >= viewport_x_ && mouse_position.x <= viewport_x_ + viewport_width_ &&
        mouse_position.y >= viewport_y_ && mouse_position.y <= viewport_y_ + viewport_height_;
    if (viewport_hovered_ && ImGui::IsKeyPressed(ImGuiKey_W, false))
        gizmo_operation_ = 0;
    if (viewport_hovered_ && ImGui::IsKeyPressed(ImGuiKey_E, false))
        gizmo_operation_ = 1;
    if (viewport_hovered_ && ImGui::IsKeyPressed(ImGuiKey_R, false))
        gizmo_operation_ = 2;
    if (viewport_hovered_ && ImGui::IsKeyPressed(ImGuiKey_LeftShift, false))
        snap_enabled_ = !snap_enabled_;
    const ImVec2 viewport_min(viewport_x_, viewport_y_);
    const ImVec2 scene_origin = ImGui::GetMainViewport()->Pos;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const math::Matrix vp = math::view_projection(frame.camera, width / height);
    const math::Matrix view = math::view_matrix(frame.camera);
    const math::Matrix projection = math::projection_matrix(frame.camera, width / height);
    ImGuizmo::SetDrawlist(draw);
    ImGuizmo::SetRect(scene_origin.x, scene_origin.y, width, height);
    ImGuizmo::SetOrthographic(false);
    math::Matrix identity = math::identity();
    ImGuizmo::DrawGrid(view.data(), projection.data(), identity.data(), 100.0F);
    if (selected_entity_id_ != 0)
    {
        auto selected =
            std::find_if(document_.entities.begin(),
                         document_.entities.end(),
                         [this](const auto& entity) { return entity.id == selected_entity_id_; });
        if (selected != document_.entities.end())
        {
            deadblizz::assets::MeshBounds selected_bounds{};
            bool have_bounds = false;
            if (selected->mesh)
            {
                auto loaded = assets_.load(selected->mesh->asset_path);
                if (loaded && loaded.value() != nullptr &&
                    selected->mesh->mesh_index < loaded.value()->meshes.size())
                {
                    const auto bounds = deadblizz::assets::bounds(
                        loaded.value()->meshes[selected->mesh->mesh_index]);
                    if (bounds)
                    {
                        selected_bounds = *bounds;
                        have_bounds = true;
                    }
                }
            }
            if (have_bounds)
            {
                const math::Matrix model = math::entity_matrix(selected->transform);
                std::array<ImVec2, 8> projected{};
                bool all_projected = true;
                for (unsigned int corner = 0; corner < 8; ++corner)
                {
                    const Vec local{(corner & 1U) != 0U ? selected_bounds.maximum[0]
                                                        : selected_bounds.minimum[0],
                                    (corner & 2U) != 0U ? selected_bounds.maximum[1]
                                                        : selected_bounds.minimum[1],
                                    (corner & 4U) != 0U ? selected_bounds.maximum[2]
                                                        : selected_bounds.minimum[2]};
                    const Vec world = math::transform_point(model, local);
                    const auto point = math::project(vp, world, width, height);
                    if (!point)
                    {
                        all_projected = false;
                        break;
                    }
                    projected[corner] =
                        ImVec2(scene_origin.x + (*point)[0], scene_origin.y + (*point)[1]);
                }
                if (all_projected)
                {
                    constexpr std::array<std::array<unsigned int, 2>, 12> edges{{{{0, 1}},
                                                                                 {{0, 2}},
                                                                                 {{0, 4}},
                                                                                 {{1, 3}},
                                                                                 {{1, 5}},
                                                                                 {{2, 3}},
                                                                                 {{2, 6}},
                                                                                 {{3, 7}},
                                                                                 {{4, 5}},
                                                                                 {{4, 6}},
                                                                                 {{5, 7}},
                                                                                 {{6, 7}}}};
                    for (const auto& edge : edges)
                        draw->AddLine(projected[edge[0]],
                                      projected[edge[1]],
                                      IM_COL32(255, 200, 45, 255),
                                      2.0F);
                }
            }
            if (mode_ == EditorMode::Edit)
            {
                math::Matrix model = math::entity_matrix(selected->transform);
                const ImGuizmo::OPERATION operation =
                    gizmo_operation_ == 1
                        ? ImGuizmo::ROTATE
                        : (gizmo_operation_ == 2 ? ImGuizmo::SCALE : ImGuizmo::TRANSLATE);
                float translate_snap[3]{gizmo_snap_[0], gizmo_snap_[0], gizmo_snap_[0]};
                const float rotate_snap[3]{15.0F, 15.0F, 15.0F};
                const float scale_snap[3]{0.1F, 0.1F, 0.1F};
                const float* snap =
                    snap_enabled_
                        ? (operation == ImGuizmo::ROTATE
                               ? rotate_snap
                               : (operation == ImGuizmo::SCALE ? scale_snap : translate_snap))
                        : nullptr;
                const bool changed = ImGuizmo::Manipulate(view.data(),
                                                          projection.data(),
                                                          operation,
                                                          ImGuizmo::LOCAL,
                                                          model.data(),
                                                          nullptr,
                                                          snap);
                const bool using_gizmo = ImGuizmo::IsUsing();
                if ((using_gizmo || changed) && !gizmo_before_)
                    gizmo_before_ = document_;
                if (changed)
                {
                    float position[3]{}, rotation[3]{}, scale[3]{};
                    ImGuizmo::DecomposeMatrixToComponents(model.data(), position, rotation, scale);
                    selected->transform.position = as_vec3(position);
                    selected->transform.rotation = {rotation[0] * DEG_TO_RAD,
                                                    rotation[1] * DEG_TO_RAD,
                                                    rotation[2] * DEG_TO_RAD};
                    selected->transform.scale = as_vec3(scale);
                    dirty_ = true;
                    static_cast<void>(apply_document(simulation));
                }
                if (gizmo_before_ && gizmo_using_ == false && !using_gizmo)
                {
                    auto before = std::move(*gizmo_before_);
                    gizmo_before_.reset();
                    record_document_edit(simulation, "Transform entity", std::move(before));
                }
                gizmo_using_ = using_gizmo;
            }
        }
    }
    ImGui::SetCursorScreenPos(viewport_min);
    ImGui::InvisibleButton("viewport-input",
                           ImVec2(viewport_width_, viewport_height_),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("DB_GLTF_ASSET"))
        {
            const auto* path = static_cast<const char*>(payload->Data);
            if (path != nullptr && mode_ == EditorMode::Edit)
            {
                auto loaded = assets_.load(path);
                if (!loaded || loaded.value() == nullptr || loaded.value()->meshes.empty())
                {
                    status_message_ =
                        loaded ? "Asset has no meshes" : "Asset load failed: " + loaded.error();
                }
                else
                {
                    const ImVec2 mouse = ImGui::GetIO().MousePos;
                    const auto ground = ground_point(
                        vp, mouse.x - scene_origin.x, mouse.y - scene_origin.y, width, height);
                    const Vec where =
                        ground.value_or(Vec{frame.camera.target[0], 0.0F, frame.camera.target[2]});
                    sim::SceneDocument before = document_;
                    std::uint64_t next_id = 1;
                    for (const auto& entity : document_.entities)
                        if (entity.id >= next_id && entity.id != UINT64_MAX)
                            next_id = entity.id + 1;
                    if (next_id != 0)
                    {
                        sim::SceneEntity entity;
                        entity.id = next_id;
                        entity.name = std::filesystem::path(path).stem().string();
                        entity.transform.position = {where[0], where[1], where[2]};
                        entity.mesh = game::MeshRef{path, 0};
                        document_.entities.push_back(std::move(entity));
                        selected_entity_id_ = next_id;
                        record_document_edit(simulation, "Spawn mesh", std::move(before));
                    }
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !ImGuizmo::IsOver() && mode_ == EditorMode::Edit)
    {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const auto ray_points =
            math::ray(vp, mouse.x - scene_origin.x, mouse.y - scene_origin.y, width, height);
        float closest = std::numeric_limits<float>::max();
        std::uint64_t hit_id = 0;
        if (ray_points)
        {
            const Vec ray_origin = (*ray_points)[0];
            const Vec ray_direction = normalize(subtract((*ray_points)[1], (*ray_points)[0]));
            for (const auto& entity : document_.entities)
            {
                if (!entity.mesh)
                    continue;
                auto loaded = assets_.load(entity.mesh->asset_path);
                if (!loaded || loaded.value() == nullptr ||
                    entity.mesh->mesh_index >= loaded.value()->meshes.size())
                    continue;
                const auto bounds =
                    deadblizz::assets::bounds(loaded.value()->meshes[entity.mesh->mesh_index]);
                if (!bounds)
                    continue;
                const auto inverse_model = math::inverse(math::entity_matrix(entity.transform));
                if (!inverse_model)
                    continue;
                const Vec local_origin = math::transform_point(*inverse_model, ray_origin);
                const Vec world_end = {ray_origin[0] + ray_direction[0],
                                       ray_origin[1] + ray_direction[1],
                                       ray_origin[2] + ray_direction[2]};
                const Vec local_end = math::transform_point(*inverse_model, world_end);
                const Vec local_direction = normalize(subtract(local_end, local_origin));
                float distance = 0.0F;
                if (ray_box(local_origin, local_direction, *bounds, distance) && distance >= 0.0F)
                {
                    const Vec local_hit{local_origin[0] + local_direction[0] * distance,
                                        local_origin[1] + local_direction[1] * distance,
                                        local_origin[2] + local_direction[2] * distance};
                    const Vec world_hit =
                        math::transform_point(math::entity_matrix(entity.transform), local_hit);
                    const float world_distance = length(subtract(world_hit, ray_origin));
                    if (world_distance < closest)
                    {
                        closest = world_distance;
                        hit_id = entity.id;
                    }
                }
            }
        }
        selected_entity_id_ = hit_id;
    }
    ImGui::End();
    ImGui::PopStyleColor();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !dialog_kind_.empty())
        dialog_kind_.clear();
    if (!dialog_kind_.empty())
    {
        const bool save_dialog = dialog_kind_ == "save";
        ImGui::OpenPopup(save_dialog ? "Save scene" : "Open scene");
        if (ImGui::BeginPopupModal(save_dialog ? "Save scene" : "Open scene",
                                   nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::TextUnformatted(save_dialog ? "Scene file path (.dbscene):"
                                               : "Scene file path (.dbscene):");
            ImGui::SetNextItemWidth(480.0F);
            const bool enter = ImGui::InputText(
                "##scene-path", &path_buffer_, ImGuiInputTextFlags_EnterReturnsTrue);
            if (ImGui::Button(save_dialog ? "Save" : "Open") || enter)
            {
                if (!path_buffer_.empty())
                {
                    std::filesystem::path path(path_buffer_);
                    if (save_dialog)
                    {
                        if (path.extension().empty())
                            path += ".dbscene";
                        if (path.extension() != ".dbscene")
                        {
                            status_message_ = "Scene files must use the .dbscene extension";
                        }
                        else
                        {
                            const auto result = sim::save_scene_file(path, document_);
                            if (result)
                            {
                                current_scene_path_ = path;
                                dirty_ = false;
                                status_message_ = "Saved " + path.string();
                            }
                            else
                                status_message_ = "Save failed: " + result.error();
                        }
                    }
                    else if (path.extension() != ".dbscene")
                        status_message_ = "Scene files must use the .dbscene extension";
                    else
                        load_scene(simulation, path);
                }
                dialog_kind_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
            {
                dialog_kind_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    if (!status_message_.empty())
    {
        ImGui::SetNextWindowPos(ImVec2(left_width + 8.0F, height - asset_height - 46.0F),
                                ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.65F);
        ImGui::Begin("Editor status",
                     nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoNav);
        ImGui::TextWrapped("%s", status_message_.c_str());
        ImGui::End();
    }
    ImGui::EndDisabled();
}
} // namespace db::editor
