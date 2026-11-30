#include "assets/asset_data.hpp"
#include "core/logger.hpp"
#include "renderer/imgui_layer.hpp"
#include "renderer/scene_renderer.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <vector>
namespace db::renderer
{
namespace
{
constexpr VkFormat DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;
constexpr float PI = 3.14159265358979323846F;
static_assert(sizeof(deadblizz::assets::Vertex) == 32);

bool check_vk(VkResult result, const char* operation)
{
    if (result == VK_SUCCESS)
    {
        return true;
    }
    SPDLOG_ERROR("{} failed with VkResult {}", operation, static_cast<int>(result));
    return false;
}
struct Vec3
{
    float x;
    float y;
    float z;
};
Vec3 add(Vec3 a, Vec3 b) noexcept
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 subtract(Vec3 a, Vec3 b) noexcept
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 scale(Vec3 a, float factor) noexcept
{
    return {a.x * factor, a.y * factor, a.z * factor};
}
float dot(Vec3 a, Vec3 b) noexcept
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b) noexcept
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalize(Vec3 value, Vec3 fallback = {0.0F, 0.0F, -1.0F}) noexcept
{
    const float length_squared = dot(value, value);
    return length_squared <= std::numeric_limits<float>::epsilon()
               ? fallback
               : scale(value, 1.0F / std::sqrt(length_squared));
}
std::array<float, 16> multiply_matrices(const std::array<float, 16>& left,
                                        const std::array<float, 16>& right) noexcept
{
    std::array<float, 16> result{};
    for (std::size_t column = 0; column < 4; ++column)
    {
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t inner = 0; inner < 4; ++inner)
            {
                result[column * 4 + row] += left[inner * 4 + row] * right[column * 4 + inner];
            }
        }
    }
    return result;
}
std::array<float, 16> make_view_projection(const FrameSettings& settings,
                                           VkExtent2D extent,
                                           Vec3& camera_position) noexcept
{
    const float horizontal_distance = std::max(settings.camera.horizontal_distance, 0.05F);
    const float yaw = settings.camera.yaw_radians;
    const Vec3 target{
        settings.camera.target[0], settings.camera.target[1], settings.camera.target[2]};
    camera_position = add(target,
                          {std::sin(yaw) * horizontal_distance,
                           std::max(settings.camera.height, 0.05F),
                           std::cos(yaw) * horizontal_distance});
    const Vec3 forward = normalize(subtract(target, camera_position));
    const Vec3 right = normalize(cross(forward, {0.0F, 1.0F, 0.0F}), {1.0F, 0.0F, 0.0F});
    const Vec3 up = cross(right, forward);
    std::array<float, 16> view{};
    view[0] = right.x;
    view[1] = up.x;
    view[2] = -forward.x;
    view[4] = right.y;
    view[5] = up.y;
    view[6] = -forward.y;
    view[8] = right.z;
    view[9] = up.z;
    view[10] = -forward.z;
    view[12] = -dot(right, camera_position);
    view[13] = -dot(up, camera_position);
    view[14] = dot(forward, camera_position);
    view[15] = 1.0F;
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const float fov = std::clamp(settings.camera.vertical_fov_degrees, 10.0F, 120.0F);
    const float focal = 1.0F / std::tan(fov * (PI / 360.0F));
    constexpr float near_plane = 0.1F;
    constexpr float far_plane = 1000.0F;
    std::array<float, 16> projection{};
    projection[0] = focal / aspect;
    projection[5] = -focal;
    projection[10] = far_plane / (near_plane - far_plane);
    projection[11] = -1.0F;
    projection[14] = far_plane * near_plane / (near_plane - far_plane);
    return multiply_matrices(projection, view);
}
std::uint32_t full_mip_count(std::uint32_t width, std::uint32_t height) noexcept
{
    std::uint32_t count = 1;
    for (std::uint32_t dimension = std::max(width, height); dimension > 1; dimension >>= 1U)
    {
        ++count;
    }
    return count;
}
} // namespace

bool SceneRenderer::initialize_scene()
{
    if (scene_ready_)
    {
        return true;
    }
    if (swapchain_.handle() == VK_NULL_HANDLE || depth_images_.empty() || !initialize_pipeline() ||
        !load_scene_and_upload() || !create_sampler_and_descriptors() ||
        !imgui_layer_.initialize(window_, context_, swapchain_))
    {
        return false;
    }
    scene_ready_ = true;
    return true;
}

