#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace deadblizz::assets
{

struct Vertex
{
    std::array<float, 3> position{};
    std::array<float, 3> normal{};
    std::array<float, 2> uv{};
};

struct MeshData
{
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    // Empty means the glTF primitive has no material; otherwise this is its original glTF index.
    std::optional<std::uint32_t> materialIndex;
};

struct ImageData
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Row-major, 8-bit RGBA pixels.
    std::vector<std::uint8_t> pixels;
};

struct MaterialData
{
    std::array<float, 4> baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    // Index into SceneData::images, resolved through the glTF texture/image tables.
    std::optional<std::uint32_t> baseColorImage;
    bool alphaMask{false};
    float alphaCutoff{0.5f};
};

struct SceneData
{
    std::vector<MeshData> meshes;
    std::vector<ImageData> images;
    std::vector<MaterialData> materials;
};

// A small value-or-error result type; an error contains a human-readable explanation.
template <typename T> class Result
{
  public:
    static Result success(T value)
    {
        return Result(std::move(value));
    }
    static Result failure(std::string message)
    {
        return Result(std::move(message));
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return std::holds_alternative<T>(state_);
    }
    [[nodiscard]] bool has_value() const noexcept
    {
        return static_cast<bool>(*this);
    }
    [[nodiscard]] const std::string& error() const noexcept
    {
        static const std::string noError;
        return std::holds_alternative<std::string>(state_) ? std::get<std::string>(state_)
                                                           : noError;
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
    explicit Result(T value) : state_(std::move(value)) {}
    explicit Result(std::string message) : state_(std::move(message)) {}
    std::variant<T, std::string> state_;
};

// Loads a glTF 2.0 .gltf or .glb. Node transforms are baked into each emitted primitive mesh.
[[nodiscard]] Result<SceneData> load_gltf_scene(const std::filesystem::path& path);

} // namespace deadblizz::assets
