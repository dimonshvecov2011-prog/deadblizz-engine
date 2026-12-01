#include "sim/scene.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>
#include <string_view>
#include <type_traits>

namespace db::sim
{
namespace
{
using Json = nlohmann::json;

SceneResult<void> invalid(std::string message)
{
    return SceneResult<void>::failure(std::move(message));
}

bool finite(game::Vec3 value) noexcept
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

Json vec3_json(game::Vec3 value)
{
    return Json::array({value.x, value.y, value.z});
}

bool read_float(const Json& value, float& output)
{
    if (!value.is_number())
    {
        return false;
    }
    output = value.get<float>();
    return std::isfinite(output);
}

bool read_vec3(const Json& value, game::Vec3& output)
{
    return value.is_array() && value.size() == 3 && read_float(value[0], output.x) &&
           read_float(value[1], output.y) && read_float(value[2], output.z);
}

bool read_u64(const Json& value, std::uint64_t& output)
{
    if (value.is_number_unsigned())
    {
        output = value.get<std::uint64_t>();
        return true;
    }
    if (value.is_number_integer())
    {
        const auto signed_value = value.get<std::int64_t>();
        if (signed_value < 0)
        {
            return false;
        }
        output = static_cast<std::uint64_t>(signed_value);
        return true;
    }
    return false;
}

std::string collider_shape_name(game::ColliderShape shape)
{
    switch (shape)
    {
    case game::ColliderShape::Box:
        return "box";
    case game::ColliderShape::Sphere:
        return "sphere";
    case game::ColliderShape::Capsule:
        return "capsule";
    }
    return "invalid";
}

Json entity_json(const SceneEntity& entity)
{
    Json components = Json::object();
    components["Transform"] = {{"position", vec3_json(entity.transform.position)},
                               {"rotation", vec3_json(entity.transform.rotation)},
                               {"scale", vec3_json(entity.transform.scale)}};
    if (entity.mesh)
    {
        components["MeshRef"] = {{"asset_path", entity.mesh->asset_path},
                                 {"mesh_index", entity.mesh->mesh_index}};
    }
    if (entity.collider)
    {
        components["Collider"] = {{"shape", collider_shape_name(entity.collider->shape)},
                                  {"half_extents", vec3_json(entity.collider->half_extents)},
                                  {"radius", entity.collider->radius},
                                  {"height", entity.collider->height}};
    }
    if (entity.static_body)
    {
        components["StaticBody"] = Json::object();
    }
    if (entity.player_controlled)
    {
        components["PlayerControlled"] = Json::object();
    }
    return {{"id", entity.id}, {"name", entity.name}, {"components", std::move(components)}};
}

Json scene_json(const SceneDocument& scene)
{
    std::vector<SceneEntity> sorted = scene.entities;
    std::sort(sorted.begin(),
              sorted.end(),
              [](const auto& left, const auto& right) { return left.id < right.id; });
    Json entities = Json::array();
    for (const auto& entity : sorted)
    {
        entities.push_back(entity_json(entity));
    }
    const auto& light = scene.directional_light;
    return {{"format", "deadblizz_scene"},
            {"version", scene.version},
            {"directional_light",
             {{"direction", vec3_json(light.direction)},
              {"color", vec3_json(light.color)},
              {"ambient_strength", light.ambient_strength}}},
            {"entities", std::move(entities)}};
}

bool safe_asset_path(const std::string& path)
{
    if (path.empty() || path.find('\\') != std::string::npos)
    {
        return false;
    }
    const std::filesystem::path parsed(path);
    if (parsed.is_absolute() || parsed.has_root_name() || parsed.has_root_directory() ||
        parsed.extension() != ".gltf" || parsed.lexically_normal().generic_string() != path)
    {
        return false;
    }
    for (const auto& part : parsed)
    {
        if (part == ".." || part == ".")
        {
            return false;
        }
    }
    return true;
}

SceneResult<SceneDocument> parse_document(const Json& root)
{
    if (!root.is_object())
    {
        return SceneResult<SceneDocument>::failure("scene root must be a JSON object");
    }
    if (!root.contains("format") || !root["format"].is_string() ||
        root["format"].get<std::string>() != "deadblizz_scene")
    {
        return SceneResult<SceneDocument>::failure("missing or invalid scene format marker");
    }
    std::uint64_t version = 0;
    if (!root.contains("version") || !read_u64(root["version"], version))
    {
        return SceneResult<SceneDocument>::failure("scene version must be a non-negative integer");
    }
    if (version != SCENE_FORMAT_VERSION)
    {
        return SceneResult<SceneDocument>::failure(
            "unsupported .dbscene version " + std::to_string(version) + "; supported version is " +
            std::to_string(SCENE_FORMAT_VERSION));
    }
    if (!root.contains("directional_light") || !root["directional_light"].is_object())
    {
        return SceneResult<SceneDocument>::failure("scene is missing directional_light settings");
    }
    if (!root.contains("entities") || !root["entities"].is_array())
    {
        return SceneResult<SceneDocument>::failure("scene entities must be a JSON array");
    }

    SceneDocument scene;
    scene.version = static_cast<std::uint32_t>(version);
    const auto& light = root["directional_light"];
    if (!light.contains("direction") ||
        !read_vec3(light["direction"], scene.directional_light.direction) ||
        !light.contains("color") || !read_vec3(light["color"], scene.directional_light.color) ||
        !light.contains("ambient_strength") ||
        !read_float(light["ambient_strength"], scene.directional_light.ambient_strength))
    {
        return SceneResult<SceneDocument>::failure("directional_light contains invalid parameters");
    }

    constexpr std::array<std::string_view, 5> known_components{
        "Transform", "MeshRef", "Collider", "StaticBody", "PlayerControlled"};
    for (const auto& item : root["entities"])
    {
        if (!item.is_object())
        {
            return SceneResult<SceneDocument>::failure("each scene entity must be a JSON object");
        }
        SceneEntity entity;
        if (!item.contains("id") || !read_u64(item["id"], entity.id) || entity.id == 0)
        {
            return SceneResult<SceneDocument>::failure(
                "scene entity has a missing, zero or invalid stable id");
        }
        if (!item.contains("name") || !item["name"].is_string())
        {
            return SceneResult<SceneDocument>::failure("scene entity " + std::to_string(entity.id) +
                                                       " has no valid name");
        }
        entity.name = item["name"].get<std::string>();
        if (!item.contains("components") || !item["components"].is_object())
        {
            return SceneResult<SceneDocument>::failure("scene entity " + std::to_string(entity.id) +
                                                       " has no components object");
        }
        const auto& components = item["components"];
        for (auto it = components.begin(); it != components.end(); ++it)
        {
            if (std::find(known_components.begin(), known_components.end(), it.key()) ==
                known_components.end())
            {
                return SceneResult<SceneDocument>::failure(
                    "unknown component '" + it.key() + "' on entity " + std::to_string(entity.id));
            }
        }
        for (const std::string_view tag : {"StaticBody", "PlayerControlled"})
        {
            if (components.contains(tag) && !components[std::string(tag)].is_object())
            {
                return SceneResult<SceneDocument>::failure(
                    "component '" + std::string(tag) + "' on entity " + std::to_string(entity.id) +
                    " must be an object");
            }
        }
        if (!components.contains("Transform") || !components["Transform"].is_object())
        {
            return SceneResult<SceneDocument>::failure("scene entity " + std::to_string(entity.id) +
                                                       " requires a Transform component");
        }
        const auto& transform = components["Transform"];
        if (!transform.contains("position") ||
            !read_vec3(transform["position"], entity.transform.position) ||
            !transform.contains("rotation") ||
            !read_vec3(transform["rotation"], entity.transform.rotation) ||
            !transform.contains("scale") || !read_vec3(transform["scale"], entity.transform.scale))
        {
            return SceneResult<SceneDocument>::failure(
                "Transform on entity " + std::to_string(entity.id) + " contains invalid vectors");
        }
        if (components.contains("MeshRef"))
        {
            const auto& mesh = components["MeshRef"];
            std::uint64_t mesh_index = 0;
            if (!mesh.is_object() || !mesh.contains("asset_path") ||
                !mesh["asset_path"].is_string() || !mesh.contains("mesh_index") ||
                !read_u64(mesh["mesh_index"], mesh_index) ||
                mesh_index > std::numeric_limits<std::uint32_t>::max())
            {
                return SceneResult<SceneDocument>::failure(
                    "MeshRef on entity " + std::to_string(entity.id) + " is invalid");
            }
            const std::string asset_path = mesh["asset_path"].get<std::string>();
            if (!safe_asset_path(asset_path))
            {
                return SceneResult<SceneDocument>::failure(
                    "MeshRef asset path must be a normalized .gltf path under assets/: " +
                    asset_path);
            }
            entity.mesh = game::MeshRef{asset_path, static_cast<std::uint32_t>(mesh_index)};
        }
        if (components.contains("Collider"))
        {
            const auto& collider = components["Collider"];
            if (!collider.is_object() || !collider.contains("shape") ||
                !collider["shape"].is_string())
            {
                return SceneResult<SceneDocument>::failure(
                    "Collider on entity " + std::to_string(entity.id) + " is invalid");
            }
            game::Collider parsed;
            const auto shape = collider["shape"].get<std::string>();
            if (shape == "box")
            {
                parsed.shape = game::ColliderShape::Box;
            }
            else if (shape == "sphere")
            {
                parsed.shape = game::ColliderShape::Sphere;
            }
            else if (shape == "capsule")
            {
                parsed.shape = game::ColliderShape::Capsule;
            }
            else
            {
                return SceneResult<SceneDocument>::failure("unknown collider shape '" + shape +
                                                           "' on entity " +
                                                           std::to_string(entity.id));
            }
            if (!collider.contains("half_extents") ||
                !read_vec3(collider["half_extents"], parsed.half_extents) ||
                !collider.contains("radius") || !read_float(collider["radius"], parsed.radius) ||
                !collider.contains("height") || !read_float(collider["height"], parsed.height))
            {
                return SceneResult<SceneDocument>::failure(
                    "Collider on entity " + std::to_string(entity.id) + " has invalid dimensions");
            }
            entity.collider = parsed;
        }
        entity.static_body = components.contains("StaticBody");
        entity.player_controlled = components.contains("PlayerControlled");
        scene.entities.push_back(std::move(entity));
    }
    if (auto result = validate_scene(scene); !result)
    {
        return SceneResult<SceneDocument>::failure(result.error());
    }
    return SceneResult<SceneDocument>::success(std::move(scene));
}
} // namespace

SceneResult<void> validate_scene(const SceneDocument& scene)
{
    if (scene.version != SCENE_FORMAT_VERSION)
    {
        return invalid("unsupported .dbscene version " + std::to_string(scene.version));
    }
    const auto& light = scene.directional_light;
    if (!finite(light.direction) || !finite(light.color) ||
        !std::isfinite(light.ambient_strength) ||
        (light.direction.x == 0.0F && light.direction.y == 0.0F && light.direction.z == 0.0F) ||
        light.color.x < 0.0F || light.color.y < 0.0F || light.color.z < 0.0F ||
        light.ambient_strength < 0.0F || light.ambient_strength > 1.0F)
    {
        return invalid("directional light has invalid direction, color or ambient strength");
    }
    std::set<std::uint64_t> ids;
    std::size_t player_count = 0;
    for (const auto& entity : scene.entities)
    {
        if (entity.id == 0 || !ids.insert(entity.id).second)
        {
            return invalid("scene contains a zero or duplicate stable entity id: " +
                           std::to_string(entity.id));
        }
        if (entity.name.empty())
        {
            return invalid("scene entity " + std::to_string(entity.id) + " has an empty name");
        }
        const auto& transform = entity.transform;
        if (!finite(transform.position) || !finite(transform.rotation) ||
            !finite(transform.scale) || transform.scale.x <= 0.0F || transform.scale.y <= 0.0F ||
            transform.scale.z <= 0.0F)
        {
            return invalid("Transform on entity " + std::to_string(entity.id) +
                           " must contain finite values and positive scale");
        }
        if (entity.mesh && !safe_asset_path(entity.mesh->asset_path))
        {
            return invalid("MeshRef on entity " + std::to_string(entity.id) +
                           " has an unsafe or non-.gltf asset path");
        }
        if (entity.collider)
        {
            const auto& collider = *entity.collider;
            const bool box_dimensions_valid =
                collider.shape != game::ColliderShape::Box ||
                (collider.half_extents.x > 0.0F && collider.half_extents.y > 0.0F &&
                 collider.half_extents.z > 0.0F);
            const bool radius_valid =
                collider.shape == game::ColliderShape::Box || collider.radius > 0.0F;
            const bool height_valid =
                collider.shape != game::ColliderShape::Capsule || collider.height > 0.0F;
            if (!finite(collider.half_extents) || !std::isfinite(collider.radius) ||
                !std::isfinite(collider.height) || !box_dimensions_valid || !radius_valid ||
                !height_valid)
            {
                return invalid("Collider on entity " + std::to_string(entity.id) +
                               " must have finite positive dimensions");
            }
            if (collider.shape != game::ColliderShape::Box &&
                collider.shape != game::ColliderShape::Sphere &&
                collider.shape != game::ColliderShape::Capsule)
            {
                return invalid("Collider on entity " + std::to_string(entity.id) +
                               " has an invalid shape");
            }
        }
        player_count += entity.player_controlled ? 1U : 0U;
    }
    if (player_count > 1)
    {
        return invalid("scene may contain at most one PlayerControlled entity");
    }
    return SceneResult<void>::success();
}

SceneResult<SceneDocument> parse_scene(std::string_view json)
{
    try
    {
        auto parsed = parse_document(Json::parse(json));
        if (!parsed)
        {
            return SceneResult<SceneDocument>::failure(parsed.error());
        }
        return parsed;
    }
    catch (const nlohmann::json::exception& error)
    {
        return SceneResult<SceneDocument>::failure(std::string("invalid .dbscene JSON: ") +
                                                   error.what());
    }
    catch (const std::exception& error)
    {
        return SceneResult<SceneDocument>::failure(std::string("failed parsing .dbscene: ") +
                                                   error.what());
    }
}

std::optional<std::string> serialize_scene(const SceneDocument& scene, std::string* error)
{
    if (error != nullptr)
    {
        error->clear();
    }
    if (auto result = validate_scene(scene); !result)
    {
        if (error != nullptr)
        {
            *error = result.error();
        }
        return std::nullopt;
    }
    try
    {
        return scene_json(scene).dump();
    }
    catch (const std::exception& exception)
    {
        if (error != nullptr)
        {
            *error = std::string("failed serializing .dbscene: ") + exception.what();
        }
        return std::nullopt;
    }
}

SceneResult<SceneDocument> load_scene_file(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return SceneResult<SceneDocument>::failure("could not open scene file '" + path.string() +
                                                   "'");
    }
    try
    {
        const Json root = Json::parse(file);
        auto parsed = parse_document(root);
        if (!parsed)
        {
            return SceneResult<SceneDocument>::failure(path.string() + ": " + parsed.error());
        }
        return parsed;
    }
    catch (const nlohmann::json::exception& error)
    {
        return SceneResult<SceneDocument>::failure(path.string() +
                                                   ": invalid .dbscene JSON: " + error.what());
    }
    catch (const std::exception& error)
    {
        return SceneResult<SceneDocument>::failure(path.string() +
                                                   ": failed reading .dbscene: " + error.what());
    }
}

