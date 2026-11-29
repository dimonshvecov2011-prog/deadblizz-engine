#include "renderer/renderer.hpp"
#include "assets/asset_data.hpp"
#include "core/logger.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <limits>
#include <vector>
namespace db::renderer
{
namespace
{
constexpr VkFormat DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;
constexpr float PI = 3.14159265358979323846F;
struct SceneUniform
{
    std::array<float, 16> view_projection{};
    std::array<float, 4> light_direction{};
    std::array<float, 4> light_color_ambient{};
    std::array<float, 4> camera_position{};
};
struct MeshPushConstants
{
    std::array<float, 16> model{};
    std::array<float, 4> base_color_factor{};
};
static_assert(sizeof(SceneUniform) == 112);
static_assert(sizeof(MeshPushConstants) == 80);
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

Renderer::~Renderer()
{
    shutdown();
}

bool Renderer::initialize(SDL_Window* window)
{
    if (initialized_)
    {
        return true;
    }
    if (window == nullptr)
    {
        SPDLOG_ERROR("Cannot initialize Renderer without an SDL window");
        return false;
    }
    window_ = window;
    if (!context_.initialize(window_) || !frame_context_.initialize(context_) ||
        !upload_context_.initialize(context_) || !recreate_swapchain())
    {
        shutdown();
        return false;
    }
    initialized_ = true;
    if (swapchain_.handle() != VK_NULL_HANDLE && !initialize_scene())
    {
        shutdown();
        return false;
    }
    suspended_ = swapchain_.handle() == VK_NULL_HANDLE;
    SPDLOG_INFO("Vulkan renderer initialized with two frames in flight");
    return true;
}

bool Renderer::initialize_scene()
{
    if (scene_ready_)
    {
        return true;
    }
    if (swapchain_.handle() == VK_NULL_HANDLE || depth_images_.empty() || !initialize_pipeline() ||
        !load_scene_and_upload() || !create_sampler_and_descriptors() || !create_imgui())
    {
        return false;
    }
    scene_ready_ = true;
    return true;
}

bool Renderer::initialize_pipeline()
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

bool Renderer::recreate_swapchain()
{
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    if ((flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0)
    {
        suspended_ = true;
        return true;
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height))
    {
        SPDLOG_ERROR("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }
    if (width <= 0 || height <= 0)
    {
        suspended_ = true;
        return true;
    }
    context_.wait_idle();
    const VkFormat old_format = swapchain_.image_format();
    const std::size_t old_image_count = swapchain_.image_count();
    if (!swapchain_.recreate(context_, window_))
    {
        suspended_ = true;
        return false;
    }
    if (frame_context_.frame_count() != 0 &&
        !frame_context_.reset_swapchain_images(swapchain_.image_count()))
    {
        suspended_ = true;
        return false;
    }
    if (!create_depth_images())
    {
        suspended_ = true;
        return false;
    }
    const bool format_changed = old_format != swapchain_.image_format();
    const bool image_count_changed = old_image_count != swapchain_.image_count();
    if (scene_ready_ && (format_changed || image_count_changed))
    {
        if (imgui_vulkan_initialized_)
        {
            ImGui_ImplVulkan_Shutdown();
            imgui_vulkan_initialized_ = false;
        }
        if (format_changed)
        {
            destroy_descriptors();
            pipeline_.destroy();
            if (!initialize_pipeline() || !create_sampler_and_descriptors())
            {
                suspended_ = true;
                return false;
            }
        }
        if (!create_imgui())
        {
            suspended_ = true;
            return false;
        }
    }
    suspended_ = false;
    return true;
}

bool Renderer::create_depth_images()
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

bool Renderer::load_scene_and_upload()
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

void Renderer::destroy_descriptors() noexcept
{
    descriptor_sets_.clear();
    if (context_.device() != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(context_.device(), descriptor_pool_, nullptr);
    }
    descriptor_pool_ = VK_NULL_HANDLE;
}

bool Renderer::create_sampler_and_descriptors()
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

bool Renderer::create_imgui()
{
    if (imgui_vulkan_initialized_)
    {
        return true;
    }
    if (ImGui::GetCurrentContext() == nullptr)
    {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::StyleColorsDark();
    }
    if (!imgui_sdl_initialized_)
    {
        if (!ImGui_ImplSDL3_InitForVulkan(window_))
        {
            SPDLOG_ERROR("ImGui SDL3 backend initialization failed");
            return false;
        }
        imgui_sdl_initialized_ = true;
    }
    if (imgui_descriptor_pool_ == VK_NULL_HANDLE)
    {
        constexpr std::uint32_t capacity = 1000;
        const std::array<VkDescriptorPoolSize, 11> sizes{
            {{VK_DESCRIPTOR_TYPE_SAMPLER, capacity},
             {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, capacity},
             {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, capacity},
             {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, capacity},
             {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, capacity},
             {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, capacity},
             {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, capacity},
             {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, capacity},
             {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, capacity},
             {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, capacity},
             {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, capacity}}};
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = capacity * static_cast<std::uint32_t>(sizes.size());
        pool_info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
        pool_info.pPoolSizes = sizes.data();
        if (!check_vk(vkCreateDescriptorPool(
                          context_.device(), &pool_info, nullptr, &imgui_descriptor_pool_),
                      "vkCreateDescriptorPool(ImGui)"))
        {
            return false;
        }
    }
    swapchain_format_cache_ = swapchain_.image_format();
    const std::uint32_t image_count = static_cast<std::uint32_t>(swapchain_.image_count());
    if (image_count < 2)
    {
        SPDLOG_ERROR("ImGui Vulkan backend requires at least two swapchain images");
        return false;
    }
    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = context_.api_version();
    info.Instance = context_.instance();
    info.PhysicalDevice = context_.physical_device();
    info.Device = context_.device();
    info.QueueFamily = context_.graphics_queue_family();
    info.Queue = context_.graphics_queue();
    info.DescriptorPool = imgui_descriptor_pool_;
    info.MinImageCount = 2;
    info.ImageCount = image_count;
    info.UseDynamicRendering = true;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.sType =
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats =
        &swapchain_format_cache_;
    info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    if (!ImGui_ImplVulkan_Init(&info))
    {
        SPDLOG_ERROR("ImGui Vulkan dynamic-rendering backend initialization failed");
        return false;
    }
    imgui_vulkan_initialized_ = true;
    return true;
}

void Renderer::destroy_imgui() noexcept
{
    if (imgui_vulkan_initialized_)
    {
        ImGui_ImplVulkan_Shutdown();
        imgui_vulkan_initialized_ = false;
    }
    if (imgui_sdl_initialized_)
    {
        ImGui_ImplSDL3_Shutdown();
        imgui_sdl_initialized_ = false;
    }
    if (ImGui::GetCurrentContext() != nullptr)
    {
        ImGui::DestroyContext();
    }
    if (context_.device() != VK_NULL_HANDLE && imgui_descriptor_pool_ != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(context_.device(), imgui_descriptor_pool_, nullptr);
    }
    imgui_descriptor_pool_ = VK_NULL_HANDLE;
}

void Renderer::process_event(const SDL_Event& event) noexcept
{
    if (imgui_sdl_initialized_)
    {
        ImGui_ImplSDL3_ProcessEvent(&event);
    }
}

void Renderer::build_debug_ui(FrameSettings& settings)
{
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(14.0F, 14.0F), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(450.0F, 375.0F), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.86F);
    if (ImGui::Begin("Deadblizz - M3 scene"))
    {
        ImGui::Text("FPS: %.1f    Frame: %.2f ms", settings.fps, settings.frame_time_ms);
        ImGui::Text("GPU: %s", context_.device_name().c_str());
        ImGui::SeparatorText("Camera");
        ImGui::SliderFloat3("Target", settings.camera.target.data(), -25.0F, 25.0F);
        ImGui::SliderFloat(
            "Horizontal distance", &settings.camera.horizontal_distance, 1.0F, 40.0F);
        ImGui::SliderFloat("Height", &settings.camera.height, 1.0F, 50.0F);
        ImGui::SliderAngle("Yaw", &settings.camera.yaw_radians, -180.0F, 180.0F);
        ImGui::SliderFloat("Vertical FOV", &settings.camera.vertical_fov_degrees, 20.0F, 100.0F);
        ImGui::SeparatorText("Lighting");
        ImGui::SliderFloat3("Direction to light", settings.light.direction.data(), -1.0F, 1.0F);
        ImGui::ColorEdit3("Light color", settings.light.color.data());
        ImGui::SliderFloat("Ambient", &settings.light.ambient_strength, 0.0F, 1.0F);
        ImGui::Text("Meshes: %zu    Textures: %zu", meshes_.size(), textures_.size() - 1U);
    }
    ImGui::End();
    ImGui::Render();
}

bool Renderer::update_uniform(FrameSettings& settings)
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

bool Renderer::record_frame()
{
    const VkCommandBuffer command = frame_context_.command_buffer();
    if (command == VK_NULL_HANDLE ||
        !check_vk(vkResetCommandBuffer(command, 0), "vkResetCommandBuffer"))
    {
        return false;
    }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check_vk(vkBeginCommandBuffer(command, &begin), "vkBeginCommandBuffer"))
    {
        return false;
    }
    const VkImage color_image = swapchain_.image(acquired_image_index_);
    const VkImageView color_view = swapchain_.image_view(acquired_image_index_);
    VkImageMemoryBarrier2 color_barrier{};
    color_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    color_barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    color_barrier.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    color_barrier.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    color_barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color_barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    color_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    color_barrier.image = color_image;
    color_barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageMemoryBarrier2 depth_barrier{};
    depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    depth_barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    depth_barrier.dstStageMask =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    depth_barrier.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    depth_barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth_barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depth_barrier.image = depth_images_[acquired_image_index_].handle();
    depth_barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    const std::array barriers{color_barrier, depth_barrier};
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(barriers.size());
    dependency.pImageMemoryBarriers = barriers.data();
    vkCmdPipelineBarrier2(command, &dependency);

    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = color_view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{0.025F, 0.035F, 0.055F, 1.0F}};
    VkRenderingAttachmentInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = depth_images_[acquired_image_index_].view();
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.clearValue.depthStencil = {1.0F, 0};
    const VkExtent2D extent = swapchain_.extent();
    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    rendering.pDepthAttachment = &depth;
    vkCmdBeginRendering(command, &rendering);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    const VkViewport viewport{0.0F,
                              0.0F,
                              static_cast<float>(extent.width),
                              static_cast<float>(extent.height),
                              0.0F,
                              1.0F};
    const VkRect2D scissor{{0, 0}, extent};
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    const std::size_t materials = material_factors_.size();
    const std::size_t frame = frame_context_.current_frame_index();
    for (const GpuMesh& mesh : meshes_)
    {
        constexpr VkDeviceSize offset = 0;
        const VkBuffer vertex = mesh.vertex_buffer.handle();
        vkCmdBindVertexBuffers(command, 0, 1, &vertex, &offset);
        vkCmdBindIndexBuffer(command, mesh.index_buffer.handle(), 0, VK_INDEX_TYPE_UINT32);
        const VkDescriptorSet set = descriptor_sets_[frame * materials + mesh.material_index];
        vkCmdBindDescriptorSets(
            command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.layout(), 0, 1, &set, 0, nullptr);
        MeshPushConstants push{};
        push.model = {1.0F,
                      0.0F,
                      0.0F,
                      0.0F,
                      0.0F,
                      1.0F,
                      0.0F,
                      0.0F,
                      0.0F,
                      0.0F,
                      1.0F,
                      0.0F,
                      0.0F,
                      0.0F,
                      0.0F,
                      1.0F};
        push.base_color_factor = material_factors_[mesh.material_index];
        vkCmdPushConstants(command,
                           pipeline_.layout(),
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0,
                           sizeof(push),
                           &push);
        vkCmdDrawIndexed(command, mesh.index_count, 1, 0, 0, 0);
    }
    vkCmdEndRendering(command);