bool SceneRenderer::initialize_pipeline()
{
    const char* raw_base_path = SDL_GetBasePath();
    if (raw_base_path == nullptr)
    {
        SPDLOG_ERROR("SDL_GetBasePath failed while locating shaders: {}", SDL_GetError());
        return false;
    }
    const std::filesystem::path base_path(raw_base_path);
    return pipeline_.initialize(
        context_, swapchain_.image_format(), DEPTH_FORMAT, base_path / "shaders");
}

bool SceneRenderer::create_depth_images()
{
    if (context_.physical_device() == VK_NULL_HANDLE || swapchain_.handle() == VK_NULL_HANDLE)
    {
        return false;
    }
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(context_.physical_device(), DEPTH_FORMAT, &properties);
    if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) == 0)
    {
        SPDLOG_ERROR("VK_FORMAT_D32_SFLOAT is unsupported as an optimal depth attachment");
        return false;
    }
    const VkExtent2D extent = swapchain_.extent();
    if (extent.width == 0 || extent.height == 0)
    {
        return false;
    }
    depth_images_.clear();
    depth_images_.reserve(swapchain_.image_count());
    for (std::size_t index = 0; index < swapchain_.image_count(); ++index)
    {
        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.format = DEPTH_FORMAT;
        image_info.extent = {extent.width, extent.height, 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocation_info{};
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        Image depth;
        if (!depth.create(context_, image_info, allocation_info, VK_IMAGE_ASPECT_DEPTH_BIT))
        {
            return false;
        }
        depth_images_.push_back(std::move(depth));
    }
    return true;
}

bool SceneRenderer::load_scene_and_upload()
{
    const char* raw_base_path = SDL_GetBasePath();
    if (raw_base_path == nullptr)
    {
        SPDLOG_ERROR("SDL_GetBasePath failed while locating M3 scene: {}", SDL_GetError());
        return false;
    }
    const std::filesystem::path base_path(raw_base_path);
    const std::filesystem::path scene_path = base_path / "assets" / "m3_test_scene.gltf";
    auto load_result = deadblizz::assets::load_gltf_scene(scene_path);
    if (!load_result)
    {
        SPDLOG_ERROR(
            "Could not load M3 test scene {}: {}", scene_path.string(), load_result.error());
        return false;
    }
    const deadblizz::assets::SceneData& scene = load_result.value();

    VkFormatProperties texture_properties{};
    vkGetPhysicalDeviceFormatProperties(
        context_.physical_device(), VK_FORMAT_R8G8B8A8_SRGB, &texture_properties);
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
    const auto upload_texture = [this, mip_blits_supported](std::uint32_t width,
                                                            std::uint32_t height,
                                                            const std::uint8_t* rgba,
                                                            std::size_t byte_count) -> bool
    {
        if (width == 0 || height == 0 || rgba == nullptr ||
            static_cast<std::uint64_t>(width) * height >
                std::numeric_limits<std::size_t>::max() / 4U ||
            byte_count < static_cast<std::size_t>(width) * height * 4U)
        {
            SPDLOG_ERROR("Malformed RGBA texture extent {}x{}", width, height);
            return false;
        }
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
        if (!texture.create(context_, image_info, allocation_info, VK_IMAGE_ASPECT_COLOR_BIT) ||
            !upload_context_.upload_image(
                texture, rgba, static_cast<VkDeviceSize>(byte_count), {width, height}, mip_levels))
        {
            return false;
        }
        textures_.push_back(std::move(texture));
        return true;
    };
    textures_.reserve(scene.images.size() + 1U);
    for (std::size_t index = 0; index < scene.images.size(); ++index)
    {
        const auto& image = scene.images[index];
        if (!upload_texture(image.width, image.height, image.pixels.data(), image.pixels.size()))
        {
            SPDLOG_ERROR("Could not upload glTF image {}", index);
            return false;
        }
    }
    constexpr std::array<std::uint8_t, 4> white{255, 255, 255, 255};
    if (!upload_texture(1, 1, white.data(), white.size()))
    {
        return false;
    }
    const std::uint32_t fallback_texture = static_cast<std::uint32_t>(textures_.size() - 1U);

    material_factors_.reserve(scene.materials.size() + 1U);
    material_texture_indices_.reserve(scene.materials.size() + 1U);
    for (const auto& material : scene.materials)
    {
        material_factors_.push_back(material.baseColorFactor);
        const std::uint32_t texture_index =
            material.baseColorImage && *material.baseColorImage < scene.images.size()
                ? *material.baseColorImage
                : fallback_texture;
        material_texture_indices_.push_back(texture_index);
    }
    fallback_material_index_ = static_cast<std::uint32_t>(material_factors_.size());
    material_factors_.push_back({1.0F, 1.0F, 1.0F, 1.0F});
    material_texture_indices_.push_back(fallback_texture);

    meshes_.reserve(scene.meshes.size());
    for (std::size_t index = 0; index < scene.meshes.size(); ++index)
    {
        const auto& mesh = scene.meshes[index];
        if (mesh.vertices.empty() || mesh.indices.empty() ||
            mesh.indices.size() > std::numeric_limits<std::uint32_t>::max() ||
            mesh.vertices.size() >
                std::numeric_limits<VkDeviceSize>::max() / sizeof(deadblizz::assets::Vertex) ||
            mesh.indices.size() > std::numeric_limits<VkDeviceSize>::max() / sizeof(std::uint32_t))
        {
            SPDLOG_ERROR("M3 mesh {} has empty or oversized vertex/index data", index);
            return false;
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
            SPDLOG_ERROR("Could not upload GPU buffers for M3 mesh {}", index);
            return false;
        }
        gpu_mesh.index_count = static_cast<std::uint32_t>(mesh.indices.size());
        const std::uint32_t requested = mesh.materialIndex.value_or(fallback_material_index_);
        gpu_mesh.material_index =
            requested < scene.materials.size() ? requested : fallback_material_index_;
        meshes_.push_back(std::move(gpu_mesh));
    }
    if (meshes_.empty())
    {
        SPDLOG_ERROR("M3 test scene contains no renderable triangle meshes");
        return false;
    }
    return true;
}