SceneResult<void> save_scene_file(const std::filesystem::path& path, const SceneDocument& scene)
{
    if (path.empty())
    {
        return invalid("scene output path is empty");
    }
    if (auto result = validate_scene(scene); !result)
    {
        return result;
    }
    try
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            return invalid("could not open scene output file '" + path.string() + "'");
        }
        file << scene_json(scene).dump(2) << '\n';
        if (!file)
        {
            return invalid("failed writing scene output file '" + path.string() + "'");
        }
    }
    catch (const std::exception& error)
    {
        return invalid("failed writing scene file '" + path.string() + "': " + error.what());
    }
    return SceneResult<void>::success();
}

SceneResult<SceneDocument> capture_scene(const World& world, const game::DirectionalLight& light)
{
    SceneDocument scene;
    scene.directional_light = light;
    for (const auto entity : world.view<game::StableEntityId, game::Name, game::Transform>())
    {
        SceneEntity result;
        result.id = world.get<game::StableEntityId>(entity).value;
        result.name = world.get<game::Name>(entity).value;
        result.transform = world.get<game::Transform>(entity);
        if (world.has<game::MeshRef>(entity))
        {
            result.mesh = world.get<game::MeshRef>(entity);
        }
        if (world.has<game::Collider>(entity))
        {
            result.collider = world.get<game::Collider>(entity);
        }
        result.static_body = world.has<game::StaticBody>(entity);
        result.player_controlled = world.has<game::PlayerControlled>(entity);
        scene.entities.push_back(std::move(result));
    }
    std::sort(scene.entities.begin(),
              scene.entities.end(),
              [](const auto& left, const auto& right) { return left.id < right.id; });
    if (auto result = validate_scene(scene); !result)
    {
        return SceneResult<SceneDocument>::failure(result.error());
    }
    return SceneResult<SceneDocument>::success(std::move(scene));
}

SceneResult<void> apply_scene(World& world, const SceneDocument& scene)
{
    if (auto result = validate_scene(scene); !result)
    {
        return result;
    }
    world.clear();
    for (const auto& data : scene.entities)
    {
        const auto entity = world.create_with_id(data.id, data.name);
        if (entity == entt::null)
        {
            world.clear();
            return invalid("could not create entity with stable id " + std::to_string(data.id));
        }
        world.emplace<game::Transform>(entity, data.transform);
        world.emplace<game::PreviousTransform>(entity, game::PreviousTransform{data.transform});
        if (data.mesh)
        {
            world.emplace<game::MeshRef>(entity, *data.mesh);
        }
        if (data.collider)
        {
            world.emplace<game::Collider>(entity, *data.collider);
        }
        if (data.static_body)
        {
            world.emplace<game::StaticBody>(entity);
        }
        if (data.player_controlled)
        {
            world.emplace<game::PlayerControlled>(entity);
        }
    }
    return SceneResult<void>::success();
}

std::uint64_t scene_hash(const SceneDocument& scene)
{
    const std::string canonical = scene_json(scene).dump();
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : canonical)
    {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}
} // namespace db::sim
