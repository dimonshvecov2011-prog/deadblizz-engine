#include "assets/asset_data.hpp"
#include "core/logger.hpp"
#include "renderer/image.hpp"
#include "renderer/scene_renderer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace db::renderer
{
namespace
{
static_assert(sizeof(deadblizz::assets::Vertex) == 32);
std::uint32_t full_mip_count(std::uint32_t width, std::uint32_t height) noexcept
{
    std::uint32_t count = 1;
    for (std::uint32_t dimension = std::max(width, height); dimension > 1; dimension >>= 1U)
    {
        ++count;
    }
    return count;
}

bool upload_rgba_texture(VulkanContext& context,
                         UploadContext& uploader,
                         std::vector<Image>& destination,
                         std::uint32_t width,
                         std::uint32_t height,
                         const std::uint8_t* rgba,
                         std::size_t byte_count)
{
    if (width == 0 || height == 0 || rgba == nullptr ||
        static_cast<std::uint64_t>(width) * height > std::numeric_limits<std::size_t>::max() / 4U ||
        byte_count < static_cast<std::size_t>(width) * height * 4U)
    {
        SPDLOG_ERROR("Malformed RGBA texture extent {}x{}", width, height);
        return false;
    }
    VkFormatProperties texture_properties{};
    vkGetPhysicalDeviceFormatProperties(
        context.physical_device(), VK_FORMAT_R8G8B8A8_SRGB, &texture_properties);
    constexpr VkFormatFeatureFlags sampled_linear =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((texture_properties.optimalTilingFeatures & sampled_linear) != sampled_linear)
    {
        SPDLOG_ERROR("RGBA8 sRGB lacks optimal sampled-image linear-filter support");
        return false;
    }
    constexpr VkFormatFeatureFlags blit_features =
        VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    const bool mip_blits_supported =
        (texture_properties.optimalTilingFeatures & blit_features) == blit_features;
    const std::uint32_t mip_levels = mip_blits_supported ? full_mip_count(width, height) : 1U;
    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = VK_FORMAT_R8G8B8A8_SRGB;
    image_info.extent = {width, height, 1};
    image_info.mipLevels = mip_levels;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (mip_levels > 1)
    {
        image_info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocation_info{};
    allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    Image texture;
    if (!texture.create(context, image_info, allocation_info, VK_IMAGE_ASPECT_COLOR_BIT) ||
        !uploader.upload_image(
            texture, rgba, static_cast<VkDeviceSize>(byte_count), {width, height}, mip_levels))
    {
        return false;
    }
    destination.push_back(std::move(texture));
    return true;
}
} // namespace

bool SceneRenderer::initialize_fallback_assets()
{
    if (textures_.size() == 1U && material_factors_.size() == 1U &&
        material_parameters_.size() == 1U && material_texture_indices_.size() == 1U)
    {
        return true;
    }
    if (!textures_.empty() || !material_factors_.empty() || !material_parameters_.empty() ||
        !material_texture_indices_.empty() || !meshes_.empty())
    {
        SPDLOG_ERROR("Cannot initialize fallback assets over partially registered scene data");
        return false;
    }
    constexpr std::array<std::uint8_t, 4> white{255, 255, 255, 255};
    std::vector<Image> white_texture;
    if (!upload_rgba_texture(
            context_, upload_context_, white_texture, 1, 1, white.data(), white.size()))
    {
        return false;
    }
    textures_ = std::move(white_texture);
    material_factors_.push_back({1.0F, 1.0F, 1.0F, 1.0F});
    material_parameters_.push_back({0.0F, 0.5F, 0.0F, 0.0F});
    material_texture_indices_.push_back(0U);
    fallback_material_index_ = 0U;
    return true;
}

std::optional<std::uint32_t> SceneRenderer::resolve_mesh(std::string_view path,
                                                         const deadblizz::assets::SceneData& scene,
                                                         std::uint32_t index)
{
    if (!initialized_ || !scene_ready_ || failed_ || frame_recording_ || path.empty() ||
        path.find('\\') != std::string_view::npos ||
        scene.meshes.size() > std::numeric_limits<std::uint32_t>::max())
    {
        return std::nullopt;
    }
    std::filesystem::path input_path{std::string(path)};
    if (input_path.is_absolute() || input_path.has_root_name())
    {
        SPDLOG_ERROR("Rejecting non-relative asset path '{}'", path);
        return std::nullopt;
    }
    input_path = input_path.lexically_normal();
    for (const auto& component : input_path)
    {
        if (component == "..")
        {
            SPDLOG_ERROR("Rejecting asset path outside the asset root '{}'", path);
            return std::nullopt;
        }
    }
    const std::string normalized_path = input_path.generic_string();
    if (normalized_path.empty() || normalized_path == "." || index >= scene.meshes.size())
    {
        SPDLOG_ERROR("Invalid mesh index {} or normalized asset path '{}'", index, normalized_path);
        return std::nullopt;
    }
    if (const auto cached = scene_registrations_.find(normalized_path);
        cached != scene_registrations_.end())
    {
        return index < cached->second.mesh_count
                   ? std::optional<std::uint32_t>{cached->second.mesh_base + index}
                   : std::nullopt;
    }
    if (scene.meshes.empty() ||
        meshes_.size() + scene.meshes.size() > std::numeric_limits<std::uint32_t>::max() ||
        textures_.size() + scene.images.size() > std::numeric_limits<std::uint32_t>::max() ||
        material_factors_.size() + scene.materials.size() >
            std::numeric_limits<std::uint32_t>::max())
    {
        SPDLOG_ERROR("Scene '{}' would exceed renderer GPU resource index limits", normalized_path);
        return std::nullopt;
    }
    if (context_.device() == VK_NULL_HANDLE || context_.allocator() == VK_NULL_HANDLE ||
        !shadow_map_created_ || descriptor_sets_.empty())
    {
        return std::nullopt;
    }
    std::map<std::string, SceneRegistration, std::less<>> pending_registration;
    try
    {
        pending_registration.emplace(normalized_path, SceneRegistration{});
    }
    catch (const std::bad_alloc&)
    {
        SPDLOG_ERROR("Could not reserve asset cache entry for '{}'", normalized_path);
        return std::nullopt;
    }
    auto registration_node = pending_registration.extract(pending_registration.begin());

    // No submitted frame may still reference resources being replaced or appended.
    context_.wait_idle();
    const std::uint32_t mesh_base = static_cast<std::uint32_t>(meshes_.size());
    const std::uint32_t texture_base = static_cast<std::uint32_t>(textures_.size());
    const std::uint32_t material_base = static_cast<std::uint32_t>(material_factors_.size());
    std::vector<Image> staged_textures;
    std::vector<std::array<float, 4>> staged_factors;
    std::vector<std::array<float, 4>> staged_parameters;
    std::vector<std::uint32_t> staged_texture_indices;
    std::vector<GpuMesh> staged_meshes;
    try
    {
        staged_textures.reserve(scene.images.size());
        staged_factors.reserve(scene.materials.size());
        staged_parameters.reserve(scene.materials.size());
        staged_texture_indices.reserve(scene.materials.size());
        staged_meshes.reserve(scene.meshes.size());
    }
    catch (const std::bad_alloc&)
    {
        SPDLOG_ERROR("Could not allocate staging storage for asset '{}'", normalized_path);
        return std::nullopt;
    }
    for (std::size_t image_index = 0; image_index < scene.images.size(); ++image_index)
    {
        const auto& image = scene.images[image_index];
        if (!upload_rgba_texture(context_,
                                 upload_context_,
                                 staged_textures,
                                 image.width,
                                 image.height,
                                 image.pixels.data(),
                                 image.pixels.size()))
        {
            SPDLOG_ERROR(
                "Could not upload texture {} from asset '{}'", image_index, normalized_path);
            return std::nullopt;
        }
    }

    for (const auto& material : scene.materials)
    {
        staged_factors.push_back(material.baseColorFactor);
        staged_parameters.push_back({material.alphaMask ? 1.0F : 0.0F,
                                     std::clamp(material.alphaCutoff, 0.0F, 1.0F),
                                     0.0F,
                                     0.0F});
        const std::uint32_t texture_index =
            material.baseColorImage && *material.baseColorImage < scene.images.size()
                ? texture_base + *material.baseColorImage
                : material_texture_indices_[fallback_material_index_];
        staged_texture_indices.push_back(texture_index);
    }

    for (std::size_t mesh_index = 0; mesh_index < scene.meshes.size(); ++mesh_index)
    {
        const auto& mesh = scene.meshes[mesh_index];
        if (mesh.vertices.empty() || mesh.indices.empty() ||
            mesh.indices.size() > std::numeric_limits<std::uint32_t>::max() ||
            mesh.vertices.size() >
                std::numeric_limits<VkDeviceSize>::max() / sizeof(deadblizz::assets::Vertex) ||
            mesh.indices.size() > std::numeric_limits<VkDeviceSize>::max() / sizeof(std::uint32_t))
        {
            SPDLOG_ERROR("Asset '{}' mesh {} has empty or oversized vertex/index data",
                         normalized_path,
                         mesh_index);
            return std::nullopt;
        }
        GpuMesh gpu_mesh;
        const VkDeviceSize vertex_bytes =
            static_cast<VkDeviceSize>(mesh.vertices.size() * sizeof(deadblizz::assets::Vertex));
        const VkDeviceSize index_bytes =
            static_cast<VkDeviceSize>(mesh.indices.size() * sizeof(std::uint32_t));
        if (!upload_context_.upload_buffer(gpu_mesh.vertex_buffer,
                                           mesh.vertices.data(),
                                           vertex_bytes,
                                           VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
            !upload_context_.upload_buffer(gpu_mesh.index_buffer,
                                           mesh.indices.data(),
                                           index_bytes,
                                           VK_BUFFER_USAGE_INDEX_BUFFER_BIT))
        {
            SPDLOG_ERROR("Could not upload vertex/index buffers for '{}' mesh {}",
                         normalized_path,
                         mesh_index);
            return std::nullopt;
        }
        gpu_mesh.index_count = static_cast<std::uint32_t>(mesh.indices.size());
        const std::uint32_t local_material = mesh.materialIndex.value_or(fallback_material_index_);
        gpu_mesh.material_index = local_material < scene.materials.size()
                                      ? material_base + local_material
                                      : fallback_material_index_;
        staged_meshes.push_back(std::move(gpu_mesh));
    }

    try
    {
        textures_.reserve(textures_.size() + staged_textures.size());
        material_factors_.reserve(material_factors_.size() + staged_factors.size());
        material_parameters_.reserve(material_parameters_.size() + staged_parameters.size());
        material_texture_indices_.reserve(material_texture_indices_.size() +
                                          staged_texture_indices.size());
        meshes_.reserve(meshes_.size() + staged_meshes.size());
    }
    catch (const std::bad_alloc&)
    {
        SPDLOG_ERROR("Could not reserve renderer storage for asset '{}'", normalized_path);
        return std::nullopt;
    }
    textures_.insert(textures_.end(),
                     std::make_move_iterator(staged_textures.begin()),
                     std::make_move_iterator(staged_textures.end()));
    material_factors_.insert(material_factors_.end(), staged_factors.begin(), staged_factors.end());
    material_parameters_.insert(
        material_parameters_.end(), staged_parameters.begin(), staged_parameters.end());
    material_texture_indices_.insert(material_texture_indices_.end(),
                                     staged_texture_indices.begin(),
                                     staged_texture_indices.end());
    meshes_.insert(meshes_.end(),
                   std::make_move_iterator(staged_meshes.begin()),
                   std::make_move_iterator(staged_meshes.end()));

    if (!create_sampler_and_descriptors())
    {
        meshes_.resize(mesh_base);
        material_factors_.resize(material_base);
        material_parameters_.resize(material_base);
        material_texture_indices_.resize(material_base);
        textures_.resize(texture_base);
        SPDLOG_ERROR("Descriptor rebuild failed while registering asset '{}'", normalized_path);
        return std::nullopt;
    }
    registration_node.mapped() =
        SceneRegistration{mesh_base, static_cast<std::uint32_t>(scene.meshes.size())};
    const auto insertion = scene_registrations_.insert(std::move(registration_node));
    const bool inserted = insertion.inserted;
    if (!inserted)
    {
        meshes_.resize(mesh_base);
        material_factors_.resize(material_base);
        material_parameters_.resize(material_base);
        material_texture_indices_.resize(material_base);
        textures_.resize(texture_base);
        static_cast<void>(create_sampler_and_descriptors());
        return std::nullopt;
    }
    return mesh_base + index;
}

} // namespace db::renderer