void SceneRenderer::destroy_descriptors() noexcept
{
    descriptor_sets_.clear();
    if (context_.device() != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(context_.device(), descriptor_pool_, nullptr);
    }
    descriptor_pool_ = VK_NULL_HANDLE;
}

bool SceneRenderer::create_sampler_and_descriptors()
{
    if (pipeline_.handle() == VK_NULL_HANDLE || textures_.empty() || material_factors_.empty())
    {
        return false;
    }
    if (sampler_ == VK_NULL_HANDLE)
    {
        VkSamplerCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.magFilter = VK_FILTER_LINEAR;
        info.minFilter = VK_FILTER_LINEAR;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.anisotropyEnable = context_.sampler_anisotropy_enabled() ? VK_TRUE : VK_FALSE;
        info.maxAnisotropy = context_.max_sampler_anisotropy();
        info.compareEnable = VK_FALSE;
        info.compareOp = VK_COMPARE_OP_ALWAYS;
        info.minLod = 0.0F;
        info.maxLod = VK_LOD_CLAMP_NONE;
        info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        if (!check_vk(vkCreateSampler(context_.device(), &info, nullptr, &sampler_),
                      "vkCreateSampler"))
        {
            return false;
        }
    }
    const std::size_t frames = frame_context_.frame_count();
    const std::size_t materials = material_factors_.size();
    if (frames == 0 || materials == 0 ||
        frames > std::numeric_limits<std::uint32_t>::max() / materials)
    {
        SPDLOG_ERROR("Invalid per-frame material descriptor set count");
        return false;
    }
    const std::uint32_t set_count = static_cast<std::uint32_t>(frames * materials);
    if (frame_resources_.empty())
    {
        frame_resources_.reserve(frames);
        for (std::size_t frame = 0; frame < frames; ++frame)
        {
            VkBufferCreateInfo buffer_info{};
            buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            buffer_info.size = sizeof(SceneUniform);
            buffer_info.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
            buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            VmaAllocationCreateInfo allocation_info{};
            allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
            allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
            allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
            allocation_info.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            FrameResources resource;
            if (!resource.uniform_buffer.create(context_.allocator(), buffer_info, allocation_info))
            {
                return false;
            }
            VmaAllocationInfo allocation{};
            vmaGetAllocationInfo(
                context_.allocator(), resource.uniform_buffer.allocation(), &allocation);
            resource.mapped_uniform = allocation.pMappedData;
            if (resource.mapped_uniform == nullptr &&
                !check_vk(vmaMapMemory(context_.allocator(),
                                       resource.uniform_buffer.allocation(),
                                       &resource.mapped_uniform),
                          "vmaMapMemory(scene uniform)"))
            {
                return false;
            }
            frame_resources_.push_back(std::move(resource));
        }
    }
    destroy_descriptors();
    const std::array pool_sizes{
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, set_count},
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, set_count}};
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = set_count;
    pool_info.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
    pool_info.pPoolSizes = pool_sizes.data();
    if (!check_vk(vkCreateDescriptorPool(context_.device(), &pool_info, nullptr, &descriptor_pool_),
                  "vkCreateDescriptorPool(scene)"))
    {
        return false;
    }
    std::vector<VkDescriptorSetLayout> layouts(set_count, pipeline_.descriptor_set_layout());
    descriptor_sets_.resize(set_count);
    VkDescriptorSetAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate_info.descriptorPool = descriptor_pool_;
    allocate_info.descriptorSetCount = set_count;
    allocate_info.pSetLayouts = layouts.data();
    if (!check_vk(
            vkAllocateDescriptorSets(context_.device(), &allocate_info, descriptor_sets_.data()),
            "vkAllocateDescriptorSets(scene)"))
    {
        destroy_descriptors();
        return false;
    }
    for (std::size_t frame = 0; frame < frames; ++frame)
    {
        for (std::size_t material = 0; material < materials; ++material)
        {
            const VkDescriptorSet descriptor_set = descriptor_sets_[frame * materials + material];
            const VkDescriptorBufferInfo buffer_info{
                frame_resources_[frame].uniform_buffer.handle(), 0, sizeof(SceneUniform)};
            const std::uint32_t texture_index = material_texture_indices_[material];
            VkDescriptorImageInfo image_info{};
            image_info.sampler = sampler_;
            image_info.imageView = textures_[texture_index].view();
            image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            const std::array writes{VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                                         nullptr,
                                                         descriptor_set,
                                                         0,
                                                         0,
                                                         1,
                                                         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                                         nullptr,
                                                         &buffer_info,
                                                         nullptr},
                                    VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                                         nullptr,
                                                         descriptor_set,
                                                         1,
                                                         0,
                                                         1,
                                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                         &image_info,
                                                         nullptr,
                                                         nullptr}};
            vkUpdateDescriptorSets(context_.device(),
                                   static_cast<std::uint32_t>(writes.size()),
                                   writes.data(),
                                   0,
                                   nullptr);
        }
    }
    return true;
}

