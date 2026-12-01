#include "asset_registry.hpp"

#include <algorithm>
#include <cmath>
#include <system_error>

namespace deadblizz::assets
{
namespace
{
bool is_within_root(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
    auto rootPart = root.begin();
    auto candidatePart = candidate.begin();
    for (; rootPart != root.end(); ++rootPart, ++candidatePart)
    {
        if (candidatePart == candidate.end() || *rootPart != *candidatePart)
            return false;
    }
    return true;
}

bool is_normalized_gltf_path(std::string_view pathText, std::filesystem::path& path)
{
    if (pathText.empty() || pathText.find('\\') != std::string_view::npos)
        return false;

    path = std::filesystem::path(std::string(pathText));
    return !path.is_absolute() && !path.has_root_name() && !path.has_root_directory() &&
           path.lexically_normal().generic_string() == pathText && path.extension() == ".gltf";
}
} // namespace

std::optional<MeshBounds> bounds(const MeshData& mesh) noexcept
{
    if (mesh.vertices.empty())
        return std::nullopt;

    MeshBounds result;
    result.minimum = mesh.vertices.front().position;
    result.maximum = mesh.vertices.front().position;
    for (const Vertex& vertex : mesh.vertices)
    {
        for (std::size_t axis = 0; axis < result.minimum.size(); ++axis)
        {
            const float coordinate = vertex.position[axis];
            if (!std::isfinite(coordinate))
                return std::nullopt;
            result.minimum[axis] = std::min(result.minimum[axis], coordinate);
            result.maximum[axis] = std::max(result.maximum[axis], coordinate);
        }
    }
    return result;
}

AssetRegistry AssetRegistry::scan(const std::filesystem::path& root, std::string& error)
{
    AssetRegistry registry;
    error.clear();

    std::error_code filesystemError;
    registry.root_ = std::filesystem::canonical(root, filesystemError);
    if (filesystemError)
    {
        error =
            "Unable to resolve asset root '" + root.string() + "': " + filesystemError.message();
        return registry;
    }
    if (!std::filesystem::is_directory(registry.root_, filesystemError) || filesystemError)
    {
        error = "Asset root is not a readable directory: '" + root.string() + "'";
        registry.root_.clear();
        return registry;
    }

    std::filesystem::recursive_directory_iterator iterator(
        registry.root_,
        std::filesystem::directory_options::skip_permission_denied,
        filesystemError);
    const std::filesystem::recursive_directory_iterator end;
    if (filesystemError)
    {
        error = "Unable to scan asset root '" + root.string() + "': " + filesystemError.message();
        registry.root_.clear();
        return registry;
    }

    while (iterator != end)
    {
        const std::filesystem::directory_entry entry = *iterator;
        const std::filesystem::path candidatePath = entry.path();
        std::error_code statusError;
        const bool regularFile = entry.is_regular_file(statusError);
        if (statusError)
        {
            error = "Unable to inspect asset path '" + candidatePath.string() +
                    "': " + statusError.message();
            registry.paths_.clear();
            registry.root_.clear();
            return registry;
        }

        if (regularFile && candidatePath.extension() == ".gltf")
        {
            const std::filesystem::path resolved =
                std::filesystem::canonical(candidatePath, statusError);
            if (statusError)
            {
                error = "Unable to resolve asset path '" + candidatePath.string() +
                        "': " + statusError.message();
                registry.paths_.clear();
                registry.root_.clear();
                return registry;
            }
            if (is_within_root(registry.root_, resolved))
            {
                const std::string relative =
                    candidatePath.lexically_relative(registry.root_).generic_string();
                if (!relative.empty())
                    registry.paths_.push_back(relative);
            }
        }

        iterator.increment(filesystemError);
        if (filesystemError)
        {
            error = "Unable to continue scanning asset root '" + root.string() +
                    "': " + filesystemError.message();
            registry.paths_.clear();
            registry.root_.clear();
            return registry;
        }
    }

    std::sort(registry.paths_.begin(), registry.paths_.end());
    registry.paths_.erase(std::unique(registry.paths_.begin(), registry.paths_.end()),
                          registry.paths_.end());
    return registry;
}

Result<const SceneData*> AssetRegistry::load(std::string_view relativePath)
{
    std::filesystem::path relative;
    if (!is_normalized_gltf_path(relativePath, relative))
        return Result<const SceneData*>::failure(
            "Asset path must be a normalized relative .gltf path: '" + std::string(relativePath) +
            "'");

    const std::string key(relativePath);
    if (!std::binary_search(paths_.begin(), paths_.end(), key))
        return Result<const SceneData*>::failure("Asset was not discovered by this registry: '" +
                                                 key + "'");

    const auto cached = cache_.find(key);
    if (cached != cache_.end())
        return Result<const SceneData*>::success(&cached->second);

    const std::filesystem::path filePath = root_ / relative;
    std::error_code filesystemError;
    const std::filesystem::path resolved = std::filesystem::canonical(filePath, filesystemError);
    if (filesystemError || !is_within_root(root_, resolved))
    {
        const std::string detail =
            filesystemError ? ": " + filesystemError.message() : std::string{};
        return Result<const SceneData*>::failure(
            "Asset path is missing or outside the asset root: '" + key + "'" + detail);
    }

    Result<SceneData> loaded = load_gltf_scene(resolved);
    if (!loaded)
        return Result<const SceneData*>::failure("Unable to load '" + key + "': " + loaded.error());

    auto [entry, inserted] = cache_.try_emplace(key, std::move(loaded).value());
    (void)inserted;
    return Result<const SceneData*>::success(&entry->second);
}

const std::vector<std::string>& AssetRegistry::paths() const noexcept
{
    return paths_;
}

const std::filesystem::path& AssetRegistry::asset_root() const noexcept
{
    return root_;
}
} // namespace deadblizz::assets
