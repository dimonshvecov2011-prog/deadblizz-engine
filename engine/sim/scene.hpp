#pragma once

#include "shared/components.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace db::sim
{
inline constexpr std::uint32_t SCENE_FORMAT_VERSION = 1;

struct SceneEntity
{
    std::uint64_t id{0};
    std::string name;
    game::Transform transform{};
    std::optional<game::MeshRef> mesh;
    std::optional<game::Collider> collider;
    bool static_body{false};
    bool player_controlled{false};
    friend bool operator==(const SceneEntity&, const SceneEntity&) = default;
};

struct SceneDocument
{
    std::uint32_t version{SCENE_FORMAT_VERSION};
    game::DirectionalLight directional_light{};
    std::vector<SceneEntity> entities;
    friend bool operator==(const SceneDocument&, const SceneDocument&) = default;
};

template <typename T> class SceneResult final
{
  public:
    static SceneResult success(T value)
    {
        return SceneResult(std::move(value));
    }
    static SceneResult failure(std::string message)
    {
        return SceneResult(std::move(message));
    }
    [[nodiscard]] explicit operator bool() const noexcept
    {
        return std::holds_alternative<T>(state_);
    }
    [[nodiscard]] const std::string& error() const noexcept
    {
        static const std::string empty;
        return std::holds_alternative<std::string>(state_) ? std::get<std::string>(state_) : empty;
    }
    [[nodiscard]] T& value() &
    {
        return std::get<T>(state_);
    }
    [[nodiscard]] const T& value() const&
    {
        return std::get<T>(state_);
    }
    [[nodiscard]] T&& value() &&
    {
        return std::get<T>(std::move(state_));
    }

  private:
    explicit SceneResult(T value) : state_(std::move(value)) {}
    explicit SceneResult(std::string message) : state_(std::move(message)) {}
    std::variant<T, std::string> state_;
};

template <> class SceneResult<void> final
{
  public:
    static SceneResult success()
    {
        return SceneResult(true, {});
    }
    static SceneResult failure(std::string message)
    {
        return SceneResult(false, std::move(message));
    }
    [[nodiscard]] explicit operator bool() const noexcept
    {
        return succeeded_;
    }
    [[nodiscard]] const std::string& error() const noexcept
    {
        return error_;
    }

  private:
    SceneResult(bool succeeded, std::string error) : succeeded_(succeeded), error_(std::move(error))
    {
    }
    bool succeeded_{false};
    std::string error_;
};

[[nodiscard]] SceneResult<void> validate_scene(const SceneDocument& scene);
[[nodiscard]] SceneResult<SceneDocument> parse_scene(std::string_view json);
[[nodiscard]] std::optional<std::string> serialize_scene(const SceneDocument& scene,
                                                         std::string* error = nullptr);
[[nodiscard]] SceneResult<SceneDocument> load_scene_file(const std::filesystem::path& path);
[[nodiscard]] SceneResult<void> save_scene_file(const std::filesystem::path& path,
                                                const SceneDocument& scene);
[[nodiscard]] SceneResult<SceneDocument> capture_scene(const World& world,
                                                       const game::DirectionalLight& light = {});
[[nodiscard]] SceneResult<void> apply_scene(World& world, const SceneDocument& scene);
[[nodiscard]] std::uint64_t scene_hash(const SceneDocument& scene);
} // namespace db::sim