bool SceneRenderer::update_uniform(FrameSettings& settings)
{
    const std::size_t frame = frame_context_.current_frame_index();
    if (frame >= frame_resources_.size() || frame_resources_[frame].mapped_uniform == nullptr)
    {
        return false;
    }
    SceneUniform uniform{};
    Vec3 camera{};
    uniform.view_projection = make_view_projection(settings, swapchain_.extent(), camera);
    const Vec3 direction = normalize(
        {settings.light.direction[0], settings.light.direction[1], settings.light.direction[2]},
        {0.0F, 1.0F, 0.0F});
    uniform.light_direction = {direction.x, direction.y, direction.z, 0.0F};
    uniform.light_color_ambient = {settings.light.color[0],
                                   settings.light.color[1],
                                   settings.light.color[2],
                                   std::clamp(settings.light.ambient_strength, 0.0F, 1.0F)};
    uniform.camera_position = {camera.x, camera.y, camera.z, 1.0F};
    FrameResources& resources = frame_resources_[frame];
    std::memcpy(resources.mapped_uniform, &uniform, sizeof(uniform));
    return check_vk(
        vmaFlushAllocation(
            context_.allocator(), resources.uniform_buffer.allocation(), 0, sizeof(uniform)),
        "vmaFlushAllocation(scene uniform)");
}

} // namespace db::renderer