    VkImageMemoryBarrier2 scene_to_overlay{};
    scene_to_overlay.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    scene_to_overlay.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    scene_to_overlay.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    scene_to_overlay.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    scene_to_overlay.dstAccessMask =
        VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    scene_to_overlay.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    scene_to_overlay.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    scene_to_overlay.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    scene_to_overlay.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    scene_to_overlay.image = color_image;
    scene_to_overlay.subresourceRange = color_barrier.subresourceRange;
    VkDependencyInfo scene_to_overlay_dependency{};
    scene_to_overlay_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    scene_to_overlay_dependency.imageMemoryBarrierCount = 1;
    scene_to_overlay_dependency.pImageMemoryBarriers = &scene_to_overlay;
    vkCmdPipelineBarrier2(command, &scene_to_overlay_dependency);

    VkRenderingAttachmentInfo overlay_color{};
    overlay_color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    overlay_color.imageView = color_view;
    overlay_color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    overlay_color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    overlay_color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo overlay{};
    overlay.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    overlay.renderArea = {{0, 0}, extent};
    overlay.layerCount = 1;
    overlay.colorAttachmentCount = 1;
    overlay.pColorAttachments = &overlay_color;
    vkCmdBeginRendering(command, &overlay);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), command);
    vkCmdEndRendering(command);

    VkImageMemoryBarrier2 present{};
    present.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    present.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    present.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    present.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    present.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    present.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    present.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    present.image = color_image;
    present.subresourceRange = color_barrier.subresourceRange;
    VkDependencyInfo present_dependency{};
    present_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    present_dependency.imageMemoryBarrierCount = 1;
    present_dependency.pImageMemoryBarriers = &present;
    vkCmdPipelineBarrier2(command, &present_dependency);
    return check_vk(vkEndCommandBuffer(command), "vkEndCommandBuffer");
}

void Renderer::enter_failure_state(const char* reason) noexcept
{
    if (!failed_)
    {
        SPDLOG_ERROR("Renderer entered fail-stop state after {}", reason);
    }
    failed_ = true;
    frame_recording_ = false;
    recreate_after_present_ = false;
}

bool Renderer::begin_frame(FrameSettings& settings)
{
    if (!initialized_ || frame_recording_ || failed_)
    {
        return false;
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    if ((flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0)
    {
        suspended_ = true;
        return false;
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height))
    {
        SPDLOG_ERROR("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }
    if (width <= 0 || height <= 0)
    {
        suspended_ = true;
        return false;
    }
    const VkExtent2D current = swapchain_.extent();
    if (suspended_ || swapchain_.handle() == VK_NULL_HANDLE ||
        current.width != static_cast<std::uint32_t>(width) ||
        current.height != static_cast<std::uint32_t>(height))
    {
        if (!recreate_swapchain())
        {
            return false;
        }
    }
    if (suspended_ || swapchain_.handle() == VK_NULL_HANDLE)
    {
        return false;
    }
    if (!scene_ready_ && !initialize_scene())
    {
        return false;
    }
    if (!frame_context_.wait_current_frame())
    {
        enter_failure_state("waiting for the current frame fence");
        return false;
    }
    const VkResult result =
        frame_context_.acquire_next_image(swapchain_.handle(), acquired_image_index_);
    if (result == VK_ERROR_OUT_OF_DATE_KHR)
    {
        static_cast<void>(recreate_swapchain());
        return false;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
    {
        static_cast<void>(check_vk(result, "vkAcquireNextImageKHR"));
        enter_failure_state("acquiring a swapchain image");
        return false;
    }
    recreate_after_present_ = result == VK_SUBOPTIMAL_KHR;
    if (acquired_image_index_ >= depth_images_.size() ||
        !frame_context_.wait_image(acquired_image_index_))
    {
        enter_failure_state("waiting for an acquired swapchain image");
        return false;
    }
    frame_context_.associate_image_with_current_frame(acquired_image_index_);
    build_debug_ui(settings);
    if (!update_uniform(settings) || !record_frame())
    {
        enter_failure_state("updating uniforms or recording an acquired frame");
        return false;
    }
    frame_recording_ = true;
    return true;
}

bool Renderer::begin_frame()
{
    FrameSettings settings{};
    return begin_frame(settings);
}

void Renderer::end_frame()
{
    if (!frame_recording_ || failed_)
    {
        return;
    }
    const VkCommandBuffer command = frame_context_.command_buffer();
    const VkFence fence = frame_context_.in_flight_fence();
    const VkSemaphore available = frame_context_.image_available_semaphore();
    const VkSemaphore finished = frame_context_.render_finished_semaphore(acquired_image_index_);
    VkSemaphoreSubmitInfo wait{};
    wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait.semaphore = available;
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = command;
    VkSemaphoreSubmitInfo signal{};
    signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal.semaphore = finished;
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &command_info;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal;
    if (!check_vk(vkResetFences(context_.device(), 1, &fence), "vkResetFences") ||
        !check_vk(vkQueueSubmit2(context_.graphics_queue(), 1, &submit, fence), "vkQueueSubmit2"))
    {
        enter_failure_state("resetting the frame fence or submitting the frame");
        return;
    }
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &finished;
    const VkSwapchainKHR swapchain = swapchain_.handle();
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &acquired_image_index_;
    const VkResult result = vkQueuePresentKHR(context_.present_queue(), &present);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR ||
        recreate_after_present_)
    {
        if (!recreate_swapchain())
        {
            enter_failure_state("recreating the swapchain after presentation");
        }
    }
    else if (result != VK_SUCCESS)
    {
        static_cast<void>(check_vk(result, "vkQueuePresentKHR"));
        enter_failure_state("presenting the submitted frame");
    }
    if (!failed_)
    {
        frame_context_.advance_frame();
        frame_recording_ = false;
        recreate_after_present_ = false;
    }
}

void Renderer::shutdown() noexcept
{
    if (context_.device() != VK_NULL_HANDLE)
    {
        context_.wait_idle();
    }
    destroy_imgui();
    destroy_descriptors();
    if (context_.device() != VK_NULL_HANDLE && sampler_ != VK_NULL_HANDLE)
    {
        vkDestroySampler(context_.device(), sampler_, nullptr);
    }
    sampler_ = VK_NULL_HANDLE;
    for (FrameResources& resource : frame_resources_)
    {
        if (resource.mapped_uniform != nullptr && context_.allocator() != VK_NULL_HANDLE)
        {
            vmaUnmapMemory(context_.allocator(), resource.uniform_buffer.allocation());
            resource.mapped_uniform = nullptr;
        }
    }
    frame_resources_.clear();
    pipeline_.destroy();
    depth_images_.clear();
    swapchain_.destroy();
    meshes_.clear();
    textures_.clear();
    material_factors_.clear();
    material_texture_indices_.clear();
    upload_context_.destroy();
    frame_context_.destroy();
    context_.shutdown();
    window_ = nullptr;
    initialized_ = false;
    scene_ready_ = false;
    suspended_ = false;
    frame_recording_ = false;
    recreate_after_present_ = false;
    failed_ = false;
    acquired_image_index_ = 0;
    fallback_material_index_ = 0;
    swapchain_format_cache_ = VK_FORMAT_UNDEFINED;
}

bool Renderer::is_suspended() const noexcept
{
    return suspended_ || failed_;
}
} // namespace db::renderer
